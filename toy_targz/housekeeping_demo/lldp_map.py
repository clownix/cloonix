#!/usr/bin/env python3
r"""lldp_map - LLDP draws the cabling plan of a network nobody documented.

    ./lldp_map.py [net]     the net defaults to nemo

Every box running LLDP, IEEE 802.1AB, sends on each of its ports a frame to
01:80:c2:00:00:0e that no bridge forwards: its name, the name of the port,
its management address, its capabilities. Each neighbour keeps what it
heard, for the time-to-live the frame gave. Read the tables of every box
and the cabling plan comes out, cable by cable: this is how a network
management system draws its map. Three switches, linux bridges, and four
hosts, all running lldpd; the demo rebuilds the plan from LLDP alone and
compares it with the cabling it made.
https://lldpd.github.io

    h1 --+                            +-- h3
         s1 eth0 ---- s2 ---- eth0 s3
    h2 --+    10.0.0.11  10.0.0.12  10.0.0.13 +-- h4
    hosts 10.0.0.1 to .4, one network across the three bridges

  ACT 1  the switches bridge their ports; h1 pings h4 across the three.
  ACT 2  lldpd on the seven machines, a frame every 2 s, the port id the
         name of the interface.
  ACT 3  lldpcli -f json0 show neighbors on each: 12 ends of 6 cables,
         each cable seen from both ends, the plan of the demo found again.
  ACT 4  what the switches announce: their management address on br0,
         the capability Bridge.

Image: housekeeping_trixie (lldpd)
Size:  7 containers, 6 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf s2 eth0 sniff=on
    cloonix cli nemo sniff s2 eth0 --dump "not ip and not ip6 and not arp"

  An LLDPDU, ethertype 0x88cc: chassis id, port id, time to live, then
  the system name, the port description, the capabilities, the
  management address, each a TLV. Its webshark: lldp.tlv.system.name.

Important
  The bridges of the switches are linux bridges, the module bridge of the
  host: sudo modprobe bridge. lldpd drops its privileges to the user
  _lldpd: with the single uid mapping of a toy it cannot, see setup.sh.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, hklib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, in_parallel, needs_subuid, ssh, step, story
from hklib import (
    lldpd_up, need_module, neighbours, opening, ping, proof, until, verdict)

HISTORY = """\
LLDP was standardised by the IEEE as 802.1AB in 2005, from the proprietary
discovery protocols before it, CDP of Cisco first among them. lldpd, written
by Vincent Bernat from 2008, speaks LLDP and also CDP, EDP, FDP and SONMP on
Linux and the BSDs; it runs in many switches and routers built on Linux.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "lldpd lldpcli"
HOST_MODULES = ("bridge",)

S1, S2, S3 = "s1", "s2", "s3"
H1, H2, H3, H4 = "h1", "h2", "h3", "h4"
SWITCHES = (S1, S2, S3)
ALL = (S1, S2, S3, H1, H2, H3, H4)
WIRING = {
    S1: [(0, "c12", None), (1, "c1a", None), (2, "c1b", None)],
    S2: [(0, "c12", None), (1, "c23", None)],
    S3: [(0, "c23", None), (1, "c3a", None), (2, "c3b", None)],
    H1: [(0, "c1a", "10.0.0.1/24")],
    H2: [(0, "c1b", "10.0.0.2/24")],
    H3: [(0, "c3a", "10.0.0.3/24")],
    H4: [(0, "c3b", "10.0.0.4/24")],
}
GATEWAY = {}
MGMT = {S1: "10.0.0.11/24", S2: "10.0.0.12/24", S3: "10.0.0.13/24"}
LAYOUT = {S1: (-260, 120), "c12": (-130, 120), S2: (0, 120),
          "c23": (130, 120), S3: (260, 120),
          "c1a": (-390, 30), H1: (-520, 30), "c1b": (-390, 210),
          H2: (-520, 210), "c3a": (390, 30), H3: (520, 30),
          "c3b": (390, 210), H4: (520, 210)}
