#!/usr/bin/env python3
"""sub_snf_corner - the sniffer corners testitall does not touch: a filter
that matches keeps the traffic and a filter that matches nothing stays near
zero (so the BPF really selects), two sniffers on the two ends of one wire
both see the same ping at once (so a second reader does not shut the first
out), and 32 lans deleted at once, when the kernel holds its lock of the links
for half a second: the snf goes on taking its frames, its thread alone waits.
Counts are conservative and env-tunable:

    SNF_PING       pings driven under each capture   (default 5)
    SNF_NOISE_MAX  most packets a no-match filter may catch (default 3)
"""
from sublib import *

A, B, L = "tisubNa", "tisubNb", "tisubNl"


PING = env_i("SNF_PING", 5)
NOISE_MAX = env_i("SNF_NOISE_MAX", 3)
W = ["tisubNw%d" % i for i in range(4)]


def held():
    """(the longest wait for the counters of the port, the longest time the
    loop of the snf of B was held and by what), in ms"""
    wait, loop = 0, (0, "nothing")
    with open("%s/snf/%s_0.points" % (lib_cloonix(NET), B)) as f:
        for w in map(str.split, f):
            if w[0] == "wait:stats":
                wait = int(w[-1]) / 1000
            elif w[0].split(":")[0] in ("timer", "read", "write"):
                loop = max(loop, (int(w[-1]) / 1000, w[0]))
    return wait, loop


def t_lans_deleted():
    for w in W:
        add_cnt(w, "v" * 8)
    for w in W:
        for i in range(8):
            must(cli("plug", w, "eth%d" % i, "%s_%d" % (w, i), quiet=True),
                 "plug %s eth%d" % (w, i))
    s = Sniff(B, 0, "icmp").start()
    flood = threading.Thread(target=ssh, args=(
        A, "ping -q -i 0.01 -w 15 10.61.0.2 > /dev/null; true"),
        kwargs={"timeout": 60})
    flood.start()
    time.sleep(1)
    dels = [threading.Thread(target=cli, args=("del", w)) for w in W]
    for d in dels:
        d.start()
    for d in dels:
        d.join()
    # the points are written each second
    time.sleep(2.5)
    wait, loop = held()
    flood.join()
    s.stop()
    print("      32 lans deleted: the kernel held %.0f ms, the loop %.0f ms in "
          "%s" % (wait, *loop))
    if not wait:
        raise Fail("no wait:stats in the points of the snf")
    if wait > 100 and loop[0] > wait / 2:
        raise Fail("the snf was held with the kernel: %.0f ms in %s"
                   % loop)


def sub_snf_corner():
    clean(A, B, *W)
    try:
        add_cnt(A, "s")
        add_cnt(B, "s")
        must(cli("plug", A, "eth0", L), "plug a")
        must(cli("plug", B, "eth0", L), "plug b")
        wait_answer(A)
        wait_answer(B)
        address(A, 0, "10.61.0.1/24")
        address(B, 0, "10.61.0.2/24")
        ping(A, "10.61.0.2")            # warm the arp before the captures

        s = Sniff(A, 0, "icmp").start()
        ping(A, "10.61.0.2", PING)
        n = expect_count(s, PING, what="icmp seen while pinging")
        print("      icmp filter caught %d packets over %d pings" % (n, PING))

        s = Sniff(A, 0, "udp port 65001").start()
        ping(A, "10.61.0.2", PING)
        n = expect_count(s, 0, NOISE_MAX, what="a filter matching nothing")
        print("      unmatched filter caught %d packets (<= %d)"
              % (n, NOISE_MAX))

        sa = Sniff(A, 0, "icmp").start()
        sb = Sniff(B, 0, "icmp").start()
        ping(A, "10.61.0.2", PING)
        na = expect_count(sa, PING, what="end A of a shared ping")
        nb = expect_count(sb, PING, what="end B of a shared ping")
        print("      two sniffers at once: end A %d, end B %d" % (na, nb))

        t_lans_deleted()
        delete(A)
        delete(B)
    finally:
        clean(A, B, *W)


if __name__ == "__main__":
    run("snf corner cases", sub_snf_corner)
