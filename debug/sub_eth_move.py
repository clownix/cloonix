#!/usr/bin/env python3
"""sub_eth_move - one interface moved by several clients at once: the plugs
of a container eth0, then of a nat, onto MOVE_CLIENTS lans thrown together
while it is on another. A request coming while another is in flight on the
item waits its turn; a client finding it moved by another moves it again;
so each one is answered ok, it ends on one of the lans, and dump commands
and the topology give that one alone. Then its unplugs thrown together:
each ok, and on no lan after. No KERR naming them but the
warnings of a move met by another. MOVE_TRIES rounds (default 3).
Then a move onto a bad name: refused, back on its lan, its stp= as before.
"""
import os
import subprocess
import time
from sublib import *

C, N = "tisubMvc", "tisubMvn"
CLIENTS = int(os.environ.get("MOVE_CLIENTS", "4"))
TRIES = int(os.environ.get("MOVE_TRIES", "3"))
LANS = ["tisubMv%d" % i for i in range(CLIENTS + 1)]
# what a move met by another may say: it found it cabled, or on another lan
# than the one it read
RACE = (b"is already cabled to lan", b"refused: it is on lan")


def at_once(verb, words, lans):
    procs = []
    for lan in lans:
        argv = [verb] + words + ([lan] if lan else [])
        show("cloonix cli %s %s &" % (NET, " ".join(argv)))
        procs.append((" ".join(argv),
                      subprocess.Popen(CLOONIX + ["cli", NET] + argv,
                                       stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, text=True,
                                       stdin=subprocess.DEVNULL)))
    for what, p in procs:
        try:
            out, err = p.communicate(timeout=90)
        except subprocess.TimeoutExpired:
            p.kill()
            raise Fail("%s, thrown with the others, never came back" % what)
        if p.returncode:
            raise Fail("%s, thrown with the others: %s"
                       % (what, (err + out).strip() or "no output"))


def plugs(name):
    """the lans dump commands replays for name"""
    return [w[-1] for w in (l.split() for l in dump_list().splitlines())
            if len(w) > 4 and w[3] == "plug" and w[4] == name]


def topo_lans(name, want):
    """the lans the topology gives the endpoints of name, once they are want
    or after 15 s"""
    end = time.time() + 15
    while True:
        got = sorted(l for e in ftopo().get("endp", []) or []
                     if e.get("name") == name for l in e.get("lans") or [])
        if got == want or time.time() > end:
            return got
        time.sleep(1)


def moves(name, words):
    must(cli("plug", *(words + [LANS[0]])), "plug %s %s" % (name, LANS[0]))
    at_once("plug", words, LANS[1:])
    on = plugs(name)
    if len(on) != 1 or on[0] not in LANS[1:]:
        raise Fail("after the plugs at once, dump commands replays for %s: "
                   "%s, one of %s wanted" % (name, on, LANS[1:]))
    got = topo_lans(name, on)
    if got != on:
        raise Fail("dump commands replays %s on %s, the topology gives %s"
                   % (name, on[0], got))
    print("      %s ended on %s" % (" ".join(words), on[0]))
    at_once("unplug", words, [""] * CLIENTS)
    left = plugs(name) or topo_lans(name, [])
    if left:
        raise Fail("after the unplugs at once, %s is still on %s"
                   % (name, left))


def sub_eth_move():
    clean(C, N)
    mark = ti.syslog_mark()
    try:
        add_cnt(C, eth="v")
        must(cli("add", "nat", N), "add nat")
        for i in range(TRIES):
            print("      round %d of %d" % (i + 1, TRIES))
            moves(C, [C, "eth0"])
            moves(N, [N])
        bad = not_the_host(l for l in ti.syslog_after(mark).splitlines()
                           if ("KERR: %s " % NET).encode() in l
                           and any(n.encode() in l for n in (C, N))
                           and not any(r in l for r in RACE))
        if bad:
            raise Fail("%d KERR naming them, none wanted:\n  %s"
                       % (len(bad), "\n  ".join(bad[:10])))
        must(cli("plug", C, "eth0", LANS[0]), "plug")
        must(cli("cnf", LANS[0], "stp=on"), "stp=on")
        if cli("plug", C, "eth0", "tisubMv$").returncode == 0:
            raise Fail("a move onto a lan of a bad name accepted")
        for line in ("plug %s eth0 %s" % (C, LANS[0]), "cnf %s stp=on" % LANS[0]):
            if line not in dump_list():
                raise Fail("a move refused: %r is no more in dump commands"
                           % line)
    finally:
        clean(C, N)


if __name__ == "__main__":
    run("one interface moved by several clients at once", sub_eth_move)
