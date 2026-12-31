#!/usr/bin/env python3
r"""roadwarrior - Roadwarrior Case.

    ./roadwarrior.py [net]     the net defaults to nemo

The third case of the Configuration Quickstart of strongSwan: the gateway
moon serves any number of remote clients whose addresses it does not know in
advance, the roadwarriors, each one authenticated by its certificate and
known by the email address in it. carol and dave set up their tunnel to
moon-net as soon as their configuration is loaded (start_action = start);
one connection of moon, rw, serves both. The swanctl.conf are those of the
page; winnetou, the CA of the strongSwan test environment, issues the three
certificates.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100)
    10.1.0.10   10.1.0.1  192.168.0.1  +-- dave  (192.168.0.200)
                                       +-- winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon, carol@strongswan.org and
         dave@strongswan.org.
  ACT 2  moon waits; carol and dave load their configuration and connect:
         moon holds two instances of rw, one per roadwarrior.
  ACT 3  carol and dave ping alice through their tunnels: alice receives
         them from their real addresses, and lan0 carries only ESP.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "udp port 500 or udp port 4500"

  The IKE of each roadwarrior: IKE_SA_INIT on port 500, then IKE_AUTH on
  port 4500 with no NAT on the way, as MOBIKE asks.
"""
import os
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
    ike_count, opening, ping, proof, reached, sas, until, verdict)

HISTORY = """\
The roadwarrior is the travelling employee of the IPsec books: a laptop on
an unknown network, with an address the gateway learns only when it calls.
IKEv2, RFC 7296, lets a responder accept peers from any address and choose
their configuration by the identity they prove, here the email address in
their certificate.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"

CAROL, DAVE, MOON, ALICE, WINNETOU = "carol", "dave", "moon", "alice", "winnetou"
ALL = (CAROL, DAVE, MOON, ALICE, WINNETOU)
WIRING = {
    CAROL: [(0, "lan0", "192.168.0.100/24")],
    DAVE: [(0, "lan0", "192.168.0.200/24")],
    MOON: [(0, "lan0", "192.168.0.1/24"), (1, "lan1", "10.1.0.1/16")],
    ALICE: [(0, "lan1", "10.1.0.10/16")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {ALICE: "10.1.0.1"}
LAYOUT = {ALICE: (-510, 0), "lan1": (-340, 0), MOON: (-170, 0), "lan0": (0, 0),
          CAROL: (-90, -180), DAVE: (90, -180), WINNETOU: (0, 180)}
ETHS = {(ALICE, "eth0"): 90, (MOON, "eth1"): 270, (MOON, "eth0"): 90,
        (CAROL, "eth0"): 153, (DAVE, "eth0"): 207, (WINNETOU, "eth0"): 0}
CARD = r"""
    carol --+
            +==== moon -- alice (moon-net, 10.1.0.0/16)
    dave ---+
  One connection on moon, rw, for any number of roadwarriors.
"""

MOON_CONF = """\
connections {
  rw {
    local {
      auth = pubkey
      certs = moonCert.pem
      id = moon.strongswan.org
    }
    remote {
      auth = pubkey
    }
    children {
      rw {
        local_ts  = 10.1.0.0/16
      }
    }
  }
}
"""
HOME_CONF = """\
connections {
  home {
    remote_addrs = moon.strongswan.org
    local {
      auth = pubkey
      certs = WHOCert.pem
      id = WHO@strongswan.org
    }
    remote {
      auth = pubkey
      id = moon.strongswan.org
    }
    children {
      home {
        remote_ts  = 10.1.0.0/16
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

    step("act 1: winnetou, the CA, certifies moon, carol and dave")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("carol", "carol@strongswan.org", "02")
    cert_make("dave", "dave@strongswan.org", "03")
    cert_give(MOON, ["moon"])
    cert_give(CAROL, ["carol"])
    cert_give(DAVE, ["dave"])
    hold()

    step("act 2: moon waits, carol and dave connect")
    charon_start(MOON, MOON_CONF)
    in_parallel(lambda who: charon_start(who, HOME_CONF.replace("WHO", who)),
                [CAROL, DAVE], "charon_start")
    ok_two = until(lambda: ike_count(sas(MOON), "rw") == 2, 30, 1)
    listed = sas(MOON)
    ok_ids = "carol@strongswan.org" in listed and "dave@strongswan.org" in listed
    proof("moon, swanctl --list-sas, rw twice:", listed)
    hold()

    step("act 3: carol and dave ping alice through their tunnels")
    (esp, src_carol), out_c = counts(
        [(MOON, 0, "ip proto 50"),
         (ALICE, 0, "icmp and src host 192.168.0.100")],
        lambda: ping(CAROL, "10.1.0.10"))
    out_d = ping(DAVE, "10.1.0.10")
    proof("carol to alice: %d ESP on lan0, %d pings at alice from 192.168.0.100"
          % (esp, src_carol), out_c or "")
    proof("dave to alice:", out_d)

    verdict([("moon holds two instances of rw", ok_two),
             ("moon knows them as carol@ and dave@strongswan.org", ok_ids),
             ("carol reaches alice", reached(out_c or "")),
             ("dave reaches alice", reached(out_d)),
             ("alice receives carol from 192.168.0.100", src_carol > 0),
             ("ESP on lan0", esp > 0)])
    story("""
the network is left up. Things to try:

the roadwarriors as moon sees them:
cloonix cli %s ssh moon "swanctl --list-sas"

the IKE_AUTH of carol, as charon logged it:
cloonix cli %s ssh carol "grep -E 'IKE_AUTH|established|installed' /var/log/charon.log"
""" % (NET, NET))


main()
