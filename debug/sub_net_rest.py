#!/usr/bin/env python3
"""sub_net_rest - what a net costs when nothing happens in it: an item of each
kind and a container, on no lan, left alone REST_WAIT seconds (default 4),
then the wakeups and the cpu of every program of the net over REST_SECS
(default 10), a REST line each, for the study of the runs. A program of the
net sleeps until its next survey or timer: over RADIO wakeups a second for
the clocks of the sat, the lte and the nr, over OTHER for the rest, fails.
"""
import os
import re
import time
from sublib import *

WAIT = float(os.environ.get("REST_WAIT", "4"))
SECS = float(os.environ.get("REST_SECS", "10"))
RADIO, OTHER = 200, 100
KINDS = ("cnt", "tap", "nat", "a2b", "sat", "lte", "nr", "bt")
NAMES = ["tisubR%s" % k for k in KINDS]


def look():
    """{pid: (its program, its wakeups, its ns of cpu)} of the net."""
    got = {}
    for pid in filter(str.isdigit, os.listdir("/proc")):
        base = "/proc/%s/" % pid
        try:
            with open(base + "cmdline") as f:
                line = f.read().replace("\0", " ")
            m = re.match(r"(?:\S*/)?cloonix-(\S+)( nr)? .*", line)
            if (not m) or (m.group(1) == "kvm") or \
               (not re.search(r"\b%s\b" % NET, line)):
                continue
            wakes = ns = 0
            for tid in os.listdir(base + "task"):
                with open(base + "task/%s/status" % tid) as f:
                    wakes += int(re.search(r"^voluntary_ctxt_switches:\s+(\d+)",
                                           f.read(), re.M).group(1))
                with open(base + "task/%s/schedstat" % tid) as f:
                    ns += int(f.read().split()[0])
            got[pid] = (m.group(1) + (m.group(2) or ""), wakes, ns)
        except (OSError, AttributeError, ValueError):
            continue
    return got


def t_rest():
    time.sleep(WAIT)
    a, t = look(), time.time()
    if not a:
        raise Skip("no program of %s is seen in /proc" % NET)
    time.sleep(SECS)
    b, secs = look(), time.time() - t
    busy, total, cpu = [], 0, 0
    for pid in sorted(set(a) & set(b), key=lambda p: a[p][0]):
        what = a[pid][0]
        rate = (b[pid][1] - a[pid][1]) / secs
        pct = (b[pid][2] - a[pid][2]) / secs / 1e7
        total += rate
        cpu += pct
        print("      REST %-24s %5.0f wakeups/s %6.2f%% of a cpu"
              % (what, rate, pct))
        if rate > (RADIO if what.split()[0] in ("sat", "lte") else OTHER):
            busy.append("%s %.0f wakeups/s" % (what, rate))
    print("      REST %-24s %5.0f wakeups/s %6.2f%% of a cpu"
          % ("the net", total, cpu))
    if busy:
        raise Fail("with nothing to do: " + ", ".join(busy))


def sub_net_rest():
    clean(*NAMES)
    try:
        for kind, name in zip(KINDS, NAMES):
            if kind == "cnt":
                add_cnt(name, "s")
                wait_answer(name)
            else:
                must(cli("add", kind, name, quiet=True), "add " + kind)
        steps(t_rest)
        for name in NAMES:
            delete(name)
    finally:
        clean(*NAMES)


if __name__ == "__main__":
    run("a net at rest", sub_net_rest)
