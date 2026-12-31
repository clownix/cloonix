#!/usr/bin/env python3
"""sub_lab - the lines of the client made of several requests, cloonix_lab.py:
cnf ip= and gw= set in the guests of a net of three, pinged at the first try,
the address of the same family replaced, a route kept when nothing changes,
the address of a machine gone taken by another and known of its neighbour,
ip=off, gw=off, what cannot be refused with the right line; dump commands
--ip gives the net back, addresses and routes; open, a port of a guest here:
25 connections of 3 MB at once, each whole, nothing left of them in the guest,
nobody listening said, ctrl-c; test, a file of checks that hold, one of checks
that do not, the files refused; wait; sniff all, a ping seen on each cable in
the order of the road, in lines and in a pcapng; outage, the time of a cable
cut by hand, of a road that heals, of one that does not, the ping killed; dump
last, the net before two del all, played again; a cable between two machines,
plug with two ends, its lan found, named, refused; the track of a gpx, its machine
moving along it, the tracks refused.
"""
import os
import re
import shlex
import signal
import socket
import struct
import subprocess
import threading
import time
from sublib import *
from sub_leg_wait import FREEZE
import testitall as ti

PC, R1, SRV, HEIR = "tisubMp", "tisubMr", "tisubMs", "tisubMh"
L1, L2 = "tisubM1", "tisubM2"
PC_IP, SRV_IP = "10.31.1.2", "10.31.2.2"


def cables():
    for n, i, lan in ((PC, 0, L1), (R1, 0, L1), (R1, 1, L2), (SRV, 0, L2)):
        must(cli("plug", n, "eth%d" % i, lan), "plug")


def addresses():
    """pc - r1 - srv, one line of cnf for each interface."""
    for n, i, words in ((PC, 0, ["ip=%s/24" % PC_IP, "gw=10.31.1.1"]),
                        (R1, 0, ["ip=10.31.1.1/24"]),
                        (R1, 1, ["ip=10.31.2.1/24"]),
                        (SRV, 0, ["ip=%s/24" % SRV_IP, "gw=10.31.2.1"])):
        must(cli("cnf", n, "eth%d" % i, *words), "cnf ip=")
    ssh(R1, "sysctl -qw net.ipv4.ip_forward=1")


def build():
    clean(PC, R1, SRV)
    add_cnt(PC, "v")
    add_cnt(R1, "vv")
    add_cnt(SRV, "v")
    cables()
    addresses()


def refused(words, rc, *said):
    """That line ends with rc and holds each text."""
    r = cli(*words)
    got = " ".join((r.stdout + r.stderr).split())
    if r.returncode != rc or any(s not in got for s in said):
        raise Fail("cloonix cli %s %s: exit %d and %s wanted, exit %d: %s"
                   % (NET, " ".join(words), rc, " | ".join(said),
                      r.returncode, got[:600]))


def t_ip():
    ping(PC, SRV_IP, 1)
    must(cli("cnf", PC, "eth0", "ip=%s/24" % PC_IP), "the same address again")
    if "10.31.1.1" not in ssh(PC, "ip route show default"):
        raise Fail("the default route went with an address set twice")
    must(cli("cnf", PC, "ip=10.31.1.3/24"), "no interface named")
    has = ssh(PC, "ip -o addr show dev eth0")
    if "10.31.1.3/24" not in has or PC_IP + "/" in has:
        raise Fail("the address was not replaced: %s" % has)
    must(cli("cnf", PC, "eth0", "ip=off"), "ip=off")
    if "inet " in ssh(PC, "ip -o addr show dev eth0"):
        raise Fail("ip=off left an address")
    addresses()
    must(cli("cnf", PC, "eth0", "gw=off"), "gw=off")
    if ssh(PC, "ip route show default").strip():
        raise Fail("gw=off left the default route")
    addresses()
    if host_v6():
        for n, a in ((PC, "fd31::2/64"), (R1, "fd31::1/64")):
            must(cli("cnf", n, "eth0", "ip=" + a), "ip= of ipv6")
        ping(PC, SRV_IP, 1)
        ssh(PC, "for i in 1 2 3 4 5; do ping -c 1 -W 1 fd31::1 && exit 0; "
                "done; exit 1")
        must(cli("cnf", R1, "eth0", "ip=off"), "ip=off")
        addresses()


