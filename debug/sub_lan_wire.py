#!/usr/bin/env python3
"""sub_lan_wire - a lan is a wire: each frame thrown by a machine reaches the
others as it left, of whatever kind.

    A, B -- L1 -- X -- L2 -- C        X, Y: a bridge between two lans
               \\-- Y --/

  frames     the link layer (lldp, lacp, 802.1x, the spanning tree of a guest,
             gvrp, cdp), a vlan, two, mpls, a type nobody knows, an ip with a
             wrong checksum, a fragment alone, a multicast nobody asked for,
             the smallest frame, one of 1514 bytes: B gets each, once, as it is
  port macs  a frame for the mac of the port of B itself crosses, it does not
             end in the switch (a net on the bridge of the kernel, sudo)
  cable      a lan of two ends learns nothing: a machine heard behind one end
             is reached behind the other at once. With a third it is a switch
  macs       9000 macs thrown in a lan: it keeps 8192, says so once, and its
             machines still talk
  loop       X and Y make a loop of the two lans, with stp=on on both: a
             broadcast is not multiplied; the cable in use cut, the other way
             opens in 15 s; the lan still answers with stp=off, X alone

L2 has a name of 40 characters, more than an interface of the kernel can bear.
"""
import re
from sublib import *

A, B, C, X, Y = "tisubWa", "tisubWb", "tisubWc", "tisubWx", "tisubWy"
L1, L2 = "tisubWl1", "tisubWl2_longer_than_an_interface_can_be"
MAC_A = "02:00:00:00:0a:01"
IP = {A: "10.7.8.1", B: "10.7.8.2", C: "10.7.8.3"}

# perl: in every debian, the raw socket of a packet with it. Frames in hex on
# its input, one a line; "macs N": N frames of N macs.
THROW = r"""perl -e '
open(F, "/sys/class/net/eth0/ifindex"); my $i = <F>;
socket(S, 17, 3, 0x300) or die "socket: $!";
my $to = pack("S n i S C C a8", 17, 3, $i, 0, 0, 6, "");
while (<STDIN>) {
  chomp;
  if (/^macs (\d+)/) {
    for my $n (1 .. $1) {
      send(S, pack("H* C6 n a46", "ffffffffffff", 2, 9, 9, 9, $n >> 8,
                   $n & 255, 0x88b5, "mac"), 0, $to) or die "send: $!";
      select(undef, undef, undef, 0.002) if !($n % 50);
    }
    next;
  }
  send(S, pack("H*", $_), 0, $to) or die "send: $!";
  select(undef, undef, undef, 0.02);
}'"""


def mac(m):
    return bytes(int(x, 16) for x in m.split(":"))


def ip4(proto, body, dst="10.7.8.2", frag=0x4000, wrong=0):
    h = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(body), 7, frag, 64,
                    proto, 0, socket.inet_aton(IP[A]), socket.inet_aton(dst))
    s = sum(struct.unpack(">10H", h))
    s = (s & 0xFFFF) + (s >> 16)
    s = ~((s & 0xFFFF) + (s >> 16)) & 0xFFFF
    return h[:10] + struct.pack(">H", s ^ wrong) + h[12:] + body


def frames():
    """what, the frame"""
    udp = struct.pack(">HHHH", 4000, 4001, 8 + 32, 0) + b"w" * 32
    src, some = mac(MAC_A), mac("02:00:00:00:0b:77")

    def f(what, dst, typ, body):
        frame = (dst if isinstance(dst, bytes) else mac(dst)) + src + \
            struct.pack(">H", typ) + body
        return what, frame.ljust(60, b"\0")
    llc = b"\x42\x42\x03" + b"\0\0\2\2\x3c" + b"\x80\0" + src + b"\0" * 24
    return [
        f("a spanning tree of a guest", "01:80:c2:00:00:00", len(llc), llc),
        f("lacp", "01:80:c2:00:00:02", 0x8809, b"\1\1" + b"\0" * 108),
        f("802.1x", "01:80:c2:00:00:03", 0x888E, b"\1\1\0\0"),
        f("lldp", "01:80:c2:00:00:0e", 0x88CC, b"\2\7\4" + src + b"\0" * 40),
        f("gvrp", "01:80:c2:00:00:21", 0x88F5, b"\0" * 46),
        f("cdp", "01:00:0c:cc:cc:cc", 40, b"\xaa\xaa\3\0\0\x0c\x20\0" +
          b"\2\xb4" + b"\0" * 30),
        f("a vlan", some, 0x8100, b"\0\x2a\x08\0" + ip4(17, udp)),
        f("two vlans", some, 0x88A8, b"\0\x2a\x81\0\0\x2b\x08\0" +
          ip4(17, udp)),
        f("mpls", some, 0x8847, b"\0\1\1\x40" + ip4(17, udp)),
        f("a type of nobody", some, 0x88B5, b"n" * 46),
        f("an ip with a wrong checksum", some, 0x0800,
          ip4(17, udp, wrong=0x1234)),
        f("a fragment alone", some, 0x0800, ip4(17, udp, frag=0x2010)),
        f("a multicast nobody asked for", "01:00:5e:07:07:07", 0x0800,
          ip4(17, udp, dst="239.7.7.7")),
        f("the smallest frame", some, 0x0800, ip4(17, udp[:8])),
        f("a frame of 1514", some, 0x88B5, bytes(range(256)) * 5 +
          b"e" * 220),
    ]


