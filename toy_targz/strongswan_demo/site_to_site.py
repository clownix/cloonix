#!/usr/bin/env python3
r"""site_to_site - Site-to-Site Case.

    ./site_to_site.py [net]     the net defaults to nemo

The first case of the Configuration Quickstart of strongSwan: the gateways
moon and sun join their subnets, moon-net and sun-net, through a tunnel set
up between them, each one authenticated by its certificate, the tunnel
started by the first packet that needs it (start_action = trap). The two
swanctl.conf are those of the page; winnetou, the CA of the strongSwan test
environment, issues the two certificates.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 -- sun -- lan2 -- bob
    10.1.0.10   10.1.0.1  .1  |   .2  10.2.0.1     10.2.0.10
                              |
                 winnetou (192.168.0.150), the CA

  ACT 1  winnetou makes the CA, then a key, a request and a certificate for
         moon and for sun; each gateway gets its own and the CA certificate.
  ACT 2  charon-systemd on moon and sun, swanctl --load-all: the connection
         net-net is loaded and its trap policy installed; no SA yet.
  ACT 3  alice pings bob: the first packet makes moon start IKE, the tunnel
         comes up and the pings cross it: ESP only on lan0, ICMP on lan1.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "ip proto 50"

  The ESP of the tunnel, IP protocol 50, between 192.168.0.1 and
  192.168.0.2: the ping of alice travels inside, and the addresses of alice
  and bob appear nowhere on lan0.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, swanlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, counts, forwarding, hosts,
    ike_count, opening, ping, pki_print, proof, reached, sas, swanctl,
    verdict, wait_child)

HISTORY = """\
IPsec was specified by the IETF from 1995, RFC 1825 to 1829, and rewritten
as the architecture of RFC 4301 in 2005; its key exchange, IKEv2, came in
RFC 4306 the same year and is RFC 7296 since 2014. strongSwan descends from
FreeS/WAN, the linux IPsec of the project John Gilmore founded in 1996:
Andreas Steffen of the University of Applied Sciences Rapperswil started it
in 2005, and its IKEv2 daemon, charon, was written there by Jan Hutter and
Martin Willi.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"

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
    alice -- moon ====== sun -- bob
    10.1.0.0/16   lan0   10.2.0.0/16
  Two gateways join two subnets; the first packet brings the tunnel up.
"""

MOON_CONF = """\
connections {
  net-net {
    remote_addrs = 192.168.0.2
    local {
      auth = pubkey
      certs = moonCert.pem
    }
    remote {
      auth = pubkey
      id = "C=CH, O=strongSwan, CN=sun.strongswan.org"
    }
    children {
      net-net {
        local_ts  = 10.1.0.0/16
        remote_ts = 10.2.0.0/16
        start_action = trap
      }
    }
  }
}
"""
SUN_CONF = """\
connections {
  net-net {
    remote_addrs = 192.168.0.1
    local {
      auth = pubkey
      certs = sunCert.pem
    }
    remote {
      auth = pubkey
      id = "C=CH, O=strongSwan, CN=moon.strongswan.org"
    }
    children {
      net-net {
        local_ts  = 10.2.0.0/16
        remote_ts = 10.1.0.0/16
        start_action = trap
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

    step("act 1: winnetou, the CA, certifies moon and sun")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("sun", "sun.strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(SUN, ["sun"])
    printed = pki_print("moonCert.pem")
    ok_cert = "strongSwan Root CA" in printed and "moon.strongswan.org" in printed
    proof("winnetou, pki --print of the certificate of moon:", printed)
    hold()

    step("act 2: charon on moon and sun, net-net loaded, its trap installed")
    loaded = charon_start(MOON, MOON_CONF)
    charon_start(SUN, SUN_CONF)
    pols = swanctl(MOON, "--list-pols")
    ok_trap = "net-net" in pols and "10.2.0.0/16" in pols
    ok_none = ike_count(sas(MOON), "net-net") == 0
    proof("moon, swanctl --load-all:", loaded)
    proof("moon, swanctl --list-pols, the trap of net-net:", pols)
    hold()

    step("act 3: alice pings bob, the first packet starts IKE")
    ping(ALICE, "10.2.0.10", 2)
    ok_up = wait_child(MOON, "net-net", 30)
    (esp, clear, inside), out = counts(
        [(MOON, 0, "ip proto 50"), (MOON, 0, "icmp"), (MOON, 1, "icmp")],
        lambda: ping(ALICE, "10.2.0.10"))
    ok_ping = reached(out or "")
    proof("moon, swanctl --list-sas:", sas(MOON))
    proof("on lan0 during 5 pings: %d ESP, %d ICMP; on lan1: %d ICMP"
          % (esp, clear, inside), out or "")

    verdict([("winnetou issues the certificates of moon and sun", ok_cert),
             ("moon loads net-net and installs its trap policy", ok_trap),
             ("no SA before the first packet", ok_none),
             ("the first packet of alice brings the tunnel up", ok_up),
             ("alice reaches bob through the tunnel", ok_ping),
             ("ESP on lan0 between moon and sun", esp > 0),
             ("no clear ICMP on lan0", clear == 0),
             ("the ICMP of alice is clear on lan1", inside > 0)])
    story("""
the network is left up. Things to try:

the tunnel seen by moon, its SPIs, its counters:
cloonix cli %s ssh moon "swanctl --list-sas"

the IKE exchanges, as charon logged them:
cloonix cli %s ssh moon "cat /var/log/charon.log"

the states and policies of the kernel:
cloonix cli %s ssh moon "ip xfrm state; ip xfrm policy"
""" % (NET, NET, NET))


main()
