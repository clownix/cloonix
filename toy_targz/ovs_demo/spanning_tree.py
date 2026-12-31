#!/usr/bin/env python3
r"""spanning_tree - Ryu book: Spanning Tree.

    ./spanning_tree.py [net]     the net defaults to nemo

The Spanning Tree chapter of the Ryu book: three switches in a loop, and
the spanning tree computed by the controller, stplib, from the BPDUs it
sends and receives through the switches. The bridge priorities of
simple_switch_stp_13 make s1 the root; one port of the loop is blocked, by
an OpenFlow port configuration, NO_FWD. A link cut, the tree is computed
again and the blocked port goes through LISTEN and LEARN to FORWARD. The
application is that of the book, ported to os_ken.
https://book.ryu-sdn.org/en/html/spanning_tree.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653: c0 10.0.0.1,
    s1 .11, s2 .12, s3 .13

          h1 192.168.0.1
          |
          s1 (root, 0x8000)
         /  \
      l12    l13
       /      \
     s2 ------ s3 (0xa000)
  (0x9000) l23  |
     |          h3 192.168.0.3
     h2 192.168.0.2

  ACT 1  c0 runs simple_switch_stp_13, the three switches connect: every
         port LISTEN, then LEARN, then FORWARD, but the port 2 of s3, on
         l23, BLOCK.
  ACT 2  the hosts reach each other; the loop is there and no broadcast
         storm: s3 forwards nothing on its port 2.
  ACT 3  the link s1-s2 cut: s2 hears no BPDU of the root on it, the tree
         is computed again, the port 2 of s3 goes to FORWARD and h1
         reaches h2 through s3.

Image: ovs_trixie (openvswitch-switch, python3-os-ken)
Size:  7 containers, 7 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s3 eth2 sniff=on
    cloonix cli nemo sniff s3 eth2 --dump

  The configuration BPDUs that s2 sends to s3 every 2 seconds, to
  01:80:c2:00:00:00, written by c0 in Packet-Out: root s1, the path cost
  to it, the bridge id of s2.

Important
  A convergence takes the forward delay twice, 15 seconds in LISTEN and 15
  in LEARN, and after the cut the max age of 20 seconds before it: the
  demo waits.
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
from demolib import NET, hold, run, ssh, step, story
from ovslib import (
    attach, controller, opening, ping, port_config, proof, reached,
    sdn_switch, until, verdict)
from toylib import pings

HISTORY = """\
Radia Perlman wrote the spanning tree algorithm at Digital Equipment in
1985, so that bridges joined in loops would agree on a tree and the loops
would not carry broadcasts forever; it became IEEE 802.1D in 1990. In the
Ryu book the switches run no spanning tree, the controller does it for
them, sending and reading the BPDUs through OpenFlow.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager"
HOST_MODULES = ("openvswitch",)

C0, S1, S2, S3, H1, H2, H3 = "c0", "s1", "s2", "s3", "h1", "h2", "h3"
ALL = (C0, S1, S2, S3, H1, H2, H3)
WIRING = {
    C0: [(0, "ctl", "10.0.0.1/24")],
    S1: [(0, "ctl", "10.0.0.11/24"), (1, "lan1", None), (2, "l12", None),
         (3, "l13", None)],
    S2: [(0, "ctl", "10.0.0.12/24"), (1, "lan2", None), (2, "l12", None),
         (3, "l23", None)],
    S3: [(0, "ctl", "10.0.0.13/24"), (1, "lan3", None), (2, "l23", None),
         (3, "l13", None)],
    H1: [(0, "lan1", "192.168.0.1/24")],
    H2: [(0, "lan2", "192.168.0.2/24")],
    H3: [(0, "lan3", "192.168.0.3/24")],
}
GATEWAY = {}
LAYOUT = {C0: (-380, -200), "ctl": (-380, -60), S1: (0, -120),
          "lan1": (0, -230), H1: (0, -330), "l12": (-130, 0),
          "l13": (130, 0), S2: (-200, 120), S3: (200, 120),
          "l23": (0, 140), "lan2": (-200, 230), H2: (-200, 330),
          "lan3": (200, 230), H3: (200, 330)}
