#!/usr/bin/env python3
r"""firewall - Ryu book: Firewall.

    ./firewall.py [net]     the net defaults to nemo

The Firewall chapter of the Ryu book, its single tenant example: rest_firewall
turns s1 into a firewall driven over a REST API of c0. Enabled, it lets
nothing through; each rule, an allow or a deny with a priority, becomes a
flow of s1. The rules are those of the book, the addresses of its hosts
changed for 192.168.0.1 to .3. The application is that of the book, ported
to os_ken.
https://book.ryu-sdn.org/en/html/rest_firewall.html

    control lan 10.0.0.0/24, OpenFlow 1.3 on tcp 6653, REST on tcp 8080
    c0 (os-ken, 10.0.0.1) ---- ctl ---- s1 (10.0.0.11)
                                        |  port 1, 2, 3
                                  h1 ---+--- h2 --- h3
                         192.168.0.1  .2  .3, one lan each

  ACT 1  c0 runs rest_firewall, s1 connects; PUT module/enable: the
         firewall runs, no rule, h1 does not reach h2.
  ACT 2  two rules allow ICMP between h1 and h2: h1 pings h2; h1 does not
         reach h3, no rule for it.
  ACT 3  every IPv4 packet allowed between h2 and h3, then ICMP denied
         between them with priority 10: h2 does not ping h3, h2 opens a TCP
         connection to h3. GET rules lists the six rules.

Image: ovs_trixie (openvswitch-switch, python3-os-ken, curl, netcat-openbsd)
Size:  5 containers, 4 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s1 eth0 sniff=on
    cloonix cli nemo sniff s1 eth0 --dump "tcp port 6653"

  Each POST of a rule is an OFPT_FLOW_MOD of c0 to s1: the match of the
  rule, its priority, and actions output NORMAL for an allow, none for a
  deny.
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
    attach, controller, flows, opening, ping, proof, reached, rest,
    sdn_switch, until, verdict)

HISTORY = """\
The packet filter came with the first firewalls, at DEC in 1988 and in the
work of Jeffrey Mogul; a rule says which packets pass, by their addresses,
protocol and ports, the first rule that matches decides. With OpenFlow a
rule is a flow and its priority, and the firewall is an application of the
controller: the Ryu book gives it a REST API to add and remove rules.
"""

ROOTFS_CHOICES = ("ovs_trixie",)
TOOL = "ovs-vsctl ovs-ofctl osken-manager curl nc"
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
          c0  os-ken, rest_firewall, REST on 8080
          |
          s1  a rule is a flow
       /  |  \
     h1   h2   h3
  A firewall written as a controller application.
"""
DP = "0000000000000001"


def rule(body):
    return rest(C0, "POST", "/firewall/rules/" + DP, body)


def main():
    opening(*HOST_MODULES)
    sdn_switch(S1, 1)

    step("act 1: c0 runs rest_firewall, the firewall enabled, no rule")
    controller(C0, "rest_firewall")
    attach([S1])
    before = rest(C0, "GET", "/firewall/module/status")
    enabled = rest(C0, "PUT", "/firewall/module/enable/" + DP)
    shut = ping(H1, "192.168.0.2", 3)
    proof("c0, module/status, then module/enable:", before + "\n" + enabled)
    proof("h1 to h2, no rule:", shut)
    hold()

    step("act 2: ICMP allowed between h1 and h2")
    rule('{"nw_src": "192.168.0.1/32", "nw_dst": "192.168.0.2/32", '
         '"nw_proto": "ICMP"}')
    rule('{"nw_src": "192.168.0.2/32", "nw_dst": "192.168.0.1/32", '
         '"nw_proto": "ICMP"}')
    h1h2 = ping(H1, "192.168.0.2")
    h1h3 = ping(H1, "192.168.0.3", 3)
    proof("h1 to h2:", h1h2)
    proof("h1 to h3, no rule:", h1h3)
    hold()

    step("act 3: IPv4 allowed between h2 and h3, ICMP denied, priority 10")
    rule('{"nw_src": "192.168.0.2/32", "nw_dst": "192.168.0.3/32"}')
    rule('{"nw_src": "192.168.0.3/32", "nw_dst": "192.168.0.2/32"}')
    rule('{"nw_src": "192.168.0.2/32", "nw_dst": "192.168.0.3/32", '
         '"nw_proto": "ICMP", "actions": "DENY", "priority": "10"}')
    rule('{"nw_src": "192.168.0.3/32", "nw_dst": "192.168.0.2/32", '
         '"nw_proto": "ICMP", "actions": "DENY", "priority": "10"}')
    h2h3 = ping(H2, "192.168.0.3", 3)
    ssh(H3, "nohup nc -l 80 >/tmp/got </dev/null 2>&1 &")
    until(lambda: ":80 " in ssh(H3, "ss -ltn", check=False), 10, 1)
    ssh(H2, "echo GET / | nc -N -w 3 192.168.0.3 80", check=False)
    got = ssh(H3, "cat /tmp/got", check=False)
    rules = rest(C0, "GET", "/firewall/rules/" + DP)
    proof("h2 to h3, ICMP denied:", h2h3)
    proof("h3 received over TCP 80:", got or "nothing")
    proof("c0, GET rules:", rules)
    proof("s1, the flows of the rules:", flows(S1, of13=True))

    verdict([("the firewall runs on s1", "firewall running" in enabled),
             ("with no rule, h1 does not reach h2", not reached(shut)),
             ("ICMP allowed: h1 reaches h2", reached(h1h2)),
             ("no rule for h3: h1 does not reach it", not reached(h1h3)),
             ("the deny of priority 10 stops the ping of h2 to h3",
              not reached(h2h3)),
             ("the rule of priority 1 lets TCP from h2 to h3", "GET /" in got),
             ("GET rules lists the six rules", rules.count('"rule_id"') == 6)])
    story("""
the network is left up. Things to try:

delete the two deny rules, 5 and 6, and h2 pings h3 again:
cloonix cli %s ssh c0 "curl -s -X DELETE -d '{\\"rule_id\\": \\"5\\"}' http://127.0.0.1:8080/firewall/rules/%s"
cloonix cli %s ssh c0 "curl -s -X DELETE -d '{\\"rule_id\\": \\"6\\"}' http://127.0.0.1:8080/firewall/rules/%s"

the packets the firewall blocks, in the log of c0:
cloonix cli %s ssh c0 "curl -s -X PUT http://127.0.0.1:8080/firewall/log/enable/%s"
""" % (NET, DP, NET, DP, NET, DP))


main()
