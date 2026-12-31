#!/usr/bin/env python3
"""sub_topo_large - a topology longer than one doorways frame of 50000 bytes,
many containers with a long vmount= in it: dump json, topo and drawing give
all of it, dump commands every vmount= whole, and a browser gets it whole.
Then what an a2b takes of the memory of the kernel, and taps up to the most
items a net holds: one more is refused and the net lives.
"""
import json
import threading
import time
import many_clients
from sublib import *

NB = 26
NAMES = ["tisubTl%d" % i for i in range(NB)]
ITEMS = 998
MOUNTS = ",".join("/tmp:/mnt/%d%s" % (i, "d" * 230) for i in range(9))


def named(text):
    """How many of the containers the text names."""
    return sum('"%s"' % n in text for n in NAMES)


def t_client():
    text = json.dumps(ftopo(), separators=(",", ":"))
    if len(text) < 50000:
        raise Fail("the topology has %d bytes, one frame holds it" % len(text))
    print("      a topology of %d bytes" % len(text))
    if named(text) != NB:
        raise Fail("dump json names %d containers of %d" % (named(text), NB))
    for what in ("topo", "drawing"):
        must(cli("dump", what, quiet=True), "dump %s" % what)


def t_commands():
    lines = dump_list().splitlines()
    for n in NAMES:
        if not any(" add cnt %s " % n in l and "vmount=%s" % MOUNTS in l
                   for l in lines):
            raise Fail("dump commands has not the whole vmount= of %s" % n)


def t_browser():
    end = time.time() + 5
    while True:
        frame = Web().websocket("/topo")
        nb = named(frame) if '"type":"topo"' in frame else 0
        if nb == NB:
            return
        if time.time() > end:
            raise Fail("a browser is given %d containers of %d" % (nb, NB))
        time.sleep(0.5)


def kernel_mb():
    with open("/proc/meminfo") as f:
        return [int(l.split()[1]) / 1024 for l in f
                if l.startswith("SUnreclaim")][0]


def t_a2b_memory():
    names = ["tisubTa%d" % i for i in range(6)]
    was = kernel_mb()
    try:
        for n in names:
            must(cli("add", "a2b", n, quiet=True), "add a2b")
        got = (kernel_mb() - was) / len(names)
    finally:
        clean(*names)
    print("      %.1f MB of the kernel an a2b" % got)
    if got > 15:
        raise Fail("an a2b takes %.0f MB of the kernel, 1 wanted" % got)


def t_most_items():
    many, refused = many_clients.Clients(CLOONIX), []

    def each_of(names, *verb):
        def worker():
            while names and not (refused and verb[0] == "add"):
                r = many.run("cli", NET, *verb, names.pop())
                if r.returncode and verb[0] == "add":
                    refused.append(r.stderr + r.stdout)
        ts = [threading.Thread(target=worker) for _ in range(4)]
        for t in ts:
            t.start()
        for t in ts:
            t.join()

    try:
        each_of(["tisubT%d" % i for i in range(ITEMS + 9)], "add", "tap")
        nb = len(ti.topo_names())
        if nb != ITEMS or "the most items" not in refused[0]:
            raise Fail("%d items, %d wanted, then %s" % (nb, ITEMS,
                                                         refused[:1]))
        print("      %d items, one more refused" % nb)
    finally:
        each_of([n for n in ti.topo_names() if n.startswith("tisubT")],
                "del")
        many.close()


def sub_topo_large():
    clean(*NAMES)
    try:
        for n in NAMES:
            add_cnt(n, "v", ["vmount=%s" % MOUNTS])
        steps(t_client, t_commands, t_browser)
    finally:
        clean(*NAMES)
    steps(t_a2b_memory, t_most_items)


if __name__ == "__main__":
    run("large topology", sub_topo_large)
