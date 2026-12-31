#!/usr/bin/env python3
"""sub_c2c_order - whatever the threads of a c2c, each flow keeps its order, with
losses or without. Four udp flows at once across the c2c, more than it can
carry, then small ones, then what it carries: iperf3 finds no datagram behind a
later one of its flow, or, a sender that the kernel moves to another cpu while
the first is behind may do it, less than one in a hundred. Then four tcp flows, both ways: what was sent again is said, not judged, and
what the socket lost.
"""
import json
import re
from sublib import *

A, P = "tisubORa", "tisubORp"
L, LP = "tisubORl", "tisubORlp"
C2C = "%s2%s" % (NET, PEER)
PORT = 5300
FLOWS = ("-u -b 0 -l 1400 -P 4", "-u -b 200M -l 300 -P 6",
         "-u -b 30M -l 1400 -P 6")


def lost(net):
    try:
        with open("/dev/shm/cloonix_%s/c2c/%s.stats" % (net, C2C)) as fd:
            return int(re.search(r"udp_dropped (\d+)", fd.read()).group(1))
    except (OSError, AttributeError):
        return -1


def udp_order(extra):
    """what the receiver says of the datagrams of the flows"""
    ssh(P, "rm -f /tmp/order; iperf3 -s -1 -D -J -p %d --logfile /tmp/order"
        % PORT, PEER)
    time.sleep(0.5)
    ssh(A, "timeout 25 iperf3 -c 10.5.7.2 -p %d -t 4 -f m %s" % (PORT, extra),
        timeout=60)
    time.sleep(0.5)
    log = ssh(P, "cat /tmp/order", PEER, check=False)
    try:
        end = json.loads(log)["end"]
        late = [st["udp"]["out_of_order"] for st in end["streams"]]
        whole = end["sum"]
    except (ValueError, KeyError):
        raise Fail("iperf3 %s: no result\n%s" % (extra, log[-600:]))
    if sum(late) * 100 > whole["packets"] - whole["lost_packets"]:
        raise Fail("iperf3 %s: datagrams behind a later one of their flow, by "
                   "flow: %s, of %d\n%s" % (extra, late, whole["packets"],
                                            ti.c2c_evidence(C2C)))
    print("      %s: %d datagrams, %.0f%% lost, %d out of order"
          % (extra, whole["packets"], whole["lost_percent"], sum(late)))


def tcp_again(extra):
    out = ssh(A, "timeout 25 iperf3 -c 10.5.7.2 -p %d -t 4 -f m -P 4 %s"
              % (PORT, extra), timeout=60)
    got = [ln for ln in out.splitlines() if ln.startswith("[SUM]")][-2:]
    if len(got) != 2:
        raise Fail("iperf3 tcp %s: no result\n%s" % (extra, out[-600:]))
    print("      tcp %s: %s" % (extra or "there", "; ".join(
        " ".join(ln.split()[5:]) for ln in got)))


def sub_c2c_order():
    clean(A, C2C)
    if in_topo(P, PEER):
        cli("del", P, net=PEER, quiet=True)
        wait_topo(P, False, net=PEER)
    try:
        add_cnt(A, "s", rootfs=PERF_ROOTFS)
        add_cnt(P, "s", net=PEER, rootfs=PERF_ROOTFS)
        must(cli("plug", A, "eth0", L), "plug")
        must(cli("plug", P, "eth0", LP, net=PEER), "plug peer")
        ti.add_c2c(C2C, L, LP)
        wait_answer(A)
        wait_answer(P, PEER)
        address(A, 0, "10.5.7.1/24")
        address(P, 0, "10.5.7.2/24", net=PEER)
        end = time.time() + 30
        while not ping(A, "10.5.7.2", 1, check=False):
            if time.time() > end:
                raise Fail("nothing crosses the c2c\n" + ti.c2c_evidence(C2C))
            time.sleep(0.2)
        for extra in FLOWS:
            udp_order(extra)
        ssh(P, "iperf3 -s -D -p %d" % PORT, PEER)
        time.sleep(0.5)
        tcp_again("")
        tcp_again("-R")
        time.sleep(1.2)
        print("      lost by the full socket: %d at %s, %d at %s"
              % (lost(NET), NET, lost(PEER), PEER))
        delete(C2C)
        wait_topo(C2C, False, net=PEER)
    finally:
        clean(A, C2C)
        if in_topo(P, PEER):
            cli("del", P, net=PEER, quiet=True)
            wait_topo(P, False, net=PEER)


if __name__ == "__main__":
    run("c2c_order", sub_c2c_order)
