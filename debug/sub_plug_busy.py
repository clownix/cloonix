#!/usr/bin/env python3
"""sub_plug_busy - the plugs of every side of an a2b and of an lte thrown at
once, then their unplugs at once: a request coming while another is in
flight on the item waits its turn. Every one is answered ok, dump commands
replays the plugs then none, and no KERR of a refusal names the items.
PLUG_BUSY_TRIES rounds (default 3).
"""
import os
import subprocess
from sublib import *

A, E = "tisubBy", "tisubBe"
SIDES = [(A, "A", "tisubBl0"), (A, "B", "tisubBl1"),
         (E, "pdn1", "tisubBl2"), (E, "ue1", "tisubBl3"),
         (E, "ue2", "tisubBl4")]
TRIES = int(os.environ.get("PLUG_BUSY_TRIES", "3"))


def at_once(verb):
    procs = []
    for item, side, lan in SIDES:
        show("cloonix cli %s %s %s %s %s &" % (NET, verb, item, side, lan))
        procs.append(("%s %s %s %s" % (verb, item, side, lan),
                      subprocess.Popen(CLOONIX + ["cli", NET, verb, item,
                                                  side, lan],
                                       stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, text=True,
                                       stdin=subprocess.DEVNULL)))
    for what, p in procs:
        try:
            out, err = p.communicate(timeout=60)
        except subprocess.TimeoutExpired:
            p.kill()
            raise Fail("%s, thrown with the others, never came back" % what)
        if p.returncode:
            raise Fail("%s, thrown with the others: %s"
                       % (what, (err + out).strip() or "no output"))


def replayed(present):
    body = dump_list()
    for item, side, lan in SIDES:
        line = "plug %s %s %s" % (item, side, lan)
        if (line in body) != present:
            raise Fail("dump commands %s %s:\n%s"
                       % ("does not replay" if present else "still has",
                          line, body))


def sub_plug_busy():
    clean(A, E)
    mark = ti.syslog_mark()
    try:
        must(cli("add", "a2b", A), "add a2b")
        must(cli("add", "lte", E, "enbs=1", "pdns=1", "ues=2"), "add lte")
        for i in range(TRIES):
            print("      round %d of %d" % (i + 1, TRIES))
            at_once("plug")
            replayed(True)
            at_once("unplug")
            replayed(False)
        bad = [l.decode(errors="replace")
               for l in ti.syslog_after(mark).splitlines()
               if ("KERR: %s " % NET).encode() in l
               and any(n.encode() in l for n in (A, E))
               and b"refused" in l]
        if bad:
            raise Fail("%d KERR of a refusal, none wanted:\n  %s"
                       % (len(bad), "\n  ".join(bad[:10])))
        delete(A)
        delete(E)
    finally:
        clean(A, E)


if __name__ == "__main__":
    run("plugs at once on an a2b and an lte", sub_plug_busy)
