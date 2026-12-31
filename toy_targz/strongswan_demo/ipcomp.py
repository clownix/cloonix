#!/usr/bin/env python3
r"""ipcomp - IPComp.

    ./ipcomp.py [net]     the net defaults to nemo

The IPComp page of strongSwan: with ipcomp = yes in the CHILD_SA of the
Site-to-Site Case, the peers negotiate IP payload compression, RFC 3173,
with DEFLATE, the one algorithm strongSwan supports: the kernel compresses
each packet, then encrypts it. Below a threshold, 90 bytes for deflate, it
does not compress and sends the packet through an IPIP state it creates
beside the IPComp states. winnetou, the CA, certifies moon and sun.
https://docs.strongswan.org/docs/latest/features/ipcomp.html

    alice -- lan1 -- moon -- lan0 -- sun -- lan2 -- bob
    10.1.0.10   10.1.0.1        IPComp    10.2.0.1    10.2.0.10
                                  |
                     winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon and sun.
  ACT 2  the tunnel with ipcomp = yes: ip xfrm state shows the ESP states,
         and the IPComp ones, comp deflate, and the IPIP ones, proto 4.
  ACT 3  alice pings bob with 1200 bytes of zeros: on lan0 every ESP packet
         is under 400 bytes, the ping inside compressed before encryption.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "ip proto 50 and less 400"

  A ping of 1228 bytes on lan1, the same as one ESP packet of about 150
  bytes on lan0.

Important
  IPComp needs the modules ipcomp, xfrm4_tunnel and deflate on the host,
  which a container cannot load: sudo modprobe -a ipcomp xfrm4_tunnel
  deflate, once per boot.
"""
import os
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
    opening, proof, reached, verdict, wait_child)

HISTORY = """\
IPComp, the IP Payload Compression Protocol of RFC 2393, 1998, rewritten as
RFC 3173 in 2001 by Abraham Shacham, Bob Monsour, Roy Pereira and Matt
Thomas, compresses a packet before IPsec encrypts it, since encrypted data
no longer compresses. RFC 2394 gave it DEFLATE, the algorithm of zip and
gzip.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"
HOST_MODULES = ("ipcomp", "xfrm4_tunnel", "deflate")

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
    alice -- moon ==== sun -- bob
             deflate, then ESP
  Packets compressed before they are encrypted.
"""

CONF = """\
connections {
  net-net {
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
        local_ts  = LOCAL
        remote_ts = REMOTE
        ipcomp = yes
        start_action = trap
      }
    }
  }
}
"""


def conf(me, other, peer, local, remote):
    return CONF.replace("PEER", peer).replace("ME", me).replace(
        "OTHER", other).replace("LOCAL", local).replace("REMOTE", remote)


def main():
    opening(*HOST_MODULES)
    hosts()
    forwarding(MOON)
    forwarding(SUN)

    step("act 1: winnetou, the CA, certifies moon and sun")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("sun", "sun.strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(SUN, ["sun"])
    hold()

    step("act 2: the tunnel with ipcomp = yes, its states in the kernel")
    charon_start(MOON, conf("moon", "sun", "192.168.0.2", "10.1.0.0/16",
                            "10.2.0.0/16"))
    charon_start(SUN, conf("sun", "moon", "192.168.0.1", "10.2.0.0/16",
                           "10.1.0.0/16"))
    ssh(ALICE, "ping -c 2 -W 1 10.2.0.10 >/dev/null; true")
    ok_up = wait_child(MOON, "net-net", 30)
    states = ssh(MOON, "ip xfrm state", check=False)
    ok_comp = "proto comp" in states and "comp deflate" in states
    proof("moon, ip xfrm state:", states)
    hold()

    step("act 3: 1200 bytes of zeros, compressed then encrypted")
    (small, big), out = counts(
        [(MOON, 0, "ip proto 50 and less 400"),
         (MOON, 0, "ip proto 50 and greater 1000")],
        lambda: ssh(ALICE, "ping -c 5 -W 1 -s 1200 -p 00 10.2.0.10",
                    check=False))
    proof("alice to bob, 1228 bytes per ping: on lan0 %d ESP under 400 bytes,"
          " %d above 1000" % (small, big), out or "")

    verdict([("the tunnel comes up with IPComp", ok_up),
             ("the kernel holds the IPComp states, deflate", ok_comp),
             ("alice reaches bob with 1200 bytes", reached(out or "")),
             ("the ESP packets are under 400 bytes", small >= 5),
             ("none above 1000 bytes", big == 0)])
    story("""
the network is left up. Things to try:

the counters of each state, IPComp and IPIP:
cloonix cli %s ssh moon "ip -s xfrm state"

a default ping, under the threshold, through the IPIP state:
cloonix cli %s ssh alice "ping -c 3 10.2.0.10"
""" % (NET, NET))


main()