def throw(node, lines):
    must(ssh_in(node, THROW, "\n".join(lines) + "\n"), "frames of %s" % node)


def ssh_in(node, cmd, text):
    r = subprocess.run(CLOONIX + ["cli", NET, "ssh", node, cmd], input=text,
                       capture_output=True, text=True, timeout=120)
    return r


def got_of(sniffer):
    """the frames of A thrown by the test"""
    return [p for p in sniffer.packets if p[6:12] == mac(MAC_A)]


def t_frames():
    need_in(A, "perl")
    want = frames()
    s = Sniff(B, 0, "").start()
    throw(A, [f.hex() for _, f in want])
    s.stop()
    got = got_of(s)
    bad = ["%s: %d of 1" % (what, got.count(f)) for what, f in want
           if got.count(f) != 1]
    if bad:
        raise Fail("%s got from the %d frames of %s: %s"
                   % (B, len(want), A, "; ".join(bad)))
    print("      %d kinds of frames, each got once as it left" % len(want))


def t_port_macs():
    if TOY or not ti.sudo_ok():
        raise Skip("no sudo on the host of the net")
    out = must(ti.sudo("nsenter", "--net=/run/netns/cloonix_%s" % NET,
                       ti.sudo_path("ip"), "-o", "link", "show"), "ip link")
    macs = re.findall(r"master _b_%s .*link/ether (\S+)" % L1, out) + \
        re.findall(r"_b_%s: .*link/ether (\S+)" % L1, out)
    if len(macs) != 3:
        raise Fail("macs of the ports of %s and of its bridge: %s, 3 wanted"
                   % (L1, macs))
    s = Sniff(B, 0, "").start()
    throw(A, [(mac(m) + mac(MAC_A) + b"\x88\xb5" + b"p" * 46).hex()
              for m in macs])
    s.stop()
    lost = [m for m in macs if mac(m) not in [p[:6] for p in got_of(s)]]
    if lost:
        raise Fail("frames for %s, macs of the ports of %s, did not cross"
                   % (", ".join(lost), L1))
    print("      frames for the macs of the 2 ports and of the bridge cross")


def reached(away):
    """away has spoken from the side of A: does a frame of A for it reach B?
    That frame alone is counted: the ipv6 of A speaks when it wants."""
    s = Sniff(B, 0, "").start()
    throw(A, [(b"\xff" * 6 + mac(away) + b"\x88\xb5" + b"h" * 46).hex(),
              (mac(away) + mac(MAC_A) + b"\x88\xb5" + b"r" * 46).hex()])
    s.stop()
    return [p[:6] for p in got_of(s)].count(mac(away)) == 1


def t_cable():
    need_in(A, "perl")

    def want(cable, when):
        out = must(cli("dump", "lans", L1, quiet=True), "dump lans")
        if ("a cable" in out) != cable or ("macs" in out) == cable:
            raise Fail("%s, dump lans says:\n%s" % (when, out))
        if reached("02:00:00:00:0c:01") != cable:
            raise Fail("%s, a frame for a machine heard on the side of its "
                       "sender %s" % (when, "is lost" if cable else "crosses"))
    want(True, "2 ports")
    must(cli("plug", Y, "eth0", L1), "plug")
    want(False, "3 ports")
    must(cli("unplug", Y, "eth0", L1), "unplug")
    want(True, "2 ports again")
    print("      2 ports: a cable, that loses no machine; 3: a switch; 2 again")