def t_ip_taken():
    """A machine takes the address another had: the lan is told, nobody waits
    for its arp table to grow old."""
    ping(R1, SRV_IP, 1)
    must(cli("cnf", SRV, "eth0", "ip=off"), "ip=off")
    try:
        add_cnt(HEIR, "v")
        must(cli("plug", HEIR, "eth0", L2), "plug")
        must(cli("cnf", HEIR, "eth0", "ip=%s/24" % SRV_IP), "cnf ip=")
        mac = ssh(HEIR, "cat /sys/class/net/eth0/address").strip()
        knows = ssh(R1, "ip neigh show " + SRV_IP)
        if mac not in knows:
            raise Fail("%s has the address now, by %s; %s still says: %s"
                       % (HEIR, mac, R1, knows.strip()))
        ping(R1, SRV_IP, 1)
    finally:
        clean(HEIR)
        addresses()


def t_ip_refused():
    each("lines", (
        ((PC, "eth0", "ip=10.31.1.2"), 2, "has no mask", "ip=10.31.1.2/24"),
        ((PC, "eth0", "ip=10.31.1.0/24"), 2, "ip=10.31.1.1/24"),
        ((PC, "eth0", "ip=toto"), 2, "ip=10.0.0.1/24"),
        ((PC, "eth0", "gw=toto"), 2, "gw=10.0.0.254"),
        ((PC, "eth0", "ip=1.1.1.1/24", "x=3"), 2, "come alone"),
        ((PC, "eth5", "ip=1.1.1.1/24"), 1, "eth5"),
        ((PC, "eth0", "gw=9.9.9.9"), 1, "is on no network of"),
        (("tisubNoGhost", "eth0", "ip=1.1.1.1/24"), 1, "no machine of that")),
        lambda case: refused(("cnf",) + case[0], *case[1:]))
    ping(PC, SRV_IP, 1)


def t_dump_ip():
    ssh(PC, "ip addr add 10.31.1.77/24 dev eth0")
    ssh(PC, "ip link add br0 type bridge; ip addr add 10.32.0.1/24 dev br0")
    r = cli("dump", "commands", "--ip")
    must(r, "dump commands --ip")
    if "br0 of %s" % PC not in r.stderr:
        raise Fail("the bridge of %s is not said: %s" % (PC, r.stderr))
    mine = [l for l in r.stdout.splitlines()
            if re.search(r" (%s|%s|%s) " % (PC, R1, SRV), l)]
    clean(PC, R1, SRV)
    for l in mine:
        must(cli(*shlex.split(l.replace("< /dev/null", ""))[3:]), l)
    ssh(R1, "sysctl -qw net.ipv4.ip_forward=1")
    ping(PC, SRV_IP, 1)
    if "10.31.1.77/24" not in ssh(PC, "ip -o addr show dev eth0"):
        raise Fail("the second address did not come back")


# 3 MB to each connection, then silent as a server that keeps it
SERVER = r"""use IO::Socket::INET;
my $s = IO::Socket::INET->new(LocalPort => 80, Listen => 50, ReuseAddr => 1)
  or die; $SIG{CHLD} = "IGNORE";
while (my $c = $s->accept) { if (!fork) { my $l;
  while ($l = <$c>) { last if $l =~ /^\r?\n/ }
  print $c "HTTP/1.1 200 OK\r\nContent-Length: 3000000\r\n\r\n",
    "cloonix " x 375000; sleep 60; exit } close $c }
"""


