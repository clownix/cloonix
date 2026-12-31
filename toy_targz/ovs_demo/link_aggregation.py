#!/usr/bin/env python3
r"""link_aggregation - Ryu book: Link Aggregation.

    ./link_aggregation.py [net]     the net defaults to nemo

The Link Aggregation chapter of the Ryu book: h1 bonds its two interfaces
in 802.3ad mode, and the switch has no LACP of its own, the controller
answers for it. simple_switch_lacp_13 runs lacplib on the ports 1 and 2 of
s1: each LACP data unit of h1 comes to c0 as a Packet-In, c0 answers, and
a flow keeps the exchange going; a port whose LACP stops is taken out of
the aggregate. The application is that of the book, ported to os_ken.
https://book.ryu-sdn.org/en/html/link_aggregation.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653
    c0 (os-ken, 10.0.0.1) ---- ctl ---- s1 (10.0.0.11)
                                ports 1, 2  |  ports 3, 4, 5
                h1 bond0 ===== lag0, lag1 ==+--- h2, h3, h4
                192.168.0.1                       .2  .3  .4

  ACT 1  c0 runs simple_switch_lacp_13, s1 connects; h1 makes bond0 of
         eth0 and eth1, 802.3ad, LACP every second.
  ACT 2  the LACP of h1 reaches c0 on the ports 1 and 2, c0 answers: both
         links of h1 collect and distribute, the bond has a partner, h1
         reaches h2.
  ACT 3  eth1 of h1 is cut under a ping to h2: c0 stops hearing LACP on
         port 2 and takes it out; the traffic stays on port 1.

Image: ovs_trixie (openvswitch-switch, python3-os-ken)
Size:  6 containers, 6 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf h1 eth0 sniff=on
    cloonix cli nemo sniff h1 eth0 --dump

  Among the frames, the LACP data units of h1 and their answers, written by
  c0: a slow protocol frame, EtherType 0x8809, to 01:80:c2:00:00:02, every
  second.

Important
  The bond of h1 is made by the bonding module of the host, which a
  container cannot load: sudo modprobe bonding.
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, ovslib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from ovslib import (
    attach, controller, flows, loss_of, opening, ping, proof, reached,
    sdn_switch, verdict, wait_log)

HISTORY = """\
Link aggregation was standardised by the IEEE in 2000 as 802.3ad, then
moved to 802.1AX: several links between two devices make one, and LACP,
the Link Aggregation Control Protocol, lets both ends agree on which links
belong to it. On Linux it is the bonding driver, from 1999. The Ryu book
lets the controller speak LACP for a switch that does not.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager"
HOST_MODULES = ("openvswitch", "bonding")

C0, S1, H1, H2, H3, H4 = "c0", "s1", "h1", "h2", "h3", "h4"
ALL = (C0, S1, H1, H2, H3, H4)
WIRING = {
    C0: [(0, "ctl", "10.0.0.1/24")],
    S1: [(0, "ctl", "10.0.0.11/24"), (1, "lag0", None), (2, "lag1", None),
         (3, "lan3", None), (4, "lan4", None), (5, "lan5", None)],
    H1: [(0, "lag0", None), (1, "lag1", None)],
    H2: [(0, "lan3", "192.168.0.2/24")],
    H3: [(0, "lan4", "192.168.0.3/24")],
    H4: [(0, "lan5", "192.168.0.4/24")],
}
GATEWAY = {}
LAYOUT = {C0: (0, -240), "ctl": (0, -120), S1: (0, 0),
          "lag0": (-170, -40), "lag1": (-170, 60), H1: (-330, 10),
          "lan3": (130, 120), H2: (60, 260), "lan4": (200, 30),
          H3: (340, 30), "lan5": (130, -70), H4: (300, -140)}
ETHS = {(C0, "eth0"): 180, (S1, "eth0"): 0, (S1, "eth1"): 290,
        (S1, "eth2"): 250, (S1, "eth3"): 150, (S1, "eth4"): 90,
        (S1, "eth5"): 30, (H1, "eth0"): 60, (H1, "eth1"): 120,
        (H2, "eth0"): 0, (H3, "eth0"): 270, (H4, "eth0"): 210}
CARD = r"""
          c0  os-ken, simple_switch_lacp_13
          |
   h1 ==== s1 --- h2, h3, h4
   bond0, 802.3ad: two links, one aggregate
  The controller speaks LACP for the switch.
"""


