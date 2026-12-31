#!/usr/bin/env python3
"""sub_big_segments - the large segments of tcp and of udp through the helpers
(tap_big.c) and the nat.

    guest -- LG -- a2b -- LN -- nat -- the host, by 10.117.0.1

The guest is a kvm, then a cnt, whose tcp comes in segments of 64 kB; from
the cnt once more with segments of one frame (gso_max_segs), that the nat
joins. A file of 32 MB goes up to the host and one comes
down, whole by their md5, with the a2b clean (the segments pass as they are),
with a delay, a rate, a jitter that reorders (they are cut, each frame has its
fate, those that leave together are joined), the delay set and taken off in
the flow, one frame in a thousand lost, and jumbo frames in the guest: with
the loss an upload takes 30 s at most. A sniff
of a small file on the guest sees frames of 1514 bytes at most, as many as
the file makes: the kernel cuts for who looks. The datagrams of a udp, in
bursts of two sizes, numbered, go up to the host and are sent back, the a2b
clean, then with a delay, in one flow and in 40 short ones: each whole, in
order, nine in ten there at least.
"""
import hashlib
import socket
import threading
import time

from sublib import *

K, C = "tisubBgK", "tisubBgC"
N, T, LG, LN = "tisubBgN", "tisubBgT", "tisubBgg", "tisubBgn"
GW = "10.117.0.1"
MB = 1 << 20
BIG, SMALL = 32 * MB, 1 * MB
SECS = 30

DATA = os.urandom(MB) * (BIG // MB)


class Far(threading.Thread):
    """One connection to the host: takes a file, or gives one."""

    def __init__(self, size, up):
        super().__init__(daemon=True)
        self.size, self.up = size, up
        self.port = host_port_free()
        self.got = hashlib.md5()
        self.nb = 0
        self.err = ""
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", self.port))
        self.srv.listen(1)
        self.srv.settimeout(3 * SECS)
        self.start()

    def run(self):
        try:
            c, _ = self.srv.accept()
            c.settimeout(3 * SECS)
            with c:
                if not self.up:
                    c.sendall(DATA[:self.size])
                    c.shutdown(socket.SHUT_WR)
                while True:
                    d = c.recv(MB)
                    if not d:
                        break
                    self.got.update(d)
                    self.nb += len(d)
        except OSError as err:
            self.err = str(err)
        finally:
            self.srv.close()


def transfer(guest, what, size=BIG, during=None):
    """A file up, one down, each whole and in SECS at most."""
    want = hashlib.md5(DATA[:size]).hexdigest()
    for up in (False, True):
        way = "up" if up else "down"
        far = Far(size, up)
        if during:
            threading.Thread(target=during, daemon=True).start()
        t0 = time.time()
        # the file that came down goes up
        if up:
            ssh(guest, "cat /tmp/tibig > /dev/tcp/%s/%d" % (GW, far.port),
                timeout=4 * SECS)
            far.join(4 * SECS)
            got = far.got.hexdigest()
        else:
            got = ssh(guest, "{ exec 3<>/dev/tcp/%s/%d; cat <&3; } "
                             "> /tmp/tibig; md5sum /tmp/tibig"
                      % (GW, far.port), timeout=4 * SECS).split()[0]
        took = time.time() - t0
        print("      %-34s %-4s %5.1f s" % (what, way, took))
        if got != want:
            raise Fail("%s, %s: the file of %d bytes came changed or cut%s%s"
                       % (what, way, size, ", %d bytes" % far.nb if up else "",
                          " (%s)" % far.err if far.err else ""))
        if took > SECS:
            raise Fail("%s, %s: %d bytes in %.0f s, %d s at most"
                       % (what, way, size, took, SECS))


# flows one after the other, each of its port, in bursts, what came back read
# in between: the numbers must grow
PERL = r"""
my ($flows, $n, $last, $got, @kept) = (%d, %d, -1, 0);
sub dgram { my $i = shift; my $len = ($i %% 7 == 6) ? 100 + $i %% 900 : 1400;
  return pack("N", $i) . chr($i & 255) x ($len - 4); }
sub back { my $d; my $r = ""; my $t = shift; vec($r, fileno(S), 1) = 1;
  while (select(my $x = $r, undef, undef, $t)) {
    defined(recv(S, $d, 65536, 0)) or last; my $i = unpack("N", $d);
    $d eq dgram($i) or die "datagram $i came back changed\n";
    $i > $last or die "datagram $i after $last\n"; $last = $i; $got++; } }
for my $f (1 .. $flows) {
  socket(S, PF_INET, SOCK_DGRAM, 0) or die; $last = -1;
  setsockopt(S, SOL_SOCKET, SO_RCVBUF, 4000000);
  connect(S, sockaddr_in(%d, inet_aton("%s"))) or die;
  for my $i (0 .. $n - 1) { send(S, dgram($i), 0);
    if ($i %% 64 == 63) { back(0); select(undef, undef, undef, 0.002); } }
  back($f < $flows ? 0.1 : 1); open(my $k, ">&S"); push(@kept, $k); }
print "$got\n";
"""
DGRAMS = 12800
# a flow is the most at risk when its first datagram comes back
YOUNG_FLOWS, YOUNG_DGRAMS = 40, 640


def datagrams(guest, what, flows=1, nb=DGRAMS):
    if not has(guest, "perl"):
        print("      no perl in %s, its datagrams not sent" % guest)
        return
    port = host_port_free()
    srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4000000)
    srv.bind(("127.0.0.1", port))
    srv.settimeout(20)
    seen = {}

    def echo():
        try:
            while True:
                d, peer = srv.recvfrom(65536)
                seen.setdefault(peer, []).append(int.from_bytes(d[:4], "big"))
                srv.sendto(d, peer)
        except OSError:
            pass
    threading.Thread(target=echo, daemon=True).start()
    try:
        out = ssh(guest, "perl -MSocket -e '%s' 2>&1" % (PERL %
                  (flows, nb, port, GW)), timeout=4 * SECS).strip()
    finally:
        srv.close()
    up, asked = sum(len(v) for v in seen.values()), flows * nb
    print("      %-34s %d datagrams up, back %s of %d"
          % (what, up, out[-60:], asked))
    if any(v != sorted(set(v)) for v in seen.values()):
        raise Fail("%s: datagrams out of order or twice at the host" % what)
    if not out.isdigit():
        raise Fail("%s: %s" % (what, out[-200:]))
    if int(out) < asked * 9 // 10:
        raise Fail("%s: %d datagrams at the host and %s back, of %d"
                   % (what, up, out, asked))


