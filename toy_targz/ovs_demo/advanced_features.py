#!/usr/bin/env python3
r"""advanced_features - Open vSwitch Advanced Features.

    ./advanced_features.py [net]     the net defaults to nemo

The tutorial of the Open vSwitch documentation that builds, with ovs-ofctl
and no controller, a VLAN-capable MAC-learning switch in five tables: p1 a
trunk carrying every VLAN, p2 an access port of VLAN 20, p3 and p4 access
ports of VLAN 30. The flows are those of the tutorial, each table tested
with ofproto/trace as it does, then with real hosts on the four ports in
place of its sandbox.
https://docs.openvswitch.org/en/latest/tutorials/ovs-advanced/

                     t  eth0.20 10.20.0.1, eth0.30 10.30.0.1
                     |  lan1, the trunk
         a ---- lan2 s1 lan4 ---- c
    10.20.0.2  VLAN 20  |  VLAN 30  10.30.0.4
                     lan3, VLAN 30
                     |
                     b  10.30.0.3

  ACT 1  table 0, admission control: a frame from a multicast source, or to
         a reserved multicast address (STP and the like), is dropped.
  ACT 2  table 1, VLAN input: the trunk takes any frame, an access port an
         untagged frame only, which gets the VLAN of its port.
  ACT 3  tables 2 and 3: learn() writes the source MAC and VLAN into table
         10, the destination is looked up there.
  ACT 4  table 4, output: a reaches t on VLAN 20, b reaches c and t on
         VLAN 30; a, also given 10.30.0.2, does not reach b. Table 10 holds
         the MACs learnt, VLAN by VLAN.

Image: ovs_trixie (openvswitch-switch)
Size:  5 containers, 4 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth0 sniff=on
    cloonix cli nemo sniff s1 eth0 --dump vlan 20

  On the trunk, the ping of a to t carries the 802.1Q tag 20 that table 1
  pushed on p2 and table 4 keeps on p1.

Important
  The tutorial names its ports p1 to p4; here they are eth0 to eth3 of s1,
  given the OpenFlow ports 1 to 4 by ofport_request. The trunk host t
  makes its VLAN interfaces with ip link, the 8021q module of the host.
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
    add_flows, bridge, flows, opening, ovs_up, ping, proof, reached, trace,
    verdict)

HISTORY = """\
Open vSwitch was started in 2009 at Nicira by Ben Pfaff, Justin Pettit and
others, as the switch of the hypervisors that OpenFlow had made
programmable. Its flow tables go beyond OpenFlow: resubmit to another table,
registers, and learn(), a flow that writes flows, the Nicira extensions with
which this tutorial of Ben Pfaff builds a learning switch out of tables.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl ovs-appctl"
HOST_MODULES = ("openvswitch",)

S1, T, A, B, C = "s1", "t", "a", "b", "c"
ALL = (S1, T, A, B, C)
WIRING = {
    S1: [(0, "lan1", None), (1, "lan2", None), (2, "lan3", None),
         (3, "lan4", None)],
    T: [(0, "lan1", None)],
    A: [(0, "lan2", "10.20.0.2/24")],
    B: [(0, "lan3", "10.30.0.3/24")],
    C: [(0, "lan4", "10.30.0.4/24")],
}
GATEWAY = {}
LAYOUT = {S1: (0, 0), "lan1": (0, -110), T: (0, -220), "lan2": (-150, 80),
          A: (-300, 160), "lan3": (0, 130), B: (0, 260), "lan4": (150, 80),
          C: (300, 160)}
ETHS = {(S1, "eth0"): 0, (S1, "eth1"): 225, (S1, "eth2"): 180,
        (S1, "eth3"): 135, (T, "eth0"): 180, (A, "eth0"): 45,
        (B, "eth0"): 0, (C, "eth0"): 315}
CARD = r"""
          t (trunk)
          |
   a -- s1 -- c      p1 trunk, p2 VLAN 20, p3 p4 VLAN 30
          |
          b
  A VLAN learning switch in five flow tables, no controller.
"""

TABLE0 = [
    "table=0, dl_src=01:00:00:00:00:00/01:00:00:00:00:00, actions=drop",
    "table=0, dl_dst=01:80:c2:00:00:00/ff:ff:ff:ff:ff:f0, actions=drop",
    "table=0, priority=0, actions=resubmit(,1)"]
TABLE1 = [
    "table=1, priority=0, actions=drop",
    "table=1, priority=99, in_port=1, actions=resubmit(,2)",
    "table=1, priority=99, in_port=2, vlan_tci=0, "
    "actions=mod_vlan_vid:20, resubmit(,2)",
    "table=1, priority=99, in_port=3, vlan_tci=0, "
    "actions=mod_vlan_vid:30, resubmit(,2)",
    "table=1, priority=99, in_port=4, vlan_tci=0, "
    "actions=mod_vlan_vid:30, resubmit(,2)"]
