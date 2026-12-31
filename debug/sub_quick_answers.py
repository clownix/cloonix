#!/usr/bin/env python3
"""sub_quick_answers - how long the server takes to do what is asked: each kind
of item added, plugged, sniffed, unplugged and deleted QUICK_ROUNDS times
(default 5), the first ssh of a new container, a c2c from its add to its first
ping. The time of a command holds the start of its python client,
measured alone first. Each median and each worst is a TIME line, for the study
of the runs; a median over its bound fails, the bounds ten times what a small
machine of two cpus gives, QUICK_SLACK more on a loaded one (default 1).
"""
import os
import statistics
import time
from sublib import *

ROUNDS = int(os.environ.get("QUICK_ROUNDS", "5"))
SLACK = float(os.environ.get("QUICK_SLACK", "1"))
L = "tisubQl"
A, B, P = "tisubQa", "tisubQb", "tisubQp"
C2C = "tisubQx"
KINDS = (("cnt", ["eth=1", CNT_ROOTFS], ["eth0"]), ("tap", [], []),
         ("nat", [], []), ("a2b", [], ["A"]), ("sat", [], ["gw1"]),
         ("lte", [], ["pdn1"]), ("bt", [], None))
NAMES = ["tisubQ%s" % k for k, _, _ in KINDS]
# what is measured: ms
BOUND = {"the client alone": 1500, "add cnt": 3000, "first ssh of a cnt": 3000,
         "del cnt": 3000, "c2c, add to ping": 10000}
g_took = {}


def timed(what, fn):
    t = time.time()
    got = fn()
    g_took.setdefault(what, []).append((time.time() - t) * 1000)
    return got


def asked(what, *args, net=None):
    must(timed(what, lambda: cli(*args, net=net, quiet=True)), what)


def one_round():
    asked("the client alone", "dump", "lans")
    for kind, opts, itf in KINDS:
        name = "tisubQ" + kind
        asked("add " + kind, "add", kind, name, *opts)
        if kind == "cnt":
            timed("first ssh of a cnt", lambda: ssh(name, "true", quiet=True))
        if itf is not None:
            asked("plug " + kind, "plug", name, *itf, L)
            if kind in ("cnt", "nat"):
                eth = itf or ["eth0"]
                asked("sniff=on " + kind, "cnf", name, *eth, "sniff=on")
                asked("sniff=off " + kind, "cnf", name, *eth, "sniff=off")
            asked("unplug " + kind, "unplug", name, *itf, L)
        asked("del " + kind, "del", name)
        if in_topo(name):
            raise Fail("del %s answered ok, it is in the topology" % name)


def t_items():
    print("      %d rounds of %s" % (ROUNDS, ", ".join(NAMES)))
    for _ in range(ROUNDS):
        one_round()


def t_c2c():
    add_cnt(A, "v")
    add_cnt(P, "v", net=PEER)
    must(cli("plug", A, "eth0", L), "plug")
    must(cli("plug", P, "eth0", L, net=PEER), "plug peer")
    wait_answer(A)
    wait_answer(P, PEER)
    address(A, 0, "10.7.6.1/24")
    address(P, 0, "10.7.6.2/24", net=PEER)

    def up():
        end = time.time() + 60
        must(cli("add", "c2c", C2C, PEER), "add c2c")
        must(cli("plug", C2C, L), "plug c2c")
        while not in_topo(C2C, PEER):
            if time.time() > end:
                raise Fail("no c2c on the peer in 60 s")
            time.sleep(0.05)
        must(cli("plug", C2C, L, net=PEER), "plug c2c peer")
        while "1 received" not in ssh(A, "ping -c 1 -W 0.2 10.7.6.2",
                                      check=False, quiet=True):
            if time.time() > end:
                raise Fail("nothing crosses the c2c\n" + ti.c2c_evidence(C2C))
    for _ in range(ROUNDS):
        timed("c2c, add to ping", up)
        delete(C2C)
        wait_topo(C2C, False, net=PEER)


def t_bounds():
    late = []
    for what, ms in g_took.items():
        mid = statistics.median(ms)
        print("      TIME %-20s %6.0f ms, %6.0f the worst of %d"
              % (what, mid, max(ms), len(ms)))
        bound = BOUND.get(what, 2000) * SLACK
        if mid > bound:
            late.append("%s in %.0f ms, %.0f at most" % (what, mid, bound))
    if late:
        raise Fail("slow answers: " + "; ".join(late))


def sub_quick_answers():
    clean(C2C, A, B, *NAMES)
    if in_topo(P, PEER):
        cli("del", P, net=PEER, quiet=True)
        wait_topo(P, False, net=PEER)
    try:
        steps(t_items, t_c2c, t_bounds)
    finally:
        clean(C2C, A, B, *NAMES)
        if in_topo(P, PEER):
            cli("del", P, net=PEER, quiet=True)


if __name__ == "__main__":
    run("the time of each answer", sub_quick_answers)
