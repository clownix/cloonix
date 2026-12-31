#!/usr/bin/env python3
r"""conntrack - OVS Conntrack Tutorial.

    ./conntrack.py [net]     the net defaults to nemo

The tutorial of the Open vSwitch documentation on the connection tracker:
the flows of its table 0 send every TCP packet through ct(), which tells its
state, trk for tracked, new for the first packet of a connection, est for
the packets after; the SYN of left is committed, and only the packets of a
committed connection come back. The tutorial crafts the packets with scapy
between 192.168.0.2 and 10.0.0.2; here left and right are hosts with those
addresses, each with a route to the other on the lan, and the connection
is a real one, its ports 1024 and 2048 as in the tutorial.
https://docs.openvswitch.org/en/latest/tutorials/ovs-conntrack/

    left 192.168.0.2 ---- lan1 ---- s1 ---- lan2 ---- right 10.0.0.2
                         port 1      br0     port 2

  ACT 1  the flows of the tutorial on br0, and one for ARP, so that the two
         hosts find each other: ct_state=-trk sends to ct(table=0),
         +trk+new from left is committed, +trk+est passes both ways.
  ACT 2  left opens a connection to right, 1024 to 2048: one packet matches
         +trk+new, the rest +trk+est; the conntrack entry is there.
  ACT 3  right opens a connection to left: its SYN is +trk+new from port 2,
         which no flow lets through. A ping, no flow for ICMP, gets nothing.

Image: ovs_trixie (openvswitch-switch, netcat-openbsd)
Size:  3 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth1 sniff=on
    cloonix cli nemo sniff s1 eth1 --dump "tcp port 2048"

  The SYN of left crosses to right, then the SYN-ACK and the rest; in ACT 3
  the SYN of right is seen on eth1, never on eth0.

Important
  The tutorial names its ports veth_l0 and veth_r0; here they are eth0 and
  eth1 of s1, the OpenFlow ports 1 and 2.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, ovslib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from ovslib import (
    add_flows, bridge, flows, opening, ovs_up, ping, proof, reached, until,
    verdict)

HISTORY = """\
Connection tracking came to Linux with netfilter, written from 1998 by Rusty
Russell and the netfilter team: the kernel follows every connection, and a
firewall decides on the state of a connection rather than on one packet.
Open vSwitch gave its flows that state in 2015, the ct() action of Joe
Stringer and Justin Pettit, on the conntrack of the kernel, then on one of
its own for the userspace datapath.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl ovs-appctl nc"
HOST_MODULES = ("openvswitch",)

S1, LEFT, RIGHT = "s1", "left", "right"
ALL = (S1, LEFT, RIGHT)
WIRING = {
    S1: [(0, "lan1", None), (1, "lan2", None)],
    LEFT: [(0, "lan1", "192.168.0.2/24")],
    RIGHT: [(0, "lan2", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {LEFT: (-300, 0), "lan1": (-150, 0), S1: (0, 0), "lan2": (150, 0),
          RIGHT: (300, 0)}
ETHS = {(LEFT, "eth0"): 90, (S1, "eth0"): 270, (S1, "eth1"): 90,
        (RIGHT, "eth0"): 270}
CARD = r"""
    left ---- s1 ---- right
    192.168.0.2      10.0.0.2
  A connection from left is let in, one from right is not.
"""

FLOWS = [
    "table=0, priority=10, arp, actions=normal",
    "table=0, priority=50, ct_state=-trk, tcp, in_port=1, actions=ct(table=0)",
    "table=0, priority=50, ct_state=+trk+new, tcp, in_port=1, "
    "actions=ct(commit),2",
    "table=0, priority=50, ct_state=-trk, tcp, in_port=2, actions=ct(table=0)",
    "table=0, priority=50, ct_state=+trk+est, tcp, in_port=2, actions=1",
    "table=0, priority=50, ct_state=+trk+est, tcp, in_port=1, actions=2"]


def n_packets(dump, state, port):
    """n_packets of the flow ct_state=<state>,tcp,in_port=<port>."""
    for ln in dump.split("\n"):
        if "ct_state=%s,tcp,in_port=%d " % (state, port) in ln:
            for f in ln.replace(",", " ").split():
                if f.startswith("n_packets="):
                    return int(f.split("=")[1])
    return -1


def main():
    opening(*HOST_MODULES)
    ssh(LEFT, "ip route add 10.0.0.0/24 dev eth0")
    ssh(RIGHT, "ip route add 192.168.0.0/24 dev eth0")
    ovs_up(S1)
    bridge(S1, [(1, "eth0"), (2, "eth1")])

    step("act 1: the flows of the tutorial on br0")
    add_flows(S1, FLOWS)
    proof("s1, ovs-ofctl dump-flows br0:", flows(S1))
    hold()

    step("act 2: left opens a connection to right, 1024 to 2048")
    ssh(RIGHT, "nohup nc -l 2048 >/tmp/got </dev/null 2>&1 &")
    until(lambda: ":2048 " in ssh(RIGHT, "ss -ltn", check=False), 10, 1)
    ssh(LEFT, "echo hello right | nc -N -w 3 -p 1024 10.0.0.2 2048",
        check=False)
    got = ssh(RIGHT, "cat /tmp/got", check=False)
    entries = ssh(S1, "ovs-appctl dpctl/dump-conntrack | grep 2048",
                  check=False)
    after = flows(S1)
    proof("right received:", got or "nothing")
    proof("s1, ovs-appctl dpctl/dump-conntrack:", entries or "no entry")
    proof("s1, the counters of the flows:", after)
    hold()

    step("act 3: right opens a connection to left; a ping")
    ssh(LEFT, "nohup nc -l 3000 >/tmp/got </dev/null 2>&1 &")
    until(lambda: ":3000 " in ssh(LEFT, "ss -ltn", check=False), 10, 1)
    ssh(RIGHT, "echo hello left | nc -N -w 3 192.168.0.2 3000", check=False)
    back = ssh(LEFT, "cat /tmp/got", check=False)
    icmp = ping(LEFT, "10.0.0.2", 3)
    proof("left received:", back or "nothing")
    proof("left to right, a ping:", icmp)

    verdict([("left's connection reaches right", "hello right" in got),
             ("one packet of it was +trk+new and committed",
              n_packets(after, "+new+trk", 1) == 1),
             ("the packets after it were +trk+est, both ways",
              n_packets(after, "+est+trk", 1) > 0 and
              n_packets(after, "+est+trk", 2) > 0),
             ("the conntrack entry is 192.168.0.2:1024 to 10.0.0.2:2048",
              "src=192.168.0.2" in entries and "sport=1024" in entries),
             ("right's connection to left is dropped", "hello left" not in back),
             ("the ping, no flow for ICMP, gets nothing", not reached(icmp))])
    story("""
the network is left up. Things to try:

the connections the kernel tracks for br0:
cloonix cli %s ssh s1 "ovs-appctl dpctl/dump-conntrack"

let right in too, one more flow:
cloonix cli %s ssh s1 "ovs-ofctl add-flow br0 'table=0, priority=50, ct_state=+trk+new, tcp, in_port=2, actions=ct(commit),1'"
""" % (NET, NET))


main()
