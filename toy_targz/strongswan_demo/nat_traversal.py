#!/usr/bin/env python3
r"""nat_traversal - NAT Traversal.

    ./nat_traversal.py [net]     the net defaults to nemo

The NAT Traversal page of strongSwan, on the network of its nat-rw test
scenario: alice and venus, behind moon, a home router that masquerades
moon-net, connect as roadwarriors to the gateway sun. ESP, IP protocol 50,
has no ports a NAT can map; the two peers find the NAT with the
NAT_DETECTION payloads of IKE_SA_INIT, float to UDP 4500 and put every ESP
packet in UDP, RFC 3948, so moon maps the two tunnels like any two UDP
flows. winnetou, the CA, certifies sun, alice and venus.
https://docs.strongswan.org/docs/latest/features/natTraversal.html

    alice (10.1.0.10) --+
                        +- lan1 - moon (NAT) - lan0 - sun - lan2 - bob
    venus (10.1.0.20) --+   10.1.0.1  192.168.0.1  .2  10.2.0.1   10.2.0.10
                                                |
                                   winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies sun, alice and venus.
  ACT 2  moon masquerades 10.1.0.0/16 behind 192.168.0.1 with nftables;
         alice and venus connect: sun sees two roadwarriors at the same
         address, 192.168.0.1, on two ports, their CHILD_SAs in UDP.
  ACT 3  alice and venus ping bob: lan0 carries ESP in UDP 4500 and not one
         packet of IP protocol 50.

Image: strongswan_trixie (strongswan, nftables)
Size:  6 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf sun eth0 sniff=on
    cloonix cli nemo sniff sun eth0 --dump "udp port 4500"

  The ESP of alice in UDP: 8 bytes of UDP header, then the SPI, where an
  IKE message on the same port starts with four zero bytes, the non-ESP
  marker.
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
from demolib import NET, hold, in_parallel, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, counts, forwarding, hosts,
    ike_count, masquerade, opening, ping, proof, reached, sas, until, verdict)

HISTORY = """\
NAT made IPsec fail at home routers from the late 1990s: ESP carries no
port, and AH signs the very addresses a NAT rewrites. RFC 3947 and RFC
3948, of 2005, gave IKE its NAT detection and ESP its UDP encapsulation on
port 4500; IKEv2 has them in its core, RFC 7296 section 2.23.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl nft"

ALICE, VENUS, MOON, SUN, BOB, WINNETOU = ("alice", "venus", "moon", "sun",
                                          "bob", "winnetou")
ALL = (ALICE, VENUS, MOON, SUN, BOB, WINNETOU)
WIRING = {
    ALICE: [(0, "lan1", "10.1.0.10/16")],
    VENUS: [(0, "lan1", "10.1.0.20/16")],
    MOON: [(0, "lan0", "192.168.0.1/24"), (1, "lan1", "10.1.0.1/16")],
    SUN: [(0, "lan0", "192.168.0.2/24"), (1, "lan2", "10.2.0.1/16")],
    BOB: [(0, "lan2", "10.2.0.10/16")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {ALICE: "10.1.0.1", VENUS: "10.1.0.1", BOB: "10.2.0.1"}
LAYOUT = {ALICE: (-510, -90), VENUS: (-510, 90), "lan1": (-340, 0),
          MOON: (-170, 0), "lan0": (0, 0), SUN: (170, 0), "lan2": (340, 0),
          BOB: (510, 0), WINNETOU: (0, 180)}
ETHS = {(ALICE, "eth0"): 118, (VENUS, "eth0"): 62, (MOON, "eth1"): 270,
        (MOON, "eth0"): 90, (SUN, "eth0"): 270, (SUN, "eth1"): 90,
        (BOB, "eth0"): 270, (WINNETOU, "eth0"): 0}
CARD = r"""
    alice --+
            +-- moon (NAT) ==== sun -- bob
    venus --+   192.168.0.1   ESP in UDP 4500
  Two roadwarriors behind one NAT, their ESP carried in UDP.
"""

SUN_CONF = """\
connections {
  rw {
    local {
      auth = pubkey
      certs = sunCert.pem
      id = sun.strongswan.org
    }
    remote {
      auth = pubkey
    }
    children {
      rw {
        local_ts  = 10.2.0.0/16
        remote_ts = 10.1.0.0/16
      }
    }
  }
}
"""
HOME_CONF = """\
connections {
  home {
    remote_addrs = sun.strongswan.org
    local {
      auth = pubkey
      certs = WHOCert.pem
      id = WHO@strongswan.org
    }
    remote {
      auth = pubkey
      id = sun.strongswan.org
    }
    children {
      home {
        remote_ts  = 10.2.0.0/16
        start_action = start
      }
    }
  }
}
"""


def main():
    opening()
    hosts()
    forwarding(MOON)
    forwarding(SUN)

    step("act 1: winnetou, the CA, certifies sun, alice and venus")
    ca_make()
    cert_make("sun", "sun.strongswan.org", "01")
    cert_make("alice", "alice@strongswan.org", "02")
    cert_make("venus", "venus@strongswan.org", "03")
    cert_give(SUN, ["sun"])
    cert_give(ALICE, ["alice"])
    cert_give(VENUS, ["venus"])
    hold()

    step("act 2: moon masquerades moon-net, alice and venus connect to sun")
    masquerade(MOON, "eth0", "10.1.0.0/16")
    charon_start(SUN, SUN_CONF)
    in_parallel(lambda who: charon_start(who, HOME_CONF.replace("WHO", who)),
                [ALICE, VENUS], "charon_start")
    ok_two = until(lambda: ike_count(sas(SUN), "rw") == 2, 30, 1)
    listed = sas(SUN)
    ports = re.findall(r"remote '\S+' @ 192\.168\.0\.1\[(\d+)\]", listed)
    ok_ports = len(ports) == 2 and ports[0] != ports[1]
    ok_udp = listed.count("TUNNEL-in-UDP") == 2
    proof("sun, swanctl --list-sas, two roadwarriors at 192.168.0.1:", listed)
    hold()

    step("act 3: alice and venus ping bob, ESP in UDP on lan0")
    (udp, esp), out_a = counts([(SUN, 0, "udp port 4500"),
                                (SUN, 0, "ip proto 50")],
                               lambda: ping(ALICE, "10.2.0.10"))
    out_v = ping(VENUS, "10.2.0.10")
    proof("alice to bob: on lan0, %d packets in UDP 4500, %d of protocol 50"
          % (udp, esp), out_a or "")
    proof("venus to bob:", out_v)

    verdict([("sun holds two instances of rw", ok_two),
             ("both are seen at 192.168.0.1, on two ports", ok_ports),
             ("their CHILD_SAs are encapsulated in UDP", ok_udp),
             ("alice reaches bob", reached(out_a or "")),
             ("venus reaches bob", reached(out_v)),
             ("lan0 carries ESP in UDP 4500", udp > 0),
             ("and no packet of IP protocol 50", esp == 0)])
    story("""
the network is left up. Things to try:

the two mappings of moon, conntrack of the masquerade:
cloonix cli %s ssh moon "cat /proc/net/nf_conntrack"

the NAT detection, as charon logged it:
cloonix cli %s ssh alice "grep -i nat /var/log/charon.log"
""" % (NET, NET))


main()