def macs_of(lan):
    out = must(cli("dump", "lans", lan, quiet=True), "dump lans")
    return int(re.search(r"(\d+) macs learnt", out).group(1))


def t_macs():
    need_in(A, "perl")
    must(cli("plug", Y, "eth0", L1), "plug")
    mark = ti.syslog_mark()
    throw(A, ["macs 9000"])
    nb = macs_of(L1)
    if nb == 0:
        raise Skip("a kernel before 6.7 neither counts nor bounds them")
    if nb != 8192:
        raise Fail("%d macs learnt from 9000, 8192 kept at most" % nb)
    kerr(mark, "a lan full of macs", "lan %s: 8192 macs learnt" % L1,
         timeout=25)
    ping(A, IP[B], 3)
    must(cli("unplug", Y, "eth0", L1), "unplug")
    print("      9000 macs thrown, 8192 kept, said once")


def crosses(secs):
    """the seconds until A reaches C, None after secs"""
    t0 = time.time()
    while time.time() - t0 < secs:
        if " 0% packet loss" in ssh(A, "ping -c 2 -i 0.2 -W 1 %s; true" % IP[C],
                                    check=False):
            return time.time() - t0
    return None


def said_of_lans():
    return "".join(cli("dump", "lans", lan, quiet=True).stdout
                   for lan in (L1, L2))


def broadcast_seen():
    """how many times B sees one broadcast of A"""
    s = Sniff(B, 0, "").start()
    one = b"\xff" * 6 + mac(MAC_A) + b"\x88\xb5" + b"loop" * 12
    throw(A, [one.hex()])
    s.stop()
    return s.packets.count(one)


def t_loop():
    for lan in (L1, L2):
        must(cli("cnf", lan, "stp=on"), "cnf %s stp=on" % lan)
    for node in (X, Y):
        for i, lan in enumerate((L1, L2)):
            must(cli("plug", node, "eth%d" % i, lan), "plug")
    took = crosses(30)
    if took is None:
        raise Fail("%s does not reach %s over the loop, stp on" % (A, C))
    print("      the loop: open after %.0f s" % took)
    if has(A, "perl"):
        nb = broadcast_seen()
        if nb != 1:
            raise Fail("a broadcast is seen %d times over the loop, stp on"
                       % nb)
        print("      a broadcast seen once")
    # one of the two carries the traffic, each cut in turn
    for node in (X, Y):
        must(cli("cnf", node, "eth0", "link=down"), "cnf %s link=down" % node)
        took = crosses(15)
        if took is None:
            raise Fail("%s cut, %s does not reach %s in 15 s\n%s"
                       % (node, A, C, said_of_lans()))
        print("      %s cut: %s reaches %s after %.1f s" % (node, A, C, took))
        must(cli("cnf", node, "eth0", "link=up"), "cnf %s link=up" % node)
        time.sleep(6)
    must(cli("unplug", Y, "eth0", L1), "unplug")
    for lan in (L1, L2):
        must(cli("cnf", lan, "stp=off"), "cnf %s stp=off" % lan)
    if crosses(5) is None:
        raise Fail("stp off, %s alone: %s does not reach %s" % (X, A, C))


def sub_lan_wire():
    clean(A, B, C, X, Y)
    try:
        for n in (A, B, C):
            add_cnt(n, "s")
        for n in (X, Y):
            add_cnt(n, "vv")
        for n in (A, B, C, X, Y):
            wait_answer(n)
        for n, lan in ((A, L1), (B, L1), (C, L2)):
            must(cli("plug", n, "eth0", lan), "plug")
            address(n, 0, IP[n] + "/24")
        ssh(A, "ip link set dev eth0 address " + MAC_A)
        # wires too, that learn nothing: C heard through X, Y would look for it
        # on the side of L1 until C speaks again
        for n in (X, Y):
            ssh(n, "ip link add br0 type bridge forward_delay 0 ageing_time 0 "
                   "mcast_snooping 0; ip link set br0 up; for i in 0 1; do "
                   "ip link set eth$i master br0 up; done")
        steps(t_frames, t_port_macs, t_cable, t_macs, t_loop)
        for n in (A, B, C, X, Y):
            delete(n)
    finally:
        clean(A, B, C, X, Y)


if __name__ == "__main__":
    run("a lan is a wire", sub_lan_wire)
