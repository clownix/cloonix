#!/usr/bin/env python3
r"""traffic_monitor - Ryu book: Traffic Monitor.

    ./traffic_monitor.py [net]     the net defaults to nemo

The second chapter of the Ryu book: simple_monitor_13, the switching hub
with a thread that asks every switch, each 10 seconds, the statistics of
its flows (OFPFlowStatsRequest) and of its ports (OFPPortStatsRequest), and
prints the replies as two tables. The controller sees the traffic without a
probe on any cable. The application is that of the book, ported to os_ken.
https://book.ryu-sdn.org/en/html/traffic_monitor.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653
    c0 (os-ken, 10.0.0.1) ---- ctl ---- s1 (10.0.0.11)
                                        |  port 1, 2, 3
                                  h1 ---+--- h2 --- h3
                         192.168.0.1  .2  .3, one lan each

  ACT 1  c0 runs simple_monitor_13, s1 connects; the first reports, every
         counter near zero.
  ACT 2  h1 pings h2, then h3; the next report of c0 counts the packets of
         each flow and of each port.
  ACT 3  the counters of c0 are those of the switch: ovs-ofctl dump-ports,
         read on s1 a moment later, says at least as much.

Image: ovs_trixie (openvswitch-switch, python3-os-ken)
Size:  5 containers, 4 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth0 sniff=on
    cloonix cli nemo sniff s1 eth0 --dump "tcp port 6653"

  Every 10 seconds an OFPT_MULTIPART_REQUEST of c0, flow then port, and the
  OFPT_MULTIPART_REPLY of s1 with the counters.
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
from demolib import NET, hold, ssh, step, story
from ovslib import (
    attach, controller, opening, osken_log, ping, proof, reached, sdn_switch,
    until, verdict)

HISTORY = """\
Counting what crosses a network was the work of SNMP, from 1988: a manager
polls the counters of each device. OpenFlow put the counters of every flow
and port of a switch in its own protocol, read by the controller that wrote
the flows. The Ryu book of NTT, 2014, makes of it its second chapter, a
monitor of a dozen lines on top of the switching hub.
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
          c0  os-ken, simple_monitor_13
          |   flow and port statistics, every 10 s
          s1
       /  |  \
     h1   h2   h3
  The controller counts the traffic of the switch.
"""
ROW = r"^0*1\s+%d\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s*$"


def port_rx(text, port):
    """rx-pkts of the last port line of datapath 1 for port, -1 if none."""
    rows = re.findall(ROW % port, text, re.M)
    return int(rows[-1][0]) if rows else -1


def main():
    opening(*HOST_MODULES)
    sdn_switch(S1, 1)

    step("act 1: c0 runs simple_monitor_13, s1 connects")
    controller(C0, "simple_monitor_13")
    attach([S1])
    until(lambda: port_rx(osken_log(C0, "^0+1 "), 1) >= 0, 30, 2)
    proof("c0, the first report:", osken_log(C0))
    hold()

    step("act 2: h1 pings h2 and h3, the next report counts them")
    h1h2 = ping(H1, "192.168.0.2")
    h1h3 = ping(H1, "192.168.0.3")
    until(lambda: port_rx(osken_log(C0, "^0+1 "), 1) >= 10, 30, 2)
    report = osken_log(C0)
    proof("h1 to h2 and to h3:", h1h2 + h1h3)
    proof("c0, the last report:", report)
    hold()

    step("act 3: the same counters, read on the switch")
    mine = port_rx(osken_log(C0, "^0+1 "), 1)
    ports = ssh(S1, "ovs-ofctl -O OpenFlow13 dump-ports br0 1", check=False)
    m = re.search(r"rx pkts=(\d+)", ports)
    theirs = int(m.group(1)) if m else -1
    proof("s1, ovs-ofctl -O OpenFlow13 dump-ports br0 1:", ports)

    verdict([("c0 reports the ports of s1 every 10 seconds", mine >= 0),
             ("h1 reaches h2 and h3", reached(h1h2) and reached(h1h3)),
             ("the report of c0 counts the 10 pings of h1 on port 1",
              mine >= 10),
             ("c0 reports flows, in-port and eth-dst",
              "in-port" in report and "eth-dst" in report),
             ("the switch counts at least what c0 reported",
              theirs >= mine >= 10)])
    story("""
the network is left up. Things to try:

the reports, as they come:
cloonix cli %s ssh c0 "tail -f /var/log/osken.log"

a flood that the counters show at the next report:
cloonix cli %s ssh h1 "ping -f -c 2000 192.168.0.3"
""" % (NET, NET))


main()
