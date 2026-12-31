#!/usr/bin/env python3
r"""mptcp_aggregate - Multipath TCP: one connection, two paths, twice the rate.

    ./mptcp_aggregate.py [net]     the net defaults to nemo

client and server have two interfaces each, joined by two cables of 300
kB/s. A TCP connection takes one path. An MPTCP connection, RFC 8684, opens
like TCP with MP_CAPABLE in its SYN; server announces its second address
with ADD_ADDR, client opens a second subflow to it with MP_JOIN, and the
scheduler of the kernel spreads the data on both. The application only
asked for IPPROTO_MPTCP in its socket(): MPTCP is in Linux since 5.6, the
path manager is configured with ip mptcp of iproute2.
https://www.mptcp.dev

    client eth0 10.0.1.1 -- lanA1 -- [path1] -- lanB1 -- server eth0 10.0.1.2
    client eth1 10.0.2.1 -- lanA2 -- [path2] -- lanB2 -- server eth1 10.0.2.2
              300 kB/s each      ip mptcp endpoint add 10.0.2.2 signal

  ACT 1  TCP from client for 8 s: one path, about 300 kB/s.
  ACT 2  MPTCP for 8 s: ss lists two TCP subflows, one per path; about
         600 kB/s reach server.
  ACT 3  MPTCP client, TCP server: no MP_CAPABLE in the answer, the
         connection falls back to plain TCP and works.

Image: transport_trixie (iproute2, python3)
Size:  2 containers, 4 lans, 2 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth1 sniff=on
    cloonix cli nemo sniff server eth1 --dump "tcp port 5002"

  The SYN of the second subflow, from 10.0.2.1, with the option MP_JOIN,
  kind 30: the token in it names the connection it joins.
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
from demolib import NET, hold, ssh, step, story
from translib import (
    cable, cable_set, install, mptcp_up, opening, proof, rate, samples, say,
    send_in_thread, sink, verdict)

HISTORY = """\
Multipath TCP was designed at the IETF from 2009, Alan Ford, Costin Raiciu,
Mark Handley and Olivier Bonaventure, so that a host with several addresses
could use them all in one connection that a middlebox still takes for TCP.
Apple put it in Siri in 2013; the Linux implementation of Christoph Paasch
lived out of tree until the upstream one, Mat Martineau and Matthieu Baerts,
came into Linux 5.6 in 2020. RFC 8684 is its version 1.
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
    client ==[ path1 300 kB/s ]== server
           ==[ path2 300 kB/s ]==
  One MPTCP connection, a subflow on each path: twice the rate of TCP.
"""
SECONDS = 8


def transfer(proto, port, log):
    """SECONDS of proto to port; (kB/s at server after the first 2 s, the
    connections ss shows at client 4 s in)."""
    t = send_in_thread(CLIENT, proto, "10.0.1.2", port, SECONDS)
    time.sleep(4)
    conns = ssh(CLIENT, "ss -tnH state established dport = %d" % port,
                check=False)
    t.join()
    pts = samples(SERVER, log)
    kbs = rate(pts, pts[0][0] + 2 if pts else None)
    return kbs, [l for l in conns.split("\n") if l.strip()]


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
    sink(SERVER, "tcp", 5003, "/root/fallback.log")
    proof("server, ip mptcp endpoint show:",
          ssh(SERVER, "ip mptcp endpoint show"))
    hold()

    step("act 1: TCP, %d s" % SECONDS)
    tcp, tcp_conns = transfer("tcp", 5001, "/root/tcp.log")
    proof("client, ss -tn, its connections to server:", "\n".join(tcp_conns))
    say("TCP: %.0f kB/s" % tcp)
    hold()

    step("act 2: MPTCP, %d s" % SECONDS)
    mp, mp_conns = transfer("mptcp", 5002, "/root/mptcp.log")
    proof("client, ss -tn, the subflows:", "\n".join(mp_conns))
    say("MPTCP: %.0f kB/s" % mp)
    hold()

    step("act 3: MPTCP client, TCP server")
    fb, fb_conns = transfer("mptcp", 5003, "/root/fallback.log")
    proof("client, ss -tn:", "\n".join(fb_conns))
    say("fallback to TCP: %.0f kB/s" % fb)
    hold()

    verdict([("TCP: one connection, one path", len(tcp_conns) == 1),
             ("TCP: about the rate of one path, 200 to 330 kB/s",
              200 <= tcp <= 330),
             ("MPTCP: a subflow on each path",
              any("10.0.1.1:" in l for l in mp_conns)
              and any("10.0.2.1:" in l for l in mp_conns)),
             ("MPTCP: 1.6 times the rate of TCP at least", mp >= 1.6 * tcp),
             ("fallback: one plain TCP connection",
              len(fb_conns) == 1 and fb >= 200)])
    story("""
the network is left up. Things to try:

the events of the path manager, a transfer running meanwhile
cloonix cli %s ssh client "timeout 10 ip mptcp monitor"
cloonix cli %s ssh client "python3 /root/flowdemo.py send mptcp 10.0.1.2 5002 8"
""" % (NET, NET))


main()
