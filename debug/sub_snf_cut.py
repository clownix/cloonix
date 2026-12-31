#!/usr/bin/env python3
"""sub_snf_cut - a capture shows the frames of a cable, cut and finished: the
kernel of a container hands over a large segment and leaves its checksum to
who sends it, the capture reads it so and cuts it itself.

    A, B -- L        both sniffed, 150 kB of tcp from B to A

On the bare cable, then in every kind of tunnel the kernel of the host has (a
vlan, two, a vxlan, a geneve, a gre, a gretap, an ipip): no frame of the two
captures is longer than the mtu, every checksum in it is right, outer and
inner, the tcp stream is whole and the two hold the same frames. On the bare
cable the port counts fewer frames than the capture shows: they were of up to
64 kB at the source.
"""
import collections
import re
from sublib import *

A, B, L = "tisubXa", "tisubXb", "tisubXl"
SIZE = 150000
BARE = "the bare cable"

# perl, in every debian: gives SIZE bytes to who connects, takes them
GIVE = r"""perl -MIO::Socket::INET -e '
$s = IO::Socket::INET->new(LocalPort => 5000, Listen => 1, ReuseAddr => 1)
  or die "listen: $!";
alarm 20; $c = $s->accept; print $c "x" x %d; close $c;' """ % SIZE
TAKE = r"""perl -MIO::Socket::INET -e '
alarm 20; $c = IO::Socket::INET->new(PeerAddr => "%s:5000")
  or die "connect: $!"; while (read($c, $b, 65536)) { $n += length $b; }
print "$n\n";' """

# what, its interface on each side: %(me)s, %(far)s the addresses of the
# cable, %(n)d 1 or 2; the address of the far end by it
V4 = "ip addr add 10.9.%(k)d.%(n)d/24 dev %(dev)s; ip link set %(dev)s up; "
TUNNELS = (
    ("vlan", "ip link add link eth0 name cutv type vlan id 42; ", "cutv"),
    ("two vlans", "ip link add link eth0 name cutq type vlan proto 802.1ad id "
     "7; ip link set cutq up; ip link add link cutq name cutw type vlan id 8; ",
     "cutw"),
    ("vxlan", "ip link add cutx mtu 1400 type vxlan id 5 dstport 4789 "
     "local %(me)s remote %(far)s; ", "cutx"),
    ("vxlan, udp checksum", "ip link add cuty mtu 1400 type vxlan id 6 "
     "dstport 4789 local %(me)s remote %(far)s udpcsum; ", "cuty"),
    ("geneve", "ip link add cutg mtu 1400 type geneve id 5 remote %(far)s; ",
     "cutg"),
    ("gre", "ip link add cutr type gre local %(me)s remote %(far)s; ", "cutr"),
    ("gretap with a key", "ip link add cutt type gretap local %(me)s remote "
     "%(far)s key 9; ", "cutt"),
    ("ipip", "ip link add cuti type ipip local %(me)s remote %(far)s; ", "cuti"),
)


