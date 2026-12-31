#!/usr/bin/env python3
"""sub_jumbo - jumbo frames: the mtu of a machine is set inside it, as on a
real one, and its cable, its lan and the items on the way carry its frames.

    A, K -- L1 -- a2b -- L2 -- C        A -- L1 -- c2c -- LP -- P (the peer)

At 1500, the mtu of a birth, a ping of 8972 bytes that may not be cut is
refused by the machine itself. With 9000 set in each, cnt and kvm, it
crosses the lan, the a2b with nothing set then with a delay and a rate, and
the c2c, and a sniff shows it whole, 9014 bytes. What a cnt receives has its
checksum finished, that the one who sends left to the offload. A machine left at 1500
beside them still talks to all. Back at 1500, the frames of 1500 cross. The
port of a container takes the mtu of its eth at each change (mtu_follow.c),
in the time of a message of the kernel.
"""
from sublib import *

A, K, C, P = "tisubJa", "tisubJk", "tisubJc", "tisubJp"
T, L1, L2, LP = "tisubJt", "tisubJl1", "tisubJl2", "tisubJlp"
C2C = "%s2%s" % (NET, PEER)
IP = {A: "10.7.7.1", K: "10.7.7.2", C: "10.7.7.3", P: "10.7.7.4"}


def net_of(node):
    return PEER if node == P else None


def mtu(value, *nodes):
    for node in nodes:
        ssh(node, "ip link set dev eth0 mtu %d" % value, net=net_of(node))


def crosses(src, dst, size, secs=5):
    """A ping of size bytes that no one may cut, size with its headers."""
    end = time.time() + secs
    while time.time() < end:
        out = ssh(src, "ping -c 3 -i 0.2 -W 1 -M do -s %d %s 2>&1; true"
                  % (size - 28, IP[dst]), net=net_of(src), check=False)
        if " 0% packet loss" in out:
            return True
        time.sleep(0.2)
    return False


def all_cross(size, *pairs):
    for src, dst in pairs:
        for a, b in ((src, dst), (dst, src)):
            if not crosses(a, b, size):
                raise Fail("a frame of %d bytes does not go from %s to %s"
                           % (size, a, b))
    print("      frames of %d bytes: %s" % (size, ", ".join(
        "%s and %s" % (a, b) for a, b in pairs)))


def refused_at_1500():
    all_cross(1500, (A, K), (A, C))
    if crosses(A, K, 9000, secs=1):
        raise Fail("9000 bytes left %s at an mtu of 1500" % A)


def on_the_lan():
    mtu(9000, A, K)
    all_cross(9000, (A, K))
    # C is still at 1500
    all_cross(1500, (A, C), (K, C))


def through_the_a2b():
    mtu(9000, C)
    all_cross(9000, (A, C), (K, C))
    for way in ("A2B", "B2A"):
        must(cli("cnf", T, way, "delay=5"), "cnf delay")
        must(cli("cnf", T, way, "rate=1000"), "cnf rate")
    try:
        all_cross(9000, (A, C))
    finally:
        for way in ("A2B", "B2A"):
            cli("cnf", T, way, "delay=0")
            cli("cnf", T, way, "rate=0")


def through_the_c2c():
    ti.add_c2c(C2C, L1, LP)
    if not crosses(A, P, 1500, secs=30):
        raise Fail("nothing crosses the c2c\n" + ti.c2c_evidence(C2C))
    mtu(9000, P)
    all_cross(9000, (A, P), (K, P))


def sniffed():
    s = Sniff(A, 0, "icmp").start()
    try:
        all_cross(9000, (A, K))
    finally:
        s.stop()
    longest = max([len(p) for p in s.packets] or [0])
    if longest != 9014:
        raise Fail("the sniff of %s shows %d bytes at most of frames of 9014"
                   % (A, longest))
    print("      sniffed whole, 9014 bytes")


def finished():
    ssh(C, "nohup timeout 15 tcpdump -n -vv -c 5 -Q in -i eth0 udp port 5555 "
           "> /tmp/tisubrx 2>/dev/null </dev/null &")
    time.sleep(2)
    ssh(A, "for i in 1 2 3 4 5; do echo frame > /dev/udp/%s/5555; sleep 0.2; "
           "done" % IP[C], check=False)
    time.sleep(1)
    out = ssh(C, "cat /tmp/tisubrx", check=False)
    if out.count("udp sum ok") != 5:
        raise Fail("5 datagrams from %s to %s, %d with a finished checksum:"
                   "\n%s" % (A, C, out.count("udp sum ok"), out))
    print("      5 datagrams received, their checksum finished")


def back_at_1500():
    mtu(1500, A, K, C, P)
    all_cross(1500, (A, K), (A, C), (A, P))


def sub_jumbo():
    clean(T, C2C, A, K, C)
    if in_topo(P, PEER):
        cli("del", P, net=PEER, quiet=True)
        wait_topo(P, False, net=PEER)
    try:
        add_cnt(A, "s")
        add_cnt(C, "s")
        add_cnt(P, "s", net=PEER)
        kvm_or_cnt(K, eth="s")
        must(cli("add", "a2b", T), "add a2b")
        wait_topo(T, True)
        for item in ((A, "eth0", L1), (K, "eth0", L1), (T, "A", L1),
                     (T, "B", L2), (C, "eth0", L2)):
            must(cli("plug", *item), "plug %s" % " ".join(item))
        must(cli("plug", P, "eth0", LP, net=PEER), "plug peer")
        for node in (A, C, K):
            wait_answer(node)
        wait_answer(P, PEER)
        for node in (A, K, C, P):
            address(node, 0, IP[node] + "/24", net=net_of(node))
        steps(("at 1500", refused_at_1500),
              ("the lan", on_the_lan),
              ("the a2b", through_the_a2b),
              ("the c2c", through_the_c2c),
              ("sniffed", sniffed),
              ("finished", finished),
              ("back at 1500", back_at_1500))
    finally:
        clean(T, C2C, A, K, C)
        if in_topo(P, PEER):
            cli("del", P, net=PEER, quiet=True)
            wait_topo(P, False, net=PEER)


if __name__ == "__main__":
    run("jumbo frames, lan, a2b, c2c, sniff", sub_jumbo)
