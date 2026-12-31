#!/usr/bin/env python3
"""sub_teardown_order - nothing goes from under a lan at a teardown. A cnt and
a kvm with a sniffed eth, an a2b with both sides sniffed, a sniffed nat and
a sniffed tap, each the last cable of lans of its own, are deleted; a cnt,
the last cable of its lan, is unplugged and its lan is gone with the answer.
Then a sniffed eth is unplugged or its cnt deleted right behind the ok of its
plug, its capture maybe still starting, on a lan another cnt keeps: neither
its port nor its capture stays. The same items
deleted while a cnt keeps their lan are sub_snf_items. In a toy run, which
makes no kvm, a cnt stands for the kvm.

    TEARDOWN_RACES   plugs raced by an unplug or a delete   (default 6)
"""
import os
import re
import time
from sublib import *

C, U, K, A, N, T = ("tisubOc", "tisubOu", "tisubOk", "tisubOa", "tisubOn",
                    "tisubOt")
S, P, LR = "tisubOs", "tisubOp", "tisubOl8"
NAMES = (C, U, K, A, N, T, S, P)
RACES = int(os.environ.get("TEARDOWN_RACES", "6"))
# the item, what plug names after it, its lan
CABLES = ((C, ["eth0"], "tisubOl1"), (U, ["eth0"], "tisubOl2"),
          (K, ["eth0"], "tisubOl3"), (N, [], "tisubOl4"), (T, [], "tisubOl5"),
          (A, ["A"], "tisubOl6"), (A, ["B"], "tisubOl7"))
# the captures of the items that are not machines, on before the plug
SNIFFED = ((A, ["A"]), (A, ["B"]), (N, []), (T, []))


def lan_there(lan):
    return re.search(r"(?<![A-Za-z0-9_])%s(?![A-Za-z0-9_])" % lan,
                     dump_list())


def stays(unplugged):
    """what is left of S on its lan, "" for nothing"""
    left = [] if unplugged else ["capture %s" % c for c in captures_of(S)]
    ports = ti.lan_ports(LR) or []
    return ", ".join(left + (["ports %s" % ports] if len(ports) != 1 else []))


def snf_race():
    add_cnt(P, "v")
    must(cli("plug", P, "eth0", LR), "plug %s eth0 %s" % (P, LR))
    for i in range(RACES):
        add_cnt(S, "s")
        must(cli("plug", S, "eth0", LR), "plug %s eth0 %s" % (S, LR))
        if i % 2:
            must(cli("unplug", S, "eth0", LR), "unplug %s eth0 right behind "
                 "its plug" % S)
        else:
            delete(S)
        end = time.time() + 10
        while stays(i % 2):
            if time.time() > end:
                raise Fail("on %s after the %s of %s right behind its plug: %s"
                           % (LR, "unplug" if i % 2 else "delete", S,
                              stays(i % 2)))
            time.sleep(0.2)
        if i % 2:
            delete(S)
    delete(P)
    print("      %d plugs of a sniffed eth raced by an unplug or a delete: "
          "nothing stayed" % RACES)


def sub_teardown_order():
    clean(*NAMES)
    try:
        add_cnt(C, "s")
        add_cnt(U, "v")
        kvm_or_cnt(K, eth="s")
        for kind, name in (("a2b", A), ("nat", N), ("tap", T)):
            must(cli("add", kind, name), "add %s %s" % (kind, name))
            wait_topo(name, True)
        for name, itf in SNIFFED:
            must(cli("cnf", name, *itf, "sniff=on", ack=60),
                 "cnf %s sniff=on" % " ".join([name] + itf))
        for name, itf, lan in CABLES:
            must(cli("plug", name, *itf, lan),
                 "plug %s %s" % (" ".join([name] + itf), lan))
        wait_answer(C)
        wait_answer(U)
        must(cli("unplug", U, "eth0", "tisubOl2"),
             "unplug %s eth0, the last cable of its lan" % U)
        if lan_there("tisubOl2"):
            raise Fail("the unplug of the last cable was answered with its "
                       "lan still there")
        for name in (C, K, A, N, T):
            delete(name)
        for name, itf, lan in CABLES:
            if lan_there(lan):
                raise Fail("lan %s stayed after %s was deleted" % (lan, name))
        snf_race()
        time.sleep(3)
        print("      7 cables, 6 lans: nothing left of them")
    finally:
        clean(*NAMES)


if __name__ == "__main__":
    run("teardown order", sub_teardown_order)
