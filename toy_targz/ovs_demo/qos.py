#!/usr/bin/env python3
r"""qos - Ryu book: QoS.

    ./qos.py [net]     the net defaults to nemo

The QoS chapter of the Ryu book, its per-flow example: rest_qos makes queues
on a port of s1 through OVSDB and writes a flow that sends one UDP flow to
one of them. The port of h1 is capped at 1 Mbit/s, queue 0 at 500 kbit/s,
queue 1 guaranteed 800 kbit/s; UDP to port 5002 of h1 goes to queue 1, the
rest to queue 0. Two UDP flows of iperf3 at 1 Mbit/s each, to the ports
5001 and 5002 of h1, measure what each queue gives. The rates and the rule
are those of the book. The applications are those of the book, ported to
os_ken: rest_qos, qos_simple_switch_13 for the forwarding in table 1, and
rest_conf_switch to tell c0 where the OVSDB of s1 is.
https://book.ryu-sdn.org/en/html/rest_qos.html

    control lan 10.0.0.0/24: c0 10.0.0.1, s1 10.0.0.11; OpenFlow 1.3 on
    tcp 6653, OVSDB of s1 on tcp 6632, REST of c0 on tcp 8080

    c0 ---- ctl ---- s1 ---- lan1 ---- h1 192.168.0.1, iperf3 -s on 5001, 5002
                      |      port 1: linux-htb, max 1 Mbit/s
                      +----- lan2 ---- h2 192.168.0.2, the two clients

  ACT 1  c0 runs rest_qos, qos_simple_switch_13 and rest_conf_switch; s1
         connects and opens its OVSDB on tcp 6632; c0 is given its address.
  ACT 2  the queues on eth1 of s1, in OVSDB: a QoS linux-htb, max-rate 1
         Mbit/s, queue 0 max 500 kbit/s, queue 1 min 800 kbit/s; the rule:
         UDP to 192.168.0.1:5002 set_queue 1.
  ACT 3  h2 sends 1 Mbit/s of UDP to each port of h1 for 10 seconds: 5002,
         in queue 1, gets its 800 kbit/s and more; 5001, in queue 0, stays
         under 500.

Image: ovs_trixie (openvswitch-switch, python3-os-ken, curl, iperf3)
Size:  4 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth0 sniff=on
    cloonix cli nemo sniff s1 eth0 --dump "tcp port 6632"

  The OVSDB transactions of c0 on s1, JSON-RPC: the insert of the QoS row
  and of its two Queue rows, the update of the port.

Important
  The queues are classes of the HTB qdisc of the kernel, sch_htb, which a
  container cannot load: sudo modprobe sch_htb.
"""
import json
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
    attach, controller, flows, opening, ping, proof, reached, rest,
    sdn_switch, until, verdict)

HISTORY = """\
Quality of service on IP came with the Differentiated Services of the IETF,
RFC 2474 in 1998: traffic sorted into classes, each with its share of a
link. On Linux the classes are those of the HTB qdisc of Martin Devera,
2002. Open vSwitch writes them from its OVSDB, which a controller reaches
with the OVSDB protocol of Ben Pfaff, RFC 7047.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager curl iperf3"
HOST_MODULES = ("openvswitch", "sch_htb")

C0, S1, H1, H2 = "c0", "s1", "h1", "h2"
ALL = (C0, S1, H1, H2)
WIRING = {
    C0: [(0, "ctl", "10.0.0.1/24")],
    S1: [(0, "ctl", "10.0.0.11/24"), (1, "lan1", None), (2, "lan2", None)],
    H1: [(0, "lan1", "192.168.0.1/24")],
    H2: [(0, "lan2", "192.168.0.2/24")],
}
GATEWAY = {}
LAYOUT = {C0: (0, -240), "ctl": (0, -120), S1: (0, 0), "lan1": (-170, 90),
          H1: (-320, 170), "lan2": (170, 90), H2: (320, 170)}
ETHS = {(C0, "eth0"): 180, (S1, "eth0"): 0, (S1, "eth1"): 225,
        (S1, "eth2"): 135, (H1, "eth0"): 45, (H2, "eth0"): 315}
CARD = r"""
          c0  os-ken, rest_qos, OVSDB to s1
          |
    h1 -- s1 -- h2     port of h1: max 1 Mbit/s
                       queue 0 max 500 kbit/s, queue 1 min 800 kbit/s
  Per-flow QoS: one UDP flow in the guaranteed queue.
