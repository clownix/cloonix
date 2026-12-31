#!/usr/bin/env python3
r"""route_based - Route-based VPN.

    ./route_based.py [net]     the net defaults to nemo

The Route-based VPN page of strongSwan, with XFRM interfaces: the CHILD_SA
of moon and sun covers 0.0.0.0/0 on both sides, with the interface ID 42
(if_id_in, if_id_out), and its policies match only what the routing table
sends into ipsec0, the XFRM interface with that ID; charon installs no
route (install_routes = no). The routes decide what is encrypted, as on a
router. winnetou, the CA, certifies moon and sun.
https://docs.strongswan.org/docs/latest/features/routeBasedVpn.html

    alice -- lan1 -- moon [ipsec0] -- lan0 -- [ipsec0] sun -- lan2 -- bob
    10.1.0.10   10.1.0.1       if_id 42       if_id 42  10.2.0.1   10.2.0.10
                                  |
                     winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon and sun; each makes ipsec0, if_id 42.
  ACT 2  moon starts the tunnel, 0.0.0.0/0 both ways: it is up, and alice
         still cannot reach bob, moon has no route to 10.2.0.0/16.
  ACT 3  a route to the far subnet through ipsec0 on each gateway: alice
         reaches bob, the counters of ipsec0 move, ESP on lan0.
  ACT 4  the route of moon removed: bob unreachable again, the SA up.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "ip proto 50"

  The ESP of ACT 3 only: before the routes and after the removal, no packet
  enters ipsec0, and nothing is encrypted.

Important
  An XFRM interface needs the module xfrm_interface on the host, which a
  container cannot load: sudo modprobe xfrm_interface, once per boot.
"""
import os
import re
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, swanlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, counts, forwarding, hosts,
    opening, ping, proof, reached, sas, verdict, wait_child)

HISTORY = """\
Linux 4.19, in 2018, added XFRM interfaces, written at Google for Android:
a device per interface ID that IPsec policies and SAs carry, so routes,
firewalls and routing daemons treat a tunnel as a link. strongSwan supports
them since 5.8.0; they replace the VTI devices of 2012, which used marks.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"
HOST_MODULES = ("xfrm_interface",)

ALICE, MOON, SUN, BOB, WINNETOU = "alice", "moon", "sun", "bob", "winnetou"
ALL = (ALICE, MOON, SUN, BOB, WINNETOU)
WIRING = {
    ALICE: [(0, "lan1", "10.1.0.10/16")],
    MOON: [(0, "lan0", "192.168.0.1/24"), (1, "lan1", "10.1.0.1/16")],
    SUN: [(0, "lan0", "192.168.0.2/24"), (1, "lan2", "10.2.0.1/16")],
    BOB: [(0, "lan2", "10.2.0.10/16")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {ALICE: "10.1.0.1", BOB: "10.2.0.1"}
LAYOUT = {ALICE: (-510, 0), "lan1": (-340, 0), MOON: (-170, 0), "lan0": (0, 0),
          SUN: (170, 0), "lan2": (340, 0), BOB: (510, 0), WINNETOU: (0, 180)}
ETHS = {(ALICE, "eth0"): 90, (MOON, "eth1"): 270, (MOON, "eth0"): 90,
        (SUN, "eth0"): 270, (SUN, "eth1"): 90, (BOB, "eth0"): 270,
        (WINNETOU, "eth0"): 0}
CARD = r"""
    alice -- moon [ipsec0] ======= [ipsec0] sun -- bob
              ip route add 10.2.0.0/16 dev ipsec0
  The routes, not the policies, decide what is encrypted.
"""

CONF = """\
connections {
  gw-gw {
    remote_addrs = PEER
    local {
      auth = pubkey
      certs = MECert.pem
    }
    remote {
      auth = pubkey
      id = "C=CH, O=strongSwan, CN=OTHER.strongswan.org"
    }
    children {
      net-net {
        local_ts  = 0.0.0.0/0
        remote_ts = 0.0.0.0/0
        if_id_in = 42
        if_id_out = 42
START      }
    }
  }
}
"""
EXTRA = "  install_routes = no\n"


def conf(me, other, peer, start):
    return CONF.replace("PEER", peer).replace("ME", me).replace(
        "OTHER", other).replace("START", "        start_action = start\n"
                                if start else "")


def tx_packets(node):
    """The TX packets of ipsec0, from ip -s link."""
    out = ssh(node, "ip -s link show ipsec0", check=False).split("\n")
    for i, line in enumerate(out):
        if line.strip().startswith("TX:") and i + 1 < len(out):
            nums = re.findall(r"\d+", out[i + 1])
            return int(nums[1]) if len(nums) > 1 else -1
    return -1


def main():
    opening(*HOST_MODULES)
    hosts()
    forwarding(MOON)
    forwarding(SUN)

    step("act 1: winnetou certifies moon and sun; each makes ipsec0, if_id 42")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("sun", "sun.strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(SUN, ["sun"])
    for gw in (MOON, SUN):
        ssh(gw, "ip link add ipsec0 type xfrm dev eth0 if_id 42")
        ssh(gw, "ip link set dev ipsec0 up")
    link = ssh(MOON, "ip -d link show ipsec0", check=False)
    ok_if = "xfrm" in link and "if_id 0x2a" in link
    proof("moon, ip -d link show ipsec0:", link)
    hold()

    step("act 2: the tunnel is up, no route sends anything into it")
    charon_start(SUN, conf("sun", "moon", "192.168.0.1", False), EXTRA)
    charon_start(MOON, conf("moon", "sun", "192.168.0.2", True), EXTRA)
    ok_up = wait_child(MOON, "net-net", 30)
    no_route = ping(ALICE, "10.2.0.10", 3)
    proof("moon, swanctl --list-sas, 0.0.0.0/0 both ways:", sas(MOON))
    proof("alice to bob, no route into ipsec0:", no_route)
    hold()

    step("act 3: a route through ipsec0 on each gateway")
    ssh(MOON, "ip route add 10.2.0.0/16 dev ipsec0")
    ssh(SUN, "ip route add 10.1.0.0/16 dev ipsec0")
    tx0 = tx_packets(MOON)
    (esp,), out = counts([(MOON, 0, "ip proto 50")],
                         lambda: ping(ALICE, "10.2.0.10"))
    tx1 = tx_packets(MOON)
    proof("alice to bob, %d ESP on lan0, ipsec0 of moon sent %d packets"
          % (esp, tx1 - tx0), out or "")
    hold()

    step("act 4: the route of moon removed, the SA still up")
    ssh(MOON, "ip route del 10.2.0.0/16 dev ipsec0")
    gone = ping(ALICE, "10.2.0.10", 3)
    still = wait_child(MOON, "net-net", 2)
    proof("alice to bob, the route gone:", gone)

    verdict([("moon has ipsec0, an XFRM interface with ID 42", ok_if),
             ("the tunnel of 0.0.0.0/0 comes up", ok_up),
             ("with no route into ipsec0, alice cannot reach bob",
              not reached(no_route)),
             ("with the routes, alice reaches bob", reached(out or "")),
             ("the packets go through ipsec0", tx1 - tx0 >= 5),
             ("ESP on lan0", esp > 0),
             ("the route removed, bob is unreachable", not reached(gone)),
             ("and the SA is still installed", still)])
    story("""
the network is left up. Things to try:

the policies, each with its if_id:
cloonix cli %s ssh moon "ip xfrm policy"

the route back, then the traffic seen inside the tunnel interface:
cloonix cli %s ssh moon "ip route add 10.2.0.0/16 dev ipsec0; ip -s link show ipsec0"
""" % (NET, NET))


main()
