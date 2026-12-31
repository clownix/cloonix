#!/usr/bin/env python3
"""sub_lans_at_once - the lans whose delete comes in one turn of cloonix-lan
go as one group of bridges. A del all of 40 containers on a single lan, then
of 40 each alone on its lan: both times told, and none of the lans is left,
the next 40 are made on the same names. Then a lan deleted and wanted again at
once is there, its two ends ping, twenty times.
"""
from sublib import *

NB = 40
NAMES = ["tisubLa%d" % i for i in range(NB)]


def del_all(lan_of):
    for i, name in enumerate(NAMES):
        must(cli("add", "cnt", name, "eth=1", CNT_ROOTFS, quiet=True),
             "add cnt")
        must(cli("plug", name, "eth0", lan_of(i), quiet=True), "plug")
    t0 = time.time()
    must(cli("del", "all"), "del all")
    return time.time() - t0


def sub_lans_at_once():
    clean(*NAMES)
    try:
        one = del_all(lambda i: "tisubLl")
        many = del_all(lambda i: "tisubLl%d" % i)
        print("      del all of %d containers: %.1f s on one lan, %.1f s on "
              "as many" % (NB, one, many))
        del_all(lambda i: "tisubLl%d" % i)
        a, b = NAMES[:2]
        for name, ip in ((a, "10.5.8.1/24"), (b, "10.5.8.2/24")):
            must(cli("add", "cnt", name, "eth=1", CNT_ROOTFS), "add cnt")
            wait_answer(name)
            address(name, 0, ip)
            must(cli("plug", name, "eth0", "tisubLb"), "plug")
        for _ in range(20):
            for name in (a, b):
                must(cli("unplug", name, "eth0", quiet=True), "unplug")
            for name in (a, b):
                must(cli("plug", name, "eth0", "tisubLb", quiet=True), "plug")
            if not ping(a, "10.5.8.2", 1, check=False):
                raise Fail("a lan deleted then wanted again: no ping on it")
        print("      a lan deleted and made again 20 times, its ends ping")
    finally:
        clean(*NAMES)


if __name__ == "__main__":
    run("lans_at_once", sub_lans_at_once)