class Open:
    """cloonix cli <net> open, until ctrl-c."""

    def __init__(self, *words):
        show("cloonix cli %s open %s" % (NET, " ".join(words)))
        self.p = subprocess.Popen(CLOONIX + ["cli", NET, "open"] + list(words),
                                  stdout=subprocess.PIPE, text=True,
                                  stderr=subprocess.PIPE)
        said = self.p.stdout.readline()
        got = re.search(r"127\.0\.0\.1:(\d+) is port", said)
        if not got:
            raise Fail("open %s: %s" % (" ".join(words), said +
                                        self.p.stderr.read()))
        self.port = int(got.group(1))

    def get(self):
        with socket.create_connection(("127.0.0.1", self.port), 20) as s:
            s.sendall(b"GET / HTTP/1.1\r\n\r\n")
            data = b""
            while b"\r\n\r\n" not in data or \
                    len(data.split(b"\r\n\r\n", 1)[1]) < 3000000:
                more = s.recv(65536)
                if not more:
                    break
                data += more
            return data.split(b"\r\n\r\n", 1)[-1]

    def end(self):
        self.p.send_signal(signal.SIGINT)
        err = self.p.communicate(timeout=10)[1]
        if self.p.returncode:
            raise Fail("open ended by ctrl-c: exit %d %s"
                       % (self.p.returncode, err))
        return err


