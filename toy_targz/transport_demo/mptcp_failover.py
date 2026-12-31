#!/usr/bin/env python3
r"""mptcp_failover - a cable pulled: TCP stops, MPTCP goes on by the other path.

    ./mptcp_failover.py [net]     the net defaults to nemo

The two paths of mptcp_aggregate.py, 300 kB/s each. A transfer runs 20 s
and the cable of eth0 of client, path 1, is pulled 5 s in. The TCP
connection lives on path 1 alone: its segments are lost, its timer doubles
at each retransmission, nothing arrives any more. The MPTCP connection has
a subflow on each path: the data in flight on the dead one is sent again on
the other, a reinjection, and the transfer goes on at the rate of path 2.
Neither application saw anything but a socket. The kernel gives the dead
subflow up after one to a few seconds, a time that varies from run to run:
the rate given is the highest over 4 s, from 3 s after the pull on.
https://www.rfc-editor.org/rfc/rfc8684#section-3.3.6

    client eth0 10.0.1.1 -- lanA1 -- [path1] -- lanB1 -- server eth0 10.0.1.2
            ^ pulled 5 s in
    client eth1 10.0.2.1 -- lanA2 -- [path2] -- lanB2 -- server eth1 10.0.2.2

  ACT 1  TCP, 20 s: path 1 pulled 5 s in; the bytes received stop growing.
  ACT 2  the cable back; MPTCP, 20 s, the same pull: after a pause the
         bytes received go on growing, at about the rate of one path.

Image: transport_trixie (iproute2, python3)
Size:  2 containers, 4 lans, 2 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth1 sniff=on
    cloonix cli nemo sniff server eth1 --dump "tcp port 5002"

  After the pull, the segments of path 2 carry data sequence numbers, in
  the DSS option, that path 1 had carried already: the reinjection.
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, translib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, run, ssh, step, story
from translib import (
    acked_by_source, cable, cable_set, install, mptcp_up, opening, proof,
    rate, samples, say, send_in_thread, sink, verdict)

HISTORY = """\
Resilience was the first use of Multipath TCP: Siri, on iPhones from 2013,
keeps its connection when the phone leaves the wifi for the cellular
network. Korea Telecom and others used it from 2015 to bond LTE and wifi;
the RFC, 8684 in 2020, is the work of Alan Ford, Costin Raiciu, Mark
Handley, Olivier Bonaventure and Christoph Paasch.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3 ip ss"

CLIENT, SERVER, PATH1, PATH2 = "client", "server", "path1", "path2"
ALL = (CLIENT, SERVER)
WIRING = {
    CLIENT: [(0, "lanA1", "10.0.1.1/24"), (1, "lanA2", "10.0.2.1/24")],
    SERVER: [(0, "lanB1", "10.0.1.2/24"), (1, "lanB2", "10.0.2.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-380, 160), "lanA1": (-200, 60), PATH1: (0, 60),
          "lanB1": (200, 60), "lanA2": (-200, 260), PATH2: (0, 260),
          "lanB2": (200, 260), SERVER: (380, 160)}
ETHS = {(CLIENT, "eth0"): 60, (CLIENT, "eth1"): 120,
        (SERVER, "eth0"): 300, (SERVER, "eth1"): 240,
        (PATH1, "A"): 270, (PATH1, "B"): 90,
        (PATH2, "A"): 270, (PATH2, "B"): 90}
CARD = r"""
    client =X[ path1 ]== server     path1 pulled 5 s in
           ==[ path2 ]==
  TCP stops with its path; MPTCP goes on by the other one.
"""
SECONDS, PULL, SPAN = 20, 5, 4


def best(pts, t0):
    """The best kB/s over SPAN s from t0 on: when the kernel gives a dead
    subflow up varies from run to run."""
    return max([rate(pts, t, t + SPAN) for t, _b in pts
                if t >= t0 and t + SPAN <= pts[-1][0]] or [0])


def silence(pts, t0):
    """The longest time from t0 on with less than 10 kB arriving, s."""
    most = cur = 0
    for (ta, ba), (tb, bb) in zip(pts, pts[1:]):
        cur = cur + tb - ta if tb > t0 and bb - ba < 10000 else 0
        most = max(most, cur)
    return most


def pulled(proto, port, log):
    """SECONDS of proto, eth0 of client unplugged PULL s in: (kB/s before,
    the best kB/s from 3 s after the pull, the longest silence after it,
    {source: bytes acked} of its connections at the pull)."""
    t = send_in_thread(CLIENT, proto, "10.0.1.2", port, SECONDS)
    time.sleep(PULL)
    ss = ssh(CLIENT, "ss -tinH state established dport = %d" % port,
             check=False)
    cut = time.time()
    run("cloonix cli %s unplug client eth0" % NET, check=False)
    t.join()
    pts = samples(SERVER, log)
    before = rate(pts, pts[0][0] + 1 if pts else None, cut)
    return before, best(pts, cut + 3), silence(pts, cut), acked_by_source(ss)


def main():
    opening()
    for path, a, b in ((PATH1, "lanA1", "lanB1"), (PATH2, "lanA2", "lanB2")):
        cable(path, a, b)
        cable_set(path, "both", rate=300, delay=10)
    mptcp_up(CLIENT, SERVER, "10.0.2.2")
    install(CLIENT, "flowdemo.py")
    install(SERVER, "flowdemo.py")
    sink(SERVER, "tcp", 5001, "/root/tcp.log")
    sink(SERVER, "mptcp", 5002, "/root/mptcp.log")
    hold()

    step("act 1: TCP, %d s, path 1 pulled %d s in" % (SECONDS, PULL))
    tcp_before, tcp_after, _, _ = pulled("tcp", 5001, "/root/tcp.log")
    say("TCP: %.0f kB/s before the pull, %.0f kB/s after"
        % (tcp_before, tcp_after))
    hold()

    step("act 2: the cable back; MPTCP, %d s, the same pull" % SECONDS)
    run("cloonix cli %s plug client eth0 lanA1" % NET, check=False)
    time.sleep(2)
    mp_before, mp_after, mp_quiet, acked = pulled("mptcp", 5002,
                                                  "/root/mptcp.log")
    proof("client, the bytes its subflows had acked at the pull:",
          "\n".join("path %d, from %s: %d kB" % (i + 1, a, acked.get(a, 0) >> 10)
                    for i, a in enumerate(("10.0.1.1", "10.0.2.1"))))
    say("MPTCP: %.0f kB/s before the pull; %.0f s with nothing while path 2 "
        "took over; %.0f kB/s after" % (mp_before, mp_quiet, mp_after))
    hold()

    verdict([("TCP moved data before the pull", tcp_before >= 150),
             ("TCP: nothing after the pull", tcp_after < 10),
             ("MPTCP moved data on both paths before the pull, 100 kB "
              "each at least",
              min(acked.get("10.0.1.1", 0), acked.get("10.0.2.1", 0))
              >= 100 * 1024),
             ("MPTCP goes on after the pull, 150 kB/s over %d s at least"
              % SPAN,
              mp_after >= 150)])
    story("""
the network is left up, path 1 pulled. Things to try:

the cable back, then a new transfer on the two paths
cloonix cli %s plug client eth0 lanA1
cloonix cli %s ssh client "python3 /root/flowdemo.py send mptcp 10.0.1.2 5002 8"
""" % (NET, NET))


main()