"""
DP = "0000000000000001"
SECONDS = 10


def received(node, port):
    """What the iperf3 server of port received in bit/s over the SECONDS of
    the test, from its 1 s intervals; -1 before its report. Not its end sum:
    the control of iperf3 is TCP, in queue 0 behind the backlog of UDP 5001,
    so the end of the test reaches the server late and stretches that sum."""
    try:
        got = [i["sum"] for i in json.loads(
            ssh(node, "cat /tmp/s%d.json" % port, check=False))["intervals"]]
        got = [g for g in got if g["end"] <= SECONDS + 0.5]
        seconds = sum(g["seconds"] for g in got)
        return 8 * sum(g["bytes"] for g in got) / seconds if seconds else -1
    except (ValueError, KeyError, TypeError):
        return -1


def main():
    opening(*HOST_MODULES)
    sdn_switch(S1, 1)

    step("act 1: c0 runs the three applications; s1 opens its OVSDB")
    controller(C0, "rest_qos", "qos_simple_switch_13", "rest_conf_switch")
    attach([S1])
    ssh(S1, "ovs-vsctl set-manager ptcp:6632")
    rest(C0, "PUT", "/v1.0/conf/switches/%s/ovsdb_addr" % DP,
         '"tcp:10.0.0.11:6632"')
    hold()

    step("act 2: the queues on eth1 of s1, the rule of UDP 5002")
    # c0 reaches the OVSDB of s1 in the background: until then the queues
    # are refused, ovs_bridge is not exists
    said = [""]
    def made():
        said[0] = rest(C0, "POST", "/qos/queue/" + DP,
                       '{"port_name": "eth1", "type": "linux-htb", '
                       '"max_rate": "1000000", "queues": '
                       '[{"max_rate": "500000"}, {"min_rate": "800000"}]}')
        return '"success"' in said[0]
    until(made, 30, 3)
    queue = said[0]
    qrule = rest(C0, "POST", "/qos/rules/" + DP,
                 '{"match": {"nw_dst": "192.168.0.1", "nw_proto": "UDP", '
                 '"tp_dst": "5002"}, "actions": {"queue": "1"}}')
    qos = ssh(S1, "ovs-vsctl list qos", check=False)
    classes = ssh(S1, "tc class show dev eth1", check=False)
    proof("c0, POST qos/queue:", queue)
    proof("s1, the QoS row written by c0:", qos)
    proof("s1, tc class show dev eth1:", classes)
    proof("s1, the flows:", flows(S1, of13=True))
    hold()

    step("act 3: 1 Mbit/s of UDP to each port of h1, 10 seconds")
    h2h1 = ping(H2, "192.168.0.1")
    for port in (5001, 5002):
        ssh(H1, "nohup iperf3 -s -1 -J -p %d >/tmp/s%d.json "
                "2>/tmp/s%d.err </dev/null &" % (port, port, port))
    until(lambda: all(":%d " % p in ssh(H1, "ss -ltn", check=False)
                      for p in (5001, 5002)), 10, 1)
    for port in (5001, 5002):
        ssh(H2, "nohup iperf3 -c 192.168.0.1 -u -b 1M -t %d -p %d "
                ">/dev/null 2>&1 </dev/null &" % (SECONDS, port))
    # the reports wait for the drain of queue 0: up to 1000 frames at 500k
    rate = {}
    def reported():
        for port in (5001, 5002):
            if rate.get(port, -1) < 0:
                rate[port] = received(H1, port)
        return min(rate.values()) >= 0
    until(reported, 60, 3)
    r1, r2 = rate[5001], rate[5002]
    after = flows(S1, of13=True)
    queued = [l for l in after.split("\n") if "set_queue:1" in l]
    proof("h1, received by the iperf3 server of each port:",
          "port 5001, queue 0: %d kbit/s\nport 5002, queue 1: %d kbit/s"
          % (r1 / 1000, r2 / 1000))
    proof("s1, the counters of the classes:",
          ssh(S1, "tc -s class show dev eth1", check=False))
    proof("s1, the flows after the run:", after)

    verdict([("c0 wrote the QoS of eth1 in the OVSDB of s1",
              '"success"' in queue and "linux-htb" in qos and
              'max-rate="1000000"' in qos),
             ("the rule of UDP 5002 is a flow set_queue:1",
              '"success"' in qrule and bool(queued)),
             ("the UDP of port 5002 went through it",
              bool(queued) and "n_packets=0," not in queued[0]),
             ("the kernel has the HTB classes of the queues",
              "htb" in classes and "800Kbit" in classes),
             ("h2 reaches h1", reached(h2h1)),
             ("port 5002, in queue 1, gets 700 kbit/s or more",
              r2 >= 700000),
             ("port 5001, in queue 0, stays under 520 kbit/s",
              0 <= r1 <= 520000),
             ("queue 1 gives more than queue 0", r2 > r1)])
    story("""
the network is left up. Things to try:

the counters of each class of the queues:
cloonix cli %s ssh s1 "tc -s class show dev eth1"

the QoS of the port, as c0 sees it:
cloonix cli %s ssh c0 "curl -s http://127.0.0.1:8080/qos/queue/%s"
""" % (NET, NET, DP))


main()