def t_open():
    need_in(SRV, "perl")
    ssh(SRV, "cat > /root/s.pl <<'E'\n%s\nE\nnohup perl /root/s.pl "
             "> /dev/null 2>&1 &" % SERVER)
    ssh(SRV, "for i in {1..100}; do grep -q ':0050 0*:0000 0A' "
             "/proc/net/tcp && exit 0; sleep 0.1; done; exit 1")
    way = Open(SRV, "80")
    other = Open(SRV, "80")
    if other.port == way.port:
        raise Fail("two open on one port, %d" % way.port)
    refused(("open", SRV, "%d:80" % way.port), 1, "cannot be taken",
            "open %s 80" % SRV)
    got = []
    show("25 connections at once to 127.0.0.1:%d" % way.port)
    jobs = [threading.Thread(target=lambda: got.append(way.get()))
            for _ in range(25)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join(60)
    whole = len([d for d in got if d == b"cloonix " * 375000])
    if whole != 25:
        raise Fail("%d of 25 connections had the 3 MB of the guest" % whole)
    end = time.time() + 30
    while time.time() < end and ssh(SRV, "pgrep -c cat || true",
                                    quiet=True).strip() != "0":
        time.sleep(1)
    if time.time() >= end:
        raise Fail("the connections closed leave their cat in %s" % SRV)
    err = way.end()
    if "the next ones wait" not in err:
        raise Fail("25 at once: no warning, %s" % err)
    other.end()
    way = Open(SRV, "81")
    try:
        way.get()
    except ConnectionResetError:
        pass
    if "nothing listens on port 81 of %s" % SRV not in way.end():
        raise Fail("a port nobody listens on is not said")
    each("lines", (
        (("open", SRV), 2, "open %s 80" % SRV),
        (("open", SRV, "http"), 2, "http is not a port"),
        (("open", "tisubNoGhost", "80"), 1, "no machine of that")),
        lambda case: refused(*case))


CHECKS = """# the lab of the test

{pc} ping -c 1 -W 1 {srv_ip}            within 20
{pc} ip route show default | grep -c via   says "^1$"   # a pipe of the guest
{r1} echo "it says so" within 0 says 'says' never nothing
{pc} ping -c 1 -W 1 10.31.9.9 fails
cloonix cli {net} cnf {srv} eth0 link=down
{pc} ping -c 1 -W 1 {srv_ip}            fails
cloonix cli {net} cnf {srv} eth0 link=up
{pc} ping -c 1 -W 1 {srv_ip}            within 20
"""
WRONG = """{pc} echo one says two
{pc} echo one never one
{pc} pnig 1.1.1.1 fails
{pc} true fails
tisubNoGhost true fails
{pc} true
"""


def test_file(text, *more):
    """cloonix cli <net> test on that text: (exit, stdout, stderr)"""
    path = "/tmp/tisub_lab_%d.txt" % os.getpid()
    with open(path, "w") as f:
        f.write(text.format(net=NET, pc=PC, r1=R1, srv=SRV, srv_ip=SRV_IP))
    r = cli("test", path, *more)
    os.unlink(path)
    return r.returncode, r.stdout, r.stderr


def t_test():
    rc, out, err = test_file(CHECKS)
    if rc or "1..8\n" not in out or "not ok" in out or \
            "# 8 of 8 hold" not in out:
        raise Fail("eight checks that hold: exit %d\n%s%s" % (rc, out, err))
    rc, out, err = test_file(WRONG)
    bad = [l.split()[2] for l in out.splitlines() if l.startswith("not ok")]
    if rc != 1 or bad != ["1", "2", "3", "4", "5"] or \
            "# 1 of 6 hold" not in out:
        raise Fail("five checks that do not hold, one that does: exit %d\n"
                   "%s%s" % (rc, out, err))

    def case(one):
        rc, out, err = test_file(one[0])
        if rc != 2 or one[1] not in " ".join(err.split()) or out:
            raise Fail("%r: exit 2 and '%s' wanted, exit %d: %s%s"
                       % (one[0], one[1], rc, out, err))
    each("files", (
        ("{pc} true\n{pc} echo 'a\n", "line 2 "),
        ("{pc} echo 'a\n", "a quote is not closed"),
        ("{pc}\n", "a guest, then a command"),
        ("{pc} true within\n", "within wants a value"),
        ("{pc} true within soon\n", "within"),
        ("{pc} true says '('\n", "says"),
        ("{pc} true fails now\n", "now is not one of")), case)
    refused(("test", "/tmp/tisubNoFile"), 2, "cannot be read")
    refused(("test", "/dev/null"), 2, "holds no check")
    refused(("test",), 2, "test takes a lab.yml")


def t_wait():
    clean(SRV)
    add_cnt(SRV, "v")
    must(cli("wait", SRV, PC), "wait")
    must(cli("ssh", SRV, "true"), "the first ssh after a wait")
    must(cli("wait", "all"), "wait all")
    ssh(SRV, FREEZE)
    ti.wait_agent_gone(SRV, timeout=40)
    show("cloonix --wait 3 cli %s wait %s" % (NET, SRV))
    r = cli("wait", SRV, ack=3, quiet=True)
    if r.returncode != 1 or "why %s" % SRV not in r.stderr:
        raise Fail("wait 3 s for a guest whose agent is stopped: exit %d %s"
                   % (r.returncode, r.stderr))
    show("cloonix cli %s wait %s &" % (NET, SRV))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "wait", SRV],
                         stderr=subprocess.PIPE, text=True)
    time.sleep(1)
    must(cli("del", SRV), "del of what is waited for")
    try:
        said = p.communicate(timeout=15)[1]
    except subprocess.TimeoutExpired:
        p.kill()
        raise Fail("a guest deleted is still waited for 15 s later")
    if p.returncode != 1 or "no more in the net: %s" % SRV not in said:
        raise Fail("wait for a guest that is deleted: exit %d %s"
                   % (p.returncode, said))
    build()
    refused(("wait", "tisubNoGhost"), 1, "no machine is called")
    refused(("wait",), 2, "wait all")
    refused(("wait", "all", "60"), 2, "cloonix --wait 60 cli")


def t_ssh_all():
    r = cli("ssh", "all", "hostname; ip route show default | wc -l")
    got = [l.split() for l in r.stdout.splitlines()]
    want = [[PC, PC], [PC, "1"], [R1, R1], [R1, "0"], [SRV, SRV], [SRV, "1"]]
    if r.returncode or got != want:
        raise Fail("ssh all: exit %d %s, %s wanted" % (r.returncode, got,
                                                       want))
    refused(("ssh", "all", "test $(hostname) != %s" % R1), 1, "%s exit 1" % R1)
    refused(("ssh", "all"), 2, "wants a command")