def datagrams_delayed(guest):
    cnf("delay=3")
    try:
        datagrams(guest, "datagrams, delay=3")
        datagrams(guest, "%d young flows, delay=3" % YOUNG_FLOWS,
                  YOUNG_FLOWS, YOUNG_DGRAMS)
    finally:
        cnf("delay=0")


def cnf(*settings):
    for way in ("A2B", "B2A"):
        for s in settings:
            must(cli("cnf", T, way, s), "cnf %s %s %s" % (T, way, s))


def with_settings(guest, *settings):
    cnf(*settings)
    try:
        transfer(guest, " ".join(settings))
    finally:
        cnf(*[s.split("=")[0] + "=0" for s in settings])


def in_the_flow(guest):
    def during():
        for ms in (3, 0, 3, 0):
            time.sleep(0.2)
            cli("cnf", T, "A2B", "delay=%d" % ms, quiet=True)
            cli("cnf", T, "B2A", "delay=%d" % ms, quiet=True)
    transfer(guest, "delay set and off in the flow", during=during)
    time.sleep(1.5)
    cnf("delay=0")


def sniffed(guest):
    s = Sniff(guest, 0, "tcp and host %s" % GW).start()
    try:
        transfer(guest, "1 MB sniffed on the guest", SMALL)
    finally:
        nb = s.stop()
    longest = max([len(p) for p in s.packets] or [0])
    # up and down, 1460 bytes of data a frame at most
    if nb < 2 * (SMALL // 1460):
        raise Fail("the sniff of %s saw %d frames, 1 MB up and down makes %d"
                   % (guest, nb, 2 * (SMALL // 1460)))
    if longest > 1514:
        raise Fail("the sniff of %s saw a frame of %d bytes" % (guest, longest))
    print("      %d frames sniffed, the longest of %d bytes" % (nb, longest))


def one_guest(guest):
    must(cli("add", "nat", N), "add nat")
    wait_topo(N, True)
    must(cli("add", "a2b", T), "add a2b")
    wait_topo(T, True)
    for item in ((guest, "eth0", LG), (T, "A", LG), (T, "B", LN), (N, LN)):
        must(cli("plug", *item), "plug %s" % " ".join(item))
    address(guest, 0, "10.117.0.10/24")
    ssh(guest, "ip route replace default via %s" % GW)
    time.sleep(1)
    try:
        steps(("clean", lambda: transfer(guest, "clean")),
              ("sniffed", lambda: sniffed(guest)),
              ("delay", lambda: with_settings(guest, "delay=3")),
              ("rate", lambda: with_settings(guest, "rate=20000")),
              ("reorder", lambda: with_settings(guest, "delay=3", "jitter=3",
                                                "reorder=1")),
              ("in the flow", lambda: in_the_flow(guest)),
              ("loss", lambda: with_settings(guest, "loss=10")),
              ("clean again", lambda: transfer(guest, "clean again")),
              ("datagrams", lambda: datagrams(guest, "datagrams")),
              ("datagrams delayed", lambda: datagrams_delayed(guest)))
        ssh(guest, "ip link set dev eth0 mtu 9000")
        transfer(guest, "clean, jumbo frames")
        ssh(guest, "ip link set dev eth0 mtu 1500")
        if guest == C:
            ssh(guest, "ip link set dev eth0 gso_max_segs 1")
            transfer(guest, "clean, its frames one by one")
    finally:
        delete(T)
        delete(N)


def sub_big_segments():
    clean(T, N, K, C)
    try:
        kvm_or_cnt(K, eth="s")
        add_cnt(C, "s")
        wait_answer(C)
        steps(("the kvm", lambda: one_guest(K)),
              ("the cnt", lambda: one_guest(C)))
        delete(K)
        delete(C)
    finally:
        clean(T, N, K, C)


if __name__ == "__main__":
    run("large segments of tcp and udp, a2b and nat", sub_big_segments)