ETHS = {(C0, "eth0"): 180, (S1, "eth0"): 270, (S1, "eth1"): 0,
        (S1, "eth2"): 225, (S1, "eth3"): 135, (S2, "eth0"): 270,
        (S2, "eth1"): 180, (S2, "eth2"): 45, (S2, "eth3"): 90,
        (S3, "eth0"): 0, (S3, "eth1"): 180, (S3, "eth2"): 270,
        (S3, "eth3"): 315, (H1, "eth0"): 180, (H2, "eth0"): 0,
        (H3, "eth0"): 0}
CARD = r"""
            s1  root
           /  \
         s2 -X- s3     one port blocked, the loop opened
  The controller computes the spanning tree of three switches.
"""


def logged(states, dpid, port, role, state):
    """stplib logged that port of that switch in that role and state."""
    return re.search(r"dpid=0*%d: \[port=%d\] %s +/ %s"
                     % (dpid, port, role, state), states) is not None


def states_since(line):
    """The port states logged by stplib after the line number given."""
    return ssh(C0, "tail -n +%d /var/log/osken.log | grep -E 'PORT +/'"
               % line, check=False)


def main():
    opening(*HOST_MODULES)
    for i, sw in enumerate((S1, S2, S3)):
        sdn_switch(sw, i + 1)

    step("act 1: c0 runs simple_switch_stp_13, the switches connect")
    controller(C0, "simple_switch_stp_13")
    attach([S1, S2, S3])
    tree = until(lambda: "NO_FWD" in port_config(S3, 2) and
                 pings(H1, "192.168.0.3") and pings(H1, "192.168.0.2"), 120, 3)
    states = states_since(1)
    proof("c0, the port states of stplib:", states)
    proof("s3, the configuration of its port 2:", port_config(S3, 2))
    hold()

    step("act 2: the hosts reach each other, the loop blocked")
    h1h2 = ping(H1, "192.168.0.2")
    h1h3 = ping(H1, "192.168.0.3")
    h2h3 = ping(H2, "192.168.0.3")
    proof("h1 to h2, h1 to h3, h2 to h3:", h1h2 + h1h3 + h2h3)
    hold()

    step("act 3: the link s1-s2 cut, the tree computed again")
    mark = int(ssh(C0, "wc -l < /var/log/osken.log", check=False).strip()
               or 0) + 1
    # cut in cloonix, eth2 of s1 off l12: an ip link set down on a switch
    # is undone by stplib, whose every port_mod clears OFPPC_PORT_DOWN
    r = run("cloonix cli %s unplug s1 eth2 l12" % NET, check=False)
    if r.returncode:
        raise RuntimeError("unplug of s1 eth2 refused: %s"
                           % ((r.stderr + r.stdout).strip() or "no answer"))
    again = until(lambda: pings(H1, "192.168.0.2"), 150, 3)
    after = states_since(mark)
    cfg = port_config(S3, 2)
    h1h2_cut = ping(H1, "192.168.0.2")
    proof("c0, the port states after the cut:", after)
    proof("s3, the configuration of its port 2:", cfg or "none")
    proof("h1 to h2, through s3:", h1h2_cut)

    verdict([("the tree converges, s1 the root",
              tree and "dpid=0000000000000001" in states),
             ("the port 2 of s3 is blocked",
              logged(states, 3, 2, "NON_DESIGNATED_PORT", "BLOCK")),
             ("the hosts reach each other through the loop",
              reached(h1h2) and reached(h1h3) and reached(h2h3)),
             ("after the cut, the port 2 of s3 goes through LISTEN and LEARN",
              logged(after, 3, 2, "DESIGNATED_PORT", "LISTEN") and
              logged(after, 3, 2, "DESIGNATED_PORT", "LEARN")),
             ("and forwards", again and "NO_FWD" not in cfg),
             ("h1 reaches h2 through s3", reached(h1h2_cut))])
    story("""
the network is left up. Things to try:

the BPDUs of the root, every 2 seconds, on a link of s1:
cloonix cli %s ssh s1 "tcpdump -c 3 -nei eth3 ether dst 01:80:c2:00:00:00"

the link back: the tree is computed once more, s3 blocks again
cloonix cli %s plug s1 eth2 l12
""" % (NET, NET))


main()