def all_cables(*words, during=lambda: ping(PC, SRV_IP, 1)):
    """cloonix cli <net> sniff all while pc pings srv once: its stdout."""
    show("cloonix cli %s sniff all %s" % (NET, " ".join(words)))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff", "all"] + list(words),
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    took = b""
    while not took.startswith(b"# waiting"):
        took = p.stderr.readline()
        if not took:
            raise Fail("sniff all: exit %s" % p.wait())
    time.sleep(1.5)
    during()
    time.sleep(1)
    p.send_signal(signal.SIGINT)
    out, err = p.communicate(timeout=20)
    if p.returncode:
        raise Fail("sniff all %s: exit %d %s" % (" ".join(words),
                                                 p.returncode, err.decode()))
    return out


def blocks(data):
    """(type, body) of the blocks of a pcapng."""
    off = 0
    while off < len(data):
        kind, size = struct.unpack_from("<II", data, off)
        if size < 12 or off + size > len(data) or \
                struct.unpack_from("<I", data, off + size - 4)[0] != size:
            raise Fail("the pcapng is broken at %d of %d" % (off, len(data)))
        yield kind, data[off + 8:off + size - 4]
        off += size


def t_sniff_all():
    ping(PC, SRV_IP, 1)
    road = ["%s eth0" % PC, "%s eth0" % R1, "%s eth1" % R1, "%s eth0" % SRV]
    out = all_cables("icmp").decode()
    for what, way in (("request", road), ("reply", road[::-1])):
        at = {}
        for l in out.splitlines():
            m = re.match(r"\s*([\d.]+)  (\S+ eth\d) .* icmp echo %s seq 1 "
                         % what, l)
            if m:
                at[m.group(2)] = float(m.group(1))
        if sorted(at) != sorted(road) or \
                [at[n] for n in way] != sorted(at.values()):
            raise Fail("the echo %s is not seen along %s:\n%s"
                       % (what, way, out))
    got = list(blocks(all_cables("--pcap", "icmp")))
    names = [b[12:12 + struct.unpack_from("<H", b, 10)[0]].decode()
             for k, b in got if k == 1]
    frames = [struct.unpack_from("<I", b)[0] for k, b in got if k == 6]
    if got[0][0] != 0x0a0d0d0a or sorted(names) != sorted(road) or \
            sorted(frames) != [0, 0, 1, 1, 2, 2, 3, 3]:
        raise Fail("the pcapng of one ping has the interfaces %s and frames "
                   "of the interfaces %s" % (names, frames))
    refused(("sniff", "all", "icmp", "and"), 1, "bad filter")
    refused(("sniff", "all", "--line"), 2, "sniff all --pcap")
    for n, i in ((PC, 0), (R1, 0), (R1, 1), (SRV, 0)):
        must(cli("cnf", n, "eth%d" % i, "sniff=off"), "sniff=off")


# what no guest here sends: a frame, its line
V4 = "0800 45000014 0001%s 40%02x0000 0a000001 0a000002"
FRAMES = (
    ("8100 0005 0806 0001080006040001 020000000001 0a000001 000000000000 "
     "0a000002", "vlan 5 arp who has 10.0.0.2, says 10.0.0.1"),
    ("0026 424203 0000", "spanning tree"), ("0026 aaaa03 0000", "llc"),
    (V4 % ("0010", 17),
     "10.0.0.1 > 10.0.0.2 fragment"),
    (V4 % ("0000", 89),
     "10.0.0.1 > 10.0.0.2 ospf"),
    (V4 % ("0000", 200),
     "10.0.0.1 > 10.0.0.2 ip proto 200"),
    ("86dd 60000000 0008 3a ff fe80%s01 ff02%s01 8700 0000 00000000" % (
        ("00" * 13,) * 2), "fe80::1 > ff02::1 icmp neighbour solicitation"),
    ("88cc 0000", "ethertype 0x88cc"))


