#!/usr/bin/env python3
r"""router - Ryu book: Router.

    ./router.py [net]     the net defaults to nemo

The Router chapter of the Ryu book, its single tenant example: rest_router
turns each switch into a router driven over a REST API of c0. An address
given to a switch makes c0 answer ARP for it and route the subnet; a route,
a default gateway or a destination, makes c0 resolve the next hop and
write the flows that rewrite the MACs and decrement the TTL. The addresses
and routes are those of the book. The application is that of the book,
ported to os_ken.
https://book.ryu-sdn.org/en/html/rest_router.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653, REST on tcp 8080:
    c0 10.0.0.1, s1 .11, s2 .12, s3 .13

    h1 172.16.20.10           h2 172.16.10.10          h3 192.168.10.10
     |  172.16.20.1            |  172.16.10.1            |  192.168.10.1
     s1 --- l12 10.10.10.0/24 --- s2 --- l23 192.168.30.0/24 --- s3
       .1                      .2  .1                       .2

  ACT 1  c0 runs rest_router, the three switches connect; each is given
         its addresses: h1 pings its gateway, s1.
  ACT 2  the routes: s1 and s3 a default gateway, s2 a route to each
         subnet of the ends.
  ACT 3  h1 reaches h2 and h3, h2 reaches h3; the TTL of h3's answer to h1
         was decremented by each of the three routers.

Image: ovs_trixie (openvswitch-switch, python3-os-ken, curl)
Size:  7 containers, 6 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s2 eth2 sniff=on
    cloonix cli nemo sniff s2 eth2 --dump "icmp"

  The ping of h1 to h3 on l12: the MACs are those of s1 and s2, rewritten
  by the flows of c0, the addresses those of h1 and h3, the TTL 63.
"""
import os
import re
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, ovslib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, step, story
from ovslib import (
    attach, controller, opening, ping, proof, reached, rest, sdn_switch,
    verdict)

HISTORY = """\
A router forwards by the destination address, after a lookup in its table;
the routers of the first internet were the IMPs of BBN, 1969, then the
Cisco boxes of the 1980s. In the Ryu book the router is an application:
the switch only rewrites MACs and TTL as the flows of the controller tell
it, the routing table lives in the controller, set over REST.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager curl"
HOST_MODULES = ("openvswitch",)

C0, S1, S2, S3, H1, H2, H3 = "c0", "s1", "s2", "s3", "h1", "h2", "h3"
ALL = (C0, S1, S2, S3, H1, H2, H3)
WIRING = {
    C0: [(0, "ctl", "10.0.0.1/24")],
    S1: [(0, "ctl", "10.0.0.11/24"), (1, "lan1", None), (2, "l12", None)],
    S2: [(0, "ctl", "10.0.0.12/24"), (1, "lan2", None), (2, "l12", None),
         (3, "l23", None)],
    S3: [(0, "ctl", "10.0.0.13/24"), (1, "lan3", None), (2, "l23", None)],
    H1: [(0, "lan1", "172.16.20.10/24")],
    H2: [(0, "lan2", "172.16.10.10/24")],
    H3: [(0, "lan3", "192.168.10.10/24")],
}
GATEWAY = {H1: "172.16.20.1", H2: "172.16.10.1", H3: "192.168.10.1"}
LAYOUT = {C0: (0, -280), "ctl": (0, -170), S1: (-280, -40),
          "l12": (-140, -40), S2: (0, -40), "l23": (140, -40),
          S3: (280, -40), "lan1": (-280, 90), H1: (-280, 200),
          "lan2": (0, 90), H2: (0, 200), "lan3": (280, 90), H3: (280, 200)}
ETHS = {(C0, "eth0"): 180, (S1, "eth0"): 0, (S1, "eth1"): 180,
        (S1, "eth2"): 90, (S2, "eth0"): 0, (S2, "eth1"): 180,
        (S2, "eth2"): 270, (S2, "eth3"): 90, (S3, "eth0"): 0,
        (S3, "eth1"): 180, (S3, "eth2"): 270, (H1, "eth0"): 0,
        (H2, "eth0"): 0, (H3, "eth0"): 0}
CARD = r"""
    h1 -- s1 ---- s2 ---- s3 -- h3
                  |
                  h2
  Three switches made routers by the controller, over REST.
"""
ADDRESSES = {1: ("172.16.20.1/24", "10.10.10.1/24"),
             2: ("172.16.10.1/24", "10.10.10.2/24", "192.168.30.1/24"),
             3: ("192.168.10.1/24", "192.168.30.2/24")}


def router(n, body):
    return rest(C0, "POST", "/router/%016x" % n, body)


def main():
    opening(*HOST_MODULES)
    for i, sw in enumerate((S1, S2, S3)):
        sdn_switch(sw, i + 1)

    step("act 1: c0 runs rest_router, each switch given its addresses")
    controller(C0, "rest_router")
    attach([S1, S2, S3])
    said = ""
    for n, addrs in sorted(ADDRESSES.items()):
        for a in addrs:
            said += router(n, '{"address": "%s"}' % a)
    gw = ping(H1, "172.16.20.1")
    proof("h1 to its gateway, s1:", gw)
    hold()

    step("act 2: the routes")
    said += router(1, '{"gateway": "10.10.10.2"}')
    said += router(3, '{"gateway": "192.168.30.1"}')
    said += router(2, '{"destination": "172.16.20.0/24", '
                      '"gateway": "10.10.10.1"}')
    said += router(2, '{"destination": "192.168.10.0/24", '
                      '"gateway": "192.168.30.2"}')
    table = rest(C0, "GET", "/router/%016x" % 2)
    proof("c0, GET router of s2:", table)
    hold()

    step("act 3: the hosts reach each other through the three routers")
    h1h2 = ping(H1, "172.16.10.10")
    h1h3 = ping(H1, "192.168.10.10")
    h2h3 = ping(H2, "192.168.10.10")
    proof("h1 to h2:", h1h2)
    proof("h1 to h3:", h1h3)
    proof("h2 to h3:", h2h3)
    ttl = re.findall(r"ttl=(\d+)", h1h3)

    verdict([("c0 takes the seven addresses and the four routes",
              said.count('"success"') == 11),
             ("s1 answers h1 for its gateway", reached(gw)),
             ("h1 reaches h2 through s1 and s2", reached(h1h2)),
             ("h1 reaches h3 through the three", reached(h1h3)),
             ("h2 reaches h3", reached(h2h3)),
             ("the answer of h3 lost 3 of its TTL of 64, one per router",
              bool(ttl) and ttl[0] == "61")])
    story("""
the network is left up. Things to try:

the flows c0 wrote into s2, the MACs rewritten and dec_ttl:
cloonix cli %s ssh s2 "ovs-ofctl -O OpenFlow13 dump-flows br0"

the routing table of every router at once:
cloonix cli %s ssh c0 "curl -s http://127.0.0.1:8080/router/all"
""" % (NET, NET))


main()
