#!/usr/bin/env python3
r"""switching_hub - Ryu book: Switching Hub.

    ./switching_hub.py [net]     the net defaults to nemo

The first chapter of the Ryu book: a learning switch written as a controller
application, simple_switch_13. At its connection the switch gets one flow,
the table-miss, which sends every frame to the controller. For each
Packet-In the application learns the source MAC on its port and, the
destination known, installs a flow so that the next frames of the pair stay
in the switch. The application is that of the book, ported to os_ken.
https://book.ryu-sdn.org/en/html/switching_hub.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653
    c0 (os-ken, 10.0.0.1) ---- ctl ---- s1 (10.0.0.11)
                                        |  port 1, 2, 3
                                  h1 ---+--- h2 --- h3
                         192.168.0.1  .2  .3, one lan each

  ACT 1  c0 runs simple_switch_13, s1 connects: the table-miss flow,
         priority 0, actions CONTROLLER:65535, is all it has.
  ACT 2  h1 pings h2: the first frames go to c0 as Packet-In, which learns
         and installs the two flows of the pair, priority 1.
  ACT 3  h1 pings h3: two more flows; the Packet-In of c0 were only for the
         first frames of each pair.

Image: ovs_trixie (openvswitch-switch, python3-os-ken)
Size:  5 containers, 4 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth0 sniff=on
    cloonix cli nemo sniff s1 eth0 --dump "tcp port 6653"

  The OpenFlow of ACT 2: an OFPT_PACKET_IN carrying the ARP of h1, then the
  OFPT_FLOW_MOD that c0 answers with.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, ovslib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, step, story
from ovslib import (
    attach, controller, flows, opening, osken_log, ping, proof, reached,
    sdn_switch, verdict)

HISTORY = """\
OpenFlow came out of Stanford in 2008, the paper of Nick McKeown and his
group: the forwarding table of a switch written from outside, by a
controller, so that new protocols could be tried on a campus network. Ryu,
the controller framework of NTT, came in 2012 with a book whose first
chapter is this switching hub; os-ken is its fork, kept by OpenStack for
Neutron since 2019.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager"
HOST_MODULES = ("openvswitch",)

C0, S1, H1, H2, H3 = "c0", "s1", "h1", "h2", "h3"
ALL = (C0, S1, H1, H2, H3)
WIRING = {
    C0: [(0, "ctl", "10.0.0.1/24")],
    S1: [(0, "ctl", "10.0.0.11/24"), (1, "lan1", None), (2, "lan2", None),
         (3, "lan3", None)],
    H1: [(0, "lan1", "192.168.0.1/24")],
    H2: [(0, "lan2", "192.168.0.2/24")],
    H3: [(0, "lan3", "192.168.0.3/24")],
}
GATEWAY = {}
LAYOUT = {C0: (0, -240), "ctl": (0, -120), S1: (0, 0), "lan1": (-170, 90),
          H1: (-320, 170), "lan2": (0, 130), H2: (0, 260),
          "lan3": (170, 90), H3: (320, 170)}
ETHS = {(C0, "eth0"): 180, (S1, "eth0"): 0, (S1, "eth1"): 225,
        (S1, "eth2"): 180, (S1, "eth3"): 135, (H1, "eth0"): 45,
        (H2, "eth0"): 0, (H3, "eth0"): 315}
CARD = r"""
          c0  os-ken, simple_switch_13
          |   OpenFlow 1.3
          s1
       /  |  \
     h1   h2   h3
  A learning switch written as a controller application.
"""


def main():
    opening(*HOST_MODULES)
    sdn_switch(S1, 1)

    step("act 1: c0 runs simple_switch_13, s1 connects")
    controller(C0, "simple_switch_13")
    attach([S1])
    first = flows(S1, of13=True)
    proof("s1, dump-flows:", first)
    hold()

    step("act 2: h1 pings h2, the Packet-In and the flows they bring")
    h1h2 = ping(H1, "192.168.0.2")
    after2 = flows(S1, of13=True)
    pin = osken_log(C0, "packet in")
    proof("h1 to h2:", h1h2)
    proof("c0, the Packet-In of simple_switch_13:", pin)
    proof("s1, dump-flows:", after2)
    hold()

    step("act 3: h1 pings h3")
    h1h3 = ping(H1, "192.168.0.3")
    after3 = flows(S1, of13=True)
    proof("h1 to h3:", h1h3)
    proof("s1, dump-flows:", after3)

    n2 = after2.count("priority=1,")
    n3 = after3.count("priority=1,")
    verdict([("s1 starts with the table-miss flow only",
              "priority=0 actions=CONTROLLER:65535" in first and
              "priority=1," not in first),
             ("the first frames reach c0 as Packet-In",
              pin.count("packet in") >= 2),
             ("h1 reaches h2", reached(h1h2)),
             ("c0 installed the flows of h1 and h2", n2 >= 2),
             ("h1 reaches h3", reached(h1h3)),
             ("two more flows for h1 and h3", n3 >= n2 + 2)])
    story("""
the network is left up. Things to try:

the log of the application, every Packet-In:
cloonix cli %s ssh c0 "tail -f /var/log/osken.log"

the flows, their counters growing under a ping:
cloonix cli %s ssh s1 "ovs-ofctl -O OpenFlow13 dump-flows br0"
""" % (NET, NET))


main()