def t_frames():
    """The words of sniff all for an arp, a tcp, a udp and its refusal."""
    lab, = client_modules("lab")
    for text, want in FRAMES:
        got = lab.frame_line(b"\2" * 12 + bytes.fromhex(text))
        if got != want:
            raise Fail("%s is told as %s, not %s" % (text, got, want))

    def talk():
        ssh(PC, "ip neigh flush dev eth0; (echo > /dev/tcp/%s/81) 2>&1; "
                "echo x > /dev/udp/%s/82" % (SRV_IP, SRV_IP), check=False)
    out = all_cables(during=talk).decode()
    for line in ("arp who has 10.31.1.1, says " + PC_IP,
                 "arp 10.31.1.1 is at [0-9a-f:]{17}",
                 r"%s\.\d+ > %s\.81 tcp S " % (PC_IP, SRV_IP),
                 r"%s\.81 > %s\.\d+ tcp RA " % (SRV_IP, PC_IP),
                 r"%s\.\d+ > %s\.82 udp " % (PC_IP, SRV_IP),
                 "%s > %s icmp unreachable" % (SRV_IP, PC_IP)):
        if not re.search(r"^ +[\d.]+  %s eth0 +%s.* bytes$" % (PC, line), out,
                         re.M):
            raise Fail("sniff all has no line '%s' of %s:\n%s" % (line, PC,
                                                                  out))


def t_dump_last():
    must(cli("cnf", PC, "note=it's before | after"), "note")
    before = must(cli("dump", "commands"), "dump commands").splitlines()
    for _ in range(2):
        must(cli("del", "all"), "del all")
    last = must(cli("dump", "last"), "dump last").splitlines()
    if not last[0].startswith("# %s on " % NET) or last[1:] != before:
        raise Fail("dump last after two del all:\n%s\nthe net before:\n%s"
                   % ("\n".join(last), "\n".join(before)))
    for l in last[1:]:
        must(cli(*shlex.split(l)[3:]), l)
    again = must(cli("dump", "commands"), "dump commands").splitlines()
    if sorted(again) != sorted(before):
        raise Fail("the net of dump last is not the one before:\n%s"
                   % "\n".join(again))
    addresses()


def hole(text):
    """The seconds of the first hole said, 0 with none."""
    m = re.search(r"no answer for ([\d.]+) s", text)
    return float(m.group(1)) if m else 0


def t_outage():
    r = cli("outage", PC, SRV, "cut", SRV, "eth0", ack=4)
    if r.returncode != 1 or "no answer for 4 s, still none" not in r.stdout \
            or "answers again" not in r.stdout:
        raise Fail("the one cable cut: exit 1 wanted, %d\n%s%s"
                   % (r.returncode, r.stdout, r.stderr))
    if "link=down" in must(cli("dump", "commands"), "dump commands"):
        raise Fail("outage left a cable cut")
    show("cloonix cli %s outage %s %s, a cable cut for 2 s by hand"
         % (NET, PC, SRV_IP))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "outage", PC, SRV_IP],
                         stdout=subprocess.PIPE, text=True,
                         stderr=subprocess.PIPE)
    if "reaches" not in p.stdout.readline():
        raise Fail("outage does not begin: %s" % p.stderr.read())
    t0 = time.time()
    must(cli("cnf", SRV, "eth0", "link=down"), "link=down")
    time.sleep(2)
    must(cli("cnf", SRV, "eth0", "link=up"), "link=up")
    most = time.time() - t0
    said = p.stdout.readline()
    p.send_signal(signal.SIGINT)
    p.communicate(timeout=10)
    if p.returncode or not 1.9 <= hole(said) <= most + 0.5:
        raise Fail("a cable cut for 2 to %.1f s: outage says %r, exit %d"
                   % (most, said, p.returncode))
    show("cloonix cli %s outage %s %s, its ping killed" % (NET, PC, SRV_IP))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "outage", PC, SRV_IP],
                         stdout=subprocess.PIPE, text=True,
                         stderr=subprocess.PIPE)
    p.stdout.readline()
    ssh(PC, "pkill ping")
    out, err = p.communicate(timeout=20)
    if p.returncode != 1 or "has ended" not in err or "still none" in out:
        raise Fail("a ping that ends is not said: exit %d %s%s"
                   % (p.returncode, out, err))
    refused(("outage", PC, "10.31.9.9"), 1, "does not reach")
    refused(("outage", PC), 2, "cut r1 eth1")
    refused(("outage", PC, SRV_IP, "cut", R1, "eth7"), 1, "has no eth7")