TABLE23 = [
    "table=2 actions=learn(table=10, NXM_OF_VLAN_TCI[0..11], "
    "NXM_OF_ETH_DST[]=NXM_OF_ETH_SRC[], "
    "load:NXM_OF_IN_PORT[]->NXM_NX_REG0[0..15]), resubmit(,3)",
    "table=3 priority=50 actions=resubmit(,10), resubmit(,4)",
    "table=3 priority=99 dl_dst=01:00:00:00:00:00/01:00:00:00:00:00 "
    "actions=resubmit(,4)"]
TABLE4 = [
    "table=4 reg0=1 actions=1",
    "table=4 reg0=2 actions=strip_vlan,2",
    "table=4 reg0=3 actions=strip_vlan,3",
    "table=4 reg0=4 actions=strip_vlan,4",
    "table=4 reg0=0 priority=99 dl_vlan=20 actions=1,strip_vlan,2",
    "table=4 reg0=0 priority=99 dl_vlan=30 actions=1,strip_vlan,3,4",
    "table=4 reg0=0 priority=50 actions=1"]


def dropped(out):
    return "Datapath actions: drop" in out


def main():
    opening(*HOST_MODULES)
    for vid in (20, 30):
        ssh(T, "ip link add link eth0 name eth0.%d type vlan id %d"
            % (vid, vid))
        ssh(T, "ip addr add 10.%d.0.1/24 dev eth0.%d" % (vid, vid))
        ssh(T, "ip link set dev eth0.%d up" % vid)
    ovs_up(S1)
    bridge(S1, [(1, "eth0"), (2, "eth1"), (3, "eth2"), (4, "eth3")])

    step("act 1: table 0, admission control")
    add_flows(S1, TABLE0)
    t_stp = trace(S1, "in_port=1,dl_dst=01:80:c2:00:00:05")
    t_mcsrc = trace(S1, "in_port=1,dl_src=01:00:00:00:00:01")
    proof("ofproto/trace, a frame to 01:80:c2:00:00:05 on p1:", t_stp)
    hold()

    step("act 2: table 1, VLAN input processing")
    add_flows(S1, TABLE1)
    t_trunk = trace(S1, "in_port=1,vlan_tci=5")
    t_access = trace(S1, "in_port=2")
    t_tagged = trace(S1, "in_port=2,vlan_tci=5")
    proof("ofproto/trace, a frame of VLAN 5 on the trunk p1:", t_trunk)
    proof("ofproto/trace, an untagged frame on p2:", t_access)
    proof("ofproto/trace, a frame of VLAN 5 on the access port p2:",
          t_tagged)
    hold()

    step("act 3: tables 2 and 3, learning and lookup")
    add_flows(S1, TABLE23)
    trace(S1, "in_port=1,vlan_tci=20,dl_src=50:00:00:00:00:01,"
              "dl_dst=ff:ff:ff:ff:ff:ff -generate")
    learnt = flows(S1, 10)
    proof("ofproto/trace -generate, a broadcast of VLAN 20 on p1, then "
          "table 10:", learnt)
    hold()

    step("act 4: table 4, output; pings on the two VLANs")
    add_flows(S1, TABLE4)
    ssh(A, "ip addr add 10.30.0.2/24 dev eth0")
    a_t = ping(A, "10.20.0.1")
    b_c = ping(B, "10.30.0.4")
    b_t = ping(B, "10.30.0.1")
    a_b = ping(A, "10.30.0.3", 3)
    table10 = flows(S1, 10)
    proof("a to t, VLAN 20:", a_t)
    proof("b to c and b to t, VLAN 30:", b_c + b_t)
    proof("a, given 10.30.0.2 too, to b:", a_b)
    proof("table 10, the MACs learnt, VLAN 20 (0x014) and 30 (0x01e):",
          table10)

    verdict([("table 0 drops a frame to a reserved multicast address",
              dropped(t_stp)),
             ("table 0 drops a frame from a multicast source",
              dropped(t_mcsrc)),
             ("the trunk p1 takes a tagged frame to table 2",
              "resubmit(,2)" in t_trunk),
             ("an untagged frame on p2 gets VLAN 20",
              "mod_vlan_vid:20" in t_access),
             ("a tagged frame on an access port is dropped",
              dropped(t_tagged)),
             ("learn() writes the source of a frame into table 10",
              "50:00:00:00:00:01" in learnt),
             ("a reaches t on VLAN 20", reached(a_t)),
             ("b reaches c and t on VLAN 30", reached(b_c) and reached(b_t)),
             ("VLAN 20 does not reach VLAN 30", not reached(a_b)),
             ("table 10 holds MACs of both VLANs",
              "vlan_tci=0x0014" in table10 and "vlan_tci=0x001e" in table10)])
    story("""
the network is left up. Things to try:

every table, with its counters:
cloonix cli %s ssh s1 "ovs-ofctl dump-flows br0"

a frame of VLAN 30 from b, table by table:
cloonix cli %s ssh s1 "ovs-appctl ofproto/trace br0 in_port=3,dl_dst=ff:ff:ff:ff:ff:ff"
""" % (NET, NET))


main()