def main():
    opening(*HOST_MODULES)
    sdn_switch(S1, 1)

    step("act 1: c0 runs simple_switch_lacp_13; h1 bonds eth0 and eth1")
    controller(C0, "simple_switch_lacp_13")
    attach([S1])
    ssh(H1, "ip link add bond0 type bond mode 802.3ad miimon 100 "
            "lacp_rate fast")
    for eth in ("eth0", "eth1"):
        ssh(H1, "ip link set %s down" % eth)
        ssh(H1, "ip link set %s master bond0" % eth)
    ssh(H1, "ip addr add 192.168.0.1/24 dev bond0")
    ssh(H1, "ip link set dev bond0 up")
    hold()

    step("act 2: LACP between h1 and c0, then a ping")
    heard = wait_log(C0, "PORT=2 LACP received", 60)
    heard1 = wait_log(C0, "PORT=1 LACP received", 10)
    # a link of bond0 carries traffic once it collects and distributes,
    # the bits 0x10 and 0x20 of its state, 802.3ad waiting 2 s after its
    # first LACP: before, a ping may be lost
    for _ in range(20):
        links = ssh(H1, "ip -d link show eth0; ip -d link show eth1",
                    check=False)
        states = [int(n) for n in
                  re.findall(r"ad_actor_oper_port_state (\d+)", links)]
        if len(states) == 2 and all(n & 0x30 == 0x30 for n in states):
            break
        time.sleep(1)
    bond = ssh(H1, "cat /proc/net/bonding/bond0", check=False)
    # the partner by netlink: /proc/net/bonding shows it only to a
    # CAP_NET_ADMIN of the host, not to the root of a container
    ad = ssh(H1, "ip -d link show bond0", check=False)
    partner = re.search(r"ad_partner_mac (\S+)", ad)
    lacp_flows = flows(S1, of13=True)
    h1h2 = ping(H1, "192.168.0.2")
    proof("c0, lacplib:", (heard1 + heard).strip().split("\n")[-1])
    proof("h1, /proc/net/bonding/bond0:", bond or "no bond0")
    proof("h1, the state of eth0 and eth1 in bond0, by netlink:",
          "\n".join("eth%d: %d%s" % (i, n, ", collecting and distributing"
                                      if n & 0x30 == 0x30 else "")
                    for i, n in enumerate(states)) or links)
    proof("h1, the partner of bond0, by netlink:",
          "ad_partner_mac %s" % partner.group(1) if partner else
          ad or "no bond0")
    proof("s1, the flows of LACP, EtherType 0x8809:", lacp_flows)
    proof("h1 to h2:", h1h2)
    hold()

    step("act 3: eth1 of h1 cut under a ping to h2")
    ssh(H1, "nohup ping -c 20 -i 0.5 -W 1 192.168.0.2 >/tmp/ping.txt "
            "2>&1 </dev/null &")
    time.sleep(2)
    ssh(H1, "ip link set dev eth1 down")
    out = wait_log(C0, "port: 2 enabled: False", 30)
    time.sleep(10)
    during = ssh(H1, "cat /tmp/ping.txt", check=False)
    after = ping(H1, "192.168.0.2")
    proof("c0, lacplib:", out or "nothing")
    proof("h1 to h2, the cut in the middle:", during)
    proof("h1 to h2, after:", after)

    verdict([("c0 hears the LACP of h1 on the ports 1 and 2",
              bool(heard.strip()) and bool(heard1.strip())),
             ("the bond of h1 has a partner",
              bool(partner) and partner.group(1) != "00:00:00:00:00:00"),
             ("both links of h1 collect and distribute",
              len(states) == 2 and all(n & 0x30 == 0x30 for n in states)),
             ("s1 sends the LACP of the ports 1 and 2 to c0",
              "dl_type=0x8809" in lacp_flows),
             ("h1 reaches h2 over the bond", reached(h1h2)),
             ("c0 takes port 2 out once its LACP stops", bool(out.strip())),
             ("the ping goes on through the cut, most of it answered",
              loss_of(during) < 50 and "icmp_seq=20 " in during),
             ("h1 reaches h2 on one link", reached(after))])
    story("""
the network is left up. Things to try:

the state of the bond and each link:
cloonix cli %s ssh h1 "cat /proc/net/bonding/bond0"

its partner, the system c0 answers LACP for:
cloonix cli %s ssh h1 "ip -d link show bond0"

eth1 back: c0 hears it again, port 2 rejoins
cloonix cli %s ssh h1 "ip link set dev eth1 up"
""" % (NET, NET, NET))


main()