def t_outage_heals():
    """two roads, the second taken by a script when the first is silent"""
    clean(SRV)
    add_cnt(SRV, "vv")
    must(cli("plug", SRV, "eth0", L1), "plug")
    must(cli("plug", SRV, "eth1", L2), "plug")
    must(cli("cnf", SRV, "eth0", "ip=10.31.1.9/24"), "cnf ip=")
    must(cli("cnf", SRV, "eth1", "ip=10.31.2.9/24", "gw=10.31.2.1"), "cnf")
    ssh(SRV, "ip link set lo up; ip addr add 10.33.0.9/32 dev lo; "
             "sysctl -qw net.ipv4.conf.all.ignore_routes_with_linkdown=1")
    ssh(R1, "ip route replace 10.33.0.9 via 10.31.2.9")
    ssh(PC, "ip route replace 10.33.0.9 via 10.31.1.9")
    ssh(PC, "nohup sh -c 'while sleep 0.2; do ping -c 1 -W 1 10.31.1.9 || "
            "ip route replace 10.33.0.9 via 10.31.1.1; done' "
            "> /dev/null 2>&1 &")
    r = cli("outage", PC, "10.33.0.9", "cut", SRV, "eth0")
    if r.returncode or not 0.5 < hole(r.stdout) < 20:
        raise Fail("a road that heals in some 2 s: exit %d\n%s%s"
                   % (r.returncode, r.stdout, r.stderr))
    print("      %s" % r.stdout.strip().replace("\n", "\n      "))
    build()


