#!/usr/bin/env python3
"""sub_wear - the wear of a long run: the same round played some 16 times on two
nets that live on, and what each daemon keeps of it.

  round      a container of two eths, an a2b, a nat, a c2c to the peer, their
             cables, a sniff put on then off, an ssh, a page of the web and its
             websocket, a console of the web, then del all
  kept       after each round, the nets empty: the descriptors by kind, the
             threads, the children and the memory of each daemon of the two
             nets, the interfaces, namespaces, mounts, cgroups, files and unix
             sockets of the nets
  judged     the last three readings against the first three after the warm-up:
             a count up by more than one round in two is a leak, its memory by
             more than DATA_KB a round. One that goes up once, or up and down,
             is none. Not a measure of time: a machine too slow for enough
             rounds in LIMIT seconds judges nothing and says it

The descriptors of the daemons of root are read by sudo -n; without it, those
of the user alone.
"""
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import leftovers


def reading(nets):
    """what is kept, {what: how many}, and what an empty net can not have"""
    r = leftovers.reading(nets)
    kept = {"namespaces of the host": len(r["netns"]),
            "interfaces of the host": len(r["links"])}
    unix = leftovers.text("/proc/net/unix").splitlines()
    parents = {}
    for pid in filter(str.isdigit, leftovers.names("/proc")):
        stat = leftovers.text("/proc/%s/stat" % pid)
        if ") " in stat:
            up = stat[stat.rindex(")") + 2:].split()[1]
            parents[up] = parents.get(up, 0) + 1
    for net in nets:
        for kind, those in r["nets"][net].items():
            kept["%s of %s" % (kind, net)] = len(those)
        kept["unix sockets of %s" % net] = sum(
            1 for l in unix if l.endswith(net) or "%s/" % net in l)
    for key, p in r["progs"].items():
        if p["net"] not in nets or p["what"] not in leftovers.OF_NET:
            continue
        pid = key.split(".")[0]
        who = "%s of %s, pid %s: " % (p["what"], p["net"], pid)
        kept[who + "threads"] = p["threads"]
        kept[who + "children"] = parents.get(pid, 0)
        for kind, nb in p["fds"].items():
            kept[who + "fds, " + kind.strip("/")] = nb
        for line in leftovers.text("/proc/%s/status" % pid).splitlines():
            # what it asked for: the kernel may give it 2 MB for one page
            if line.startswith("VmData:"):
                kept[who + "kB of memory"] = int(line.split()[1])
    return {"kept": kept, "bad": leftovers.certain(r, nets)}


if sys.argv[1:2] == ["--read"]:
    print(json.dumps(reading(sys.argv[2:])))
    sys.exit(0)

import time
from sublib import *

WARM, ROUNDS, LIMIT, ENDS, DATA_KB = 4, 16, 80, 3, 150
A, P, X, N = "tisubWRa", "tisubWRp", "tisubWRx", "tisubWRn"
L, L2, LP = "tisubWRl", "tisubWRm", "tisubWRq"
C2C = "%s2%s" % (NET, PEER)


def read_it():
    me = [sys.executable, "-I", os.path.abspath(__file__), "--read", NET, PEER]
    for cmd in (["sudo", "-n"] + me, me):
        try:
            p = subprocess.run(cmd, capture_output=True, text=True)
        except OSError:
            continue
        if p.returncode == 0:
            return json.loads(p.stdout)
    raise Fail("the reading failed: %s" % p.stderr.strip()[-300:])


def settled(before=()):
    """the reading of two empty nets, the last programs of the items gone;
    what was left before the first round is that of another test"""
    end = time.time() + 10
    while True:
        r = read_it()
        r["bad"] = [x for x in r["bad"] if x not in before]
        if not r["bad"] or time.time() > end:
            return r
        time.sleep(0.2)


def one_round(w):
    add_cnt(A, "sv")
    must(cli("add", "a2b", X, quiet=True), "add a2b")
    must(cli("add", "nat", N, quiet=True), "add nat")
    add_cnt(P, "s", net=PEER)
    must(cli("add", "c2c", C2C, PEER, quiet=True), "add c2c")
    wait_topo(C2C, True, net=PEER)
    for args in ((A, "eth0", L), (X, "0", L), (X, "1", L2), (N, L2),
                 (A, "eth1", L2), (C2C, L)):
        must(cli("plug", *args, quiet=True), "plug " + " ".join(args))
    for args in ((P, "eth0", LP), (C2C, LP)):
        must(cli("plug", *args, net=PEER, quiet=True), "plug peer")
    for on in ("off", "on"):
        must(cli("cnf", A, "eth0", "sniff=" + on, quiet=True), "sniff=" + on)
    wait_answer(A)
    ssh(A, "true", quiet=True)
    if w:
        status, _ = w.request("GET", "/", quiet=True)
        if status != 200:
            raise Fail("the page of the web: status %d" % status)
        w.ws("/topo", quiet=True).close()
        ws = w.ws("/sh-%s/ssh/%s/ws" % (NET, A), quiet=True)
        ws.send(b"echo TI$((6*7))X\r", op=2)
        got, end = b"", time.time() + 30
        while b"TI42X" not in got and time.time() < end and not ws.closed:
            got += b"".join(p for op, p in ws.frames(0.2) if op in (1, 2))
        ws.close()
        if b"TI42X" not in got:
            raise Fail("the console of the web: %r" % got[-200:])
    erase(NET)
    erase(PEER)


def grown(reads, key):
    """by how much a round a count went up, None when it did not"""
    vals = [r["kept"].get(key, 0) for r in reads]
    first, last = vals[:ENDS], vals[-ENDS:]
    apart = len(vals) - 2 * ENDS + 1
    up = (min(last) - max(first)) / apart
    return up if up > (DATA_KB if key.endswith("memory") else 0.5) else None


def sub_wear():
    erase(NET)
    erase(PEER)
    w = Web() if cfg_value(NET, "cloonix_web") else None
    before = settled()["bad"]
    reads, start = [], time.time()
    for i in range(ROUNDS):
        one_round(w)
        reads.append(settled(before))
        if time.time() - start > LIMIT:
            break
    print("      %d rounds in %d s, the nets empty after each"
          % (len(reads), time.time() - start))
    if reads[-1]["bad"]:
        raise Fail("left 10 s after the last del all:\n" +
                   "\n".join(reads[-1]["bad"]))
    judged = reads[WARM:]
    if len(judged) < 2 * ENDS + 3:
        print("      too few rounds for a verdict on this machine")
        return
    # a daemon that did not live through all the rounds is not of this test
    keys = [k for k in judged[-1]["kept"]
            if "pid" not in k or k.split(":")[0] in
            {x.split(":")[0] for x in judged[0]["kept"]}]
    if [k for k in keys if grown(judged, k)]:
        time.sleep(5)
        judged[-1] = settled(before)
    up = ["%s: %s, %+.1f a round" % (k, " ".join(
          str(r["kept"].get(k, 0)) for r in reads), grown(judged, k))
          for k in keys if grown(judged, k)]
    for k in sorted(keys):
        if os.environ.get("WEAR_ALL"):
            print("      %s: %s" % (k, " ".join(str(r["kept"].get(k, 0))
                                               for r in reads)))
    if up:
        raise Fail("%d count(s) that go up at each round:\n%s"
                   % (len(up), "\n".join(up)))
    print("      %d counts, none goes up with the rounds" % len(keys))


if __name__ == "__main__":
    run("wear", sub_wear)
