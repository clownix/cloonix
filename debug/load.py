#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""load - a net that takes every cpu of its machine, for the suites that play
beside it on the other nets.

    ./load.py <net>            the load made, it stays: cloonix stop <net>

A pair of containers for two cpus, one floods the other by iperf3 with no end,
through a lan or an a2b, in turn; and one container a cpu that only counts.
top_testitall.sh plays the suites of subs_load beside it: what crosses once in
a thousand times on a machine at rest crosses more often on one that has no
cpu left. Image: flow_trixie of bulk for the pairs, trixie for the others.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import testitall as ti
from testitall import (Fail, cli, must, ssh, add_cnt, address, wait_answer,
                       wait_topo, iperf_server, NET)

CPUS = os.cpu_count() or 2


def for_ever(name, line):
    """that line again and again in the container, nobody waiting for it"""
    ssh(name, "nohup sh -c 'while :; do %s; done' >/dev/null 2>&1 </dev/null &"
        % line)


def pair(i):
    a, b, lan = "ldA%d" % i, "ldB%d" % i, "ldlan%d" % i
    for name in (a, b):
        add_cnt(name, "v", rootfs=ti.FLOW_ROOTFS)
    must(cli("plug", a, "eth0", lan), "plug %s" % a)
    if i % 2:
        x, lan = "ldx%d" % i, "ldlanx%d" % i
        must(cli("add", "a2b", x), "add a2b %s" % x)
        wait_topo(x, True)
        must(cli("plug", x, "A", "ldlan%d" % i), "plug %s A" % x)
        must(cli("plug", x, "B", lan), "plug %s B" % x)
    must(cli("plug", b, "eth0", lan), "plug %s" % b)
    for k, name in enumerate((a, b), 1):
        wait_answer(name)
        address(name, 0, "10.66.%d.%d/24" % (i, k))
    iperf_server(b, idle=20)
    for_ever(a, "iperf3 -c 10.66.%d.2 -t 60 -P 2; sleep 1" % i)


def busy():
    """the part of the cpus of the machine at work, over 3 seconds"""
    def ticks():
        with open("/proc/stat") as f:
            v = [int(x) for x in f.readline().split()[1:9]]
        return sum(v) - v[3] - v[4], sum(v)
    was = ticks()
    time.sleep(3)
    now = ticks()
    return 100 * (now[0] - was[0]) // max(1, now[1] - was[1])


def main():
    for i in range(max(2, CPUS // 2)):
        pair(i)
    for i in range(CPUS):
        name = "ldC%d" % i
        add_cnt(name, "v")
        wait_answer(name)
        for_ever(name, ":")
    time.sleep(3)
    print("the load is on %s: the %d cpus of this machine %d%% busy"
          % (NET, CPUS, busy()))


if __name__ == "__main__":
    try:
        main()
    except Fail as err:
        print("no whole load on %s: %s" % (NET, err))
        sys.exit(1)