ETHS = {(S1, "eth0"): 90, (S1, "eth1"): 300, (S1, "eth2"): 240,
        (S2, "eth0"): 270, (S2, "eth1"): 90,
        (S3, "eth0"): 270, (S3, "eth1"): 60, (S3, "eth2"): 120,
        (H1, "eth0"): 90, (H2, "eth0"): 90, (H3, "eth0"): 270,
        (H4, "eth0"): 270}
CARD = r"""
    h1, h2 -- s1 ---- s2 ---- s3 -- h3, h4
  The cabling plan rebuilt from the LLDP tables of the seven machines.
"""


def plan():
    """The cables of WIRING: each lan joins exactly two ends."""
    ends = {}
    for node, ifs in WIRING.items():
        for num, lan, _addr in ifs:
            ends.setdefault(lan, []).append((node, "eth%d" % num))
    return set(frozenset(e) for e in ends.values())


def bridge(node):
    ports = " ".join("eth%d" % num for num, _l, _a in WIRING[node])
    ssh(node, "ip link add br0 type bridge && "
              "for p in %s; do ip link set $p master br0; done && "
              "ip addr add %s dev br0 && ip link set br0 up" % (ports,
                                                               MGMT[node]))


def main():
    opening()
    needs_subuid()
    need_module(S1, "ip link add brtest type bridge && ip link del brtest",
                "bridge")

    step("act 1: the switches bridge their ports")
    in_parallel(bridge, list(SWITCHES), "bridge")
    ok_ping = until(lambda: " 0% packet loss" in ping(H1, "10.0.0.4", 2),
                    20, 1)
    proof("h1, ping 10.0.0.4 across s1, s2 and s3:",
          "\n".join(l for l in ping(H1, "10.0.0.4").split("\n")
                    if "packet loss" in l))
    hold()

    step("act 2: lldpd on the seven machines")
    in_parallel(lldpd_up, list(ALL), "lldpd")
    proof("s1, lldpcli show interfaces ports eth0, what it sends there:",
          ssh(S1, "lldpcli show interfaces ports eth0", check=False))
    hold()

    step("act 3: the tables of the seven, read as one map")
    want = plan()
    links = 2 * len(want)
    until(lambda: sum(len(neighbours(n)) for n in ALL) >= links, 30, 2)
    tables = dict((n, neighbours(n)) for n in ALL)
    seen = []
    for node, rows in tables.items():
        for local, name, port, _ip, _caps, _via in rows:
            seen.append(frozenset({(node, local), (name, port)}))
    found = set(seen)
    proof("each cable, as LLDP saw it:", "\n".join(sorted(
        "%-12s ---- %s" % tuple("%s %s" % e for e in sorted(c))
        for c in found)))
    proof("s2, lldpcli show neighbors summary:",
          ssh(S2, "lldpcli show neighbors summary", check=False))
    hold()

    step("act 4: what the switches announce")
    from_h1 = neighbours(H1)
    s1_row = [r for r in from_h1 if r[1] == S1]
    proof("h1 hears about s1:", "\n".join(
        "chassis %s, port %s, management %s, capabilities on: %s"
        % (r[1], r[2], r[3], ", ".join(r[4]) or "none") for r in s1_row))
    hold()

    verdict([("h1 reaches h4 across the bridges", ok_ping),
             ("every cable of the plan is seen", found == want),
             ("each one from both of its ends",
              all(seen.count(c) == 2 for c in want)),
             ("no cable LLDP made up", not (found - want)),
             ("s1 announces 10.0.0.11, its address on br0",
              bool(s1_row) and s1_row[0][3] == "10.0.0.11")])
    story("""
the network is left up. Things to try:

the whole of what s2 knows of its neighbours
cloonix cli %s ssh s2 "lldpcli show neighbors details"
a description of a port, announced at the next frame
cloonix cli %s ssh s1 "lldpcli configure ports eth1 lldp portdescription to-h1"
cloonix cli %s ssh h1 "lldpcli show neighbors"
""" % (NET, NET, NET))


main()