def fold(data, s=0):
    if len(data) % 2:
        data += b"\0"
    s += sum(struct.unpack(">%dH" % (len(data) // 2), data))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return s


def look(p, seen, ours):
    """what is wrong in the frame p, None for nothing; the bytes of its tcp in
    seen, itself in ours when it is of the exchange"""
    frame, n, typ = p, 14, p[12:14]
    while True:
        while typ in (b"\x81\0", b"\x88\xa8"):
            typ, n = p[n + 2:n + 4], n + 4
        if typ == b"\x88\x47":
            while not p[n + 2] & 1:
                n += 4
            n += 4
            typ = b"\x08\0" if p[n] >> 4 == 4 else b"\x86\xdd"
        if typ == b"\x08\0":
            size, proto = struct.unpack(">H", p[n + 2:n + 4])[0], p[n + 9]
            if fold(p[n:n + 20]) != 0xFFFF:
                return "ip checksum"
            if n + size > len(p):
                return "an ip of %d bytes in %d" % (size, len(p) - n)
            if struct.unpack(">H", p[n + 6:n + 8])[0] & 0x3FFF:
                return None
            pseudo = p[n + 12:n + 20]
            n, end = n + 20, n + size
        elif typ == b"\x86\xdd":
            size, proto = struct.unpack(">H", p[n + 4:n + 6])[0], p[n + 6]
            pseudo, end = p[n + 8:n + 40], n + 40 + size
            n += 40
            if end > len(p):
                return "an ipv6 of %d bytes in %d" % (size, len(p) - n)
            if proto == 43:
                proto, n = p[n], n + 8 * (p[n + 1] + 1)
        else:
            return None
        if proto == 4:
            typ = b"\x08\0"
            continue
        if proto == 41:
            typ = b"\x86\xdd"
            continue
        if proto == 47:
            typ, n = p[n + 2:n + 4], n + 4 + 4 * bin(p[n] & 0xB0).count("1")
            if typ == b"\x65\x58":
                typ, n = p[n + 12:n + 14], n + 14
            continue
        if proto not in (6, 17):
            return None
        whole = fold(p[n:end], fold(pseudo) + proto + end - n) == 0xFFFF
        if proto == 17:
            port = struct.unpack(">H", p[n + 2:n + 4])[0]
            if p[n + 6:n + 8] != b"\0\0" and not whole:
                return "udp checksum to port %d" % port
            if port not in (4789, 6081):
                return None
            n += 16 + (4 * (p[n + 8] & 63) if port == 6081 else 0)
            typ, n = p[n + 12:n + 14], n + 14
            continue
        if not whole:
            return "tcp checksum"
        head = 4 * (p[n + 12] >> 4)
        sport, dport, seq = struct.unpack(">HHI", p[n:n + 8])
        if 5000 in (sport, dport):
            ours[frame] += 1
        if sport == 5000 and end > n + head:
            seen[seq] = end - n - head
        return None


def exchange(what, far):
    """B gives SIZE bytes to A by far, sniffed on both"""
    caps = [Sniff(n, 0, "") for n in (A, B)]
    for s in caps:
        s.keep = 2000
        s.start()
    before = port_frames()
    giver = subprocess.Popen(CLOONIX + ["cli", NET, "ssh", B, GIVE],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    time.sleep(1)
    got = ssh(A, TAKE % far, check=False).strip()
    giver.wait(30)
    moved = port_frames() - before
    for s in caps:
        s.stop()
    if got != str(SIZE):
        raise Fail("%s: %s of %d bytes went from %s to %s"
                   % (what, got, SIZE, B, A))
    faults, sides = collections.Counter(), []
    for name, s in zip((A, B), caps):
        seen, ours = {}, collections.Counter()
        for p in s.packets:
            why = look(p, seen, ours)
            if why:
                faults["%s: %s" % (name, why)] += 1
            if len(p) > 1522:
                faults["%s: a frame of %d bytes" % (name, len(p))] += 1
        total = sum(seen.values())
        if total != SIZE:
            faults["%s shows %d of the %d bytes" % (name, total, SIZE)] += 1
        sides.append(ours)
    if sides[0] != sides[1]:
        faults["%d frames of %s not in %s" % (
            sum((sides[0] - sides[1]).values()), A, B)] += 1
        faults["%d frames of %s not in %s" % (
            sum((sides[1] - sides[0]).values()), B, A)] += 1
    if faults:
        raise Fail("%s: %s" % (what, "; ".join("%d x %s" % (n, w) for w, n in
                                               faults.most_common(6))))
    nb = sum(sides[1].values())
    if what == BARE and moved >= nb:
        raise Fail("%d frames counted by the port, %d captured: no large "
                   "segment to cut" % (moved, nb))
    print("      %-20s %d frames on each side, the same, every checksum "
          "right, %d on the port" % (what, nb, moved))


def port_frames():
    """what the port of B sent and received so far, large segments whole"""
    m = re.search(r"(?m)^  %s eth0 .* sent (\d+) received (\d+)" % B,
                  must(cli("dump", "lans", L, quiet=True), "dump lans"))
    return int(m.group(1)) + int(m.group(2))


def bare():
    exchange(BARE, "10.7.9.2")


def tunnel(k, what, make, dev):
    for n, node in ((1, A), (2, B)):
        at = {"me": "10.7.9.%d" % n, "far": "10.7.9.%d" % (3 - n), "k": k,
              "n": n, "dev": dev}
        out = ssh(node, "(" + make % at + V4 % at + ") 2>&1; ip link show "
                  "%s > /dev/null 2>&1 && echo MADE; true" % dev, check=False)
        if "MADE" not in out:
            raise Skip("no %s here: %s" % (what, out.strip()[:80]))
    exchange(what, "10.9.%d.2" % k)


def sub_snf_cut():
    clean(A, B)
    try:
        for n, node in ((1, A), (2, B)):
            add_cnt(node, "s")
        for n, node in ((1, A), (2, B)):
            wait_answer(node)
            must(cli("plug", node, "eth0", L), "plug")
            address(node, 0, "10.7.9.%d/24" % n)
            need_in(node, "perl")
        ping(A, "10.7.9.2", 2)
        steps(("bare", bare), *[
            (what, lambda k=k, w=what, m=make, d=dev: tunnel(k, w, m, d))
            for k, (what, make, dev) in enumerate(TUNNELS, 1)])
        for n in (A, B):
            delete(n)
    finally:
        clean(A, B)


if __name__ == "__main__":
    run("a capture cuts the large segments", sub_snf_cut)