def gpx(points, time_of=lambda s: "2026-05-01T10:%02d:%02d.250Z"
        % (s // 60, s % 60)):
    """A gpx of (seconds, latitude, longitude); its path."""
    path = "/tmp/tisub_lab_%d.GPX" % os.getpid()
    with open(path, "w") as f:
        f.write('<?xml version="1.0"?><gpx xmlns="http://www.topografix.com/'
                'GPX/1/1"><trk><trkseg>%s</trkseg></trk></gpx>' % "".join(
                    '<trkpt lat="%.6f" lon="%.6f"><ele>35</ele>%s</trkpt>'
                    % (lat, lon, "<time>%s</time>" % time_of(s)
                       if time_of else "") for s, lat, lon in points))
    return path


def place_now(node):
    m = re.search(r"^\s*%s\s+x=(\S+) y=(\S+)" % node,
                  must(cli("dump", "map"), "dump map"), re.M)
    if not m:
        raise Fail("%s is not on the map" % node)
    return float(m.group(1)), float(m.group(2))


def t_gpx():
    """an hour north-east at 1e-5 degree a second, from the Eiffel tower"""
    walk = [(s, 48.8584 + s * 1e-5, 2.2945 + s * 1e-5) for s in range(3600)]
    path = gpx(walk)
    r = cli("cnf", PC, "map", "path=" + path)
    t0 = time.time()
    must(r, "path= of a gpx")
    if "cnf map lat=48.85840 lon=2.29450" not in r.stderr:
        raise Fail("the map does not say that it moved: %s" % r.stderr)
    for wait in (1, 10):
        time.sleep(wait)
        (x, y), s = place_now(PC), time.time() - t0
        if abs(y - s * 1.1132) > 6 or abs(x - s * 0.7324) > 6:
            raise Fail("after %.0f s of the track: x=%.1f y=%.1f, x=%.1f "
                       "y=%.1f wanted" % (s, x, y, s * 0.7324, s * 1.1132))
    must(cli("cnf", R1, "map", "x=10", "y=10"), "map")
    each("tracks", (
        (gpx, [(0, 10.0, 10.0), (9, 10.1, 10.0)], "where %s are" % R1),
        (gpx, [(0, 48.8, 2.2), (9, 58.8, 2.2)], "away from its start"),
        (lambda p: gpx(p, None), walk[:9], "has no time"),
        (gpx, [], "has no track")),
        lambda case: refused(("cnf", PC, "map", "path=" + case[0](case[1])),
                             2, case[2]))
    with open(path, "w") as f:
        f.write("0 0 0\n")
    refused(("cnf", PC, "map", "path=" + path), 2, "is not a gpx")
    os.unlink(path)
    refused(("cnf", PC, "map", "path=" + path), 2, "cannot be read")
    for n in (PC, R1):
        must(cli("cnf", n, "map", "off"), "map off")
    must(cli("cnf", "map", *MAP_ORIGIN), "the origin put back")


def t_cable():
    """plug <name> <interface> <name> <interface>, the lan found or named."""
    def lan(name, itf, want):
        got = [l.split()[-1] for l in cli("dump", "commands").stdout.split(
            "\n") if (" plug %s %s " % (name, itf)) in l]
        if got != want:
            raise Fail("%s %s is on %s, %s wanted" % (name, itf, got, want))
    own = "%s-%s" % (PC, SRV)
    for n, i in ((PC, 0), (R1, 0), (R1, 1), (SRV, 0)):
        must(cli("unplug", n, "eth%d" % i), "unplug")
    try:
        r = cli("plug", PC, "eth0", SRV, "eth0")
        must(r, "a cable")
        if "are on " + own not in r.stderr:
            raise Fail("the name of the lan is not said: %s" % r.stderr)
        ssh(PC, "ip addr flush dev eth0; ip addr add 10.33.0.1/24 dev eth0")
        ssh(SRV, "ip addr flush dev eth0; ip addr add 10.33.0.2/24 dev eth0")
        ping(PC, "10.33.0.2", 1)
        if "already" not in cli("plug", SRV, "eth0", PC, "eth0").stderr:
            raise Fail("the same cable is not said to be there")
        # an end that has its lan gives it, the first free interface else
        must(cli("plug", R1, PC, "eth0"), "a third on the cable")
        lan(R1, "eth0", [own])
        must(cli("unplug", R1, "eth0"), "unplug")
        must(cli("unplug", PC, "eth0"), "unplug")
        must(cli("plug", PC, "eth0", R1, "eth1"), "a cable")
        must(cli("unplug", PC, "eth0"), "unplug")
        # its name is taken, by a lan
        must(cli("plug", R1, "eth0", own + "-2"), "plug")
        must(cli("unplug", R1, "eth1"), "unplug")
        must(cli("unplug", SRV, "eth0"), "unplug")
        must(cli("plug", R1, "eth1", own), "plug")
        must(cli("plug", PC, "eth0", SRV, "eth0"), "a cable")
        lan(PC, "eth0", [own + "-3"])
        lan(SRV, "eth0", [own + "-3"])
        refused(("plug", PC, "eth0", R1, "eth0"), 1, "both are cabled",
                "unplug %s eth0" % PC)
        refused(("plug", PC, "eth0", PC, "eth0"), 2, "two ends")
        refused(("plug", PC, R1), 1, "has no interface free")
        refused(("plug", PC, "eth0", "tisubNoGhost", "eth0"), 1, "no item is")
        must(cli("unplug", PC, "eth0"), "unplug")
        # the second end refused: the first is taken off again
        refused(("plug", PC, "eth0", R1, "eth7"), 1, "has no eth7")
        lan(PC, "eth0", [])
    finally:
        build()


def sub_lab():
    try:
        build()
        steps(t_ip, t_ip_taken, t_ip_refused, t_dump_ip, t_open, t_test,
              t_wait, t_ssh_all, t_sniff_all, t_frames, t_outage, t_outage_heals,
              t_dump_last, t_cable, t_gpx, mend=build)
    finally:
        clean(PC, R1, SRV, HEIR)


if __name__ == "__main__":
    run("the lines of several requests", sub_lab)
