#!/usr/bin/env python3
r"""roadwarrior_vip - Roadwarrior Case with Virtual IP.

    ./roadwarrior_vip.py [net]     the net defaults to nemo

The fourth case of the Configuration Quickstart of strongSwan: each
roadwarrior asks moon for an inner address from the pool rw_pool,
10.3.0.0/16, with vips = 0.0.0.0, and uses it in its tunnel, so moon-net
routes its answers to one known subnet whatever the address the
roadwarrior has outside. The swanctl.conf are those of the page; winnetou,
the CA of the strongSwan test environment, issues the three certificates.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100, gets 10.3.0.x)
    10.1.0.10   10.1.0.1  192.168.0.1  +-- dave  (192.168.0.200, gets 10.3.0.y)
               pool 10.3.0.0/16        +-- winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon, carol and dave.
  ACT 2  carol and dave connect and each receives an address of rw_pool in
         a configuration payload of IKE_AUTH; charon puts it on the
         interface; moon lists the two leases.
  ACT 3  carol pings alice: alice receives the ping from the virtual IP of
         carol, never from 192.168.0.100.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf alice eth0 sniff=on
    cloonix cli nemo sniff alice eth0 --dump "icmp and src net 10.3.0.0/16"

  The ping of carol at alice, from 10.3.0.x: the address moon gave, inside
  the tunnel, while outside carol keeps 192.168.0.100.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, swanlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, in_parallel, ssh, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, counts, forwarding, hosts,
    ike_count, opening, ping, proof, reached, sas, swanctl, until, verdict,
    vip_of)

HISTORY = """\
IKEv1 had no standard way to give a client an address: mode config stayed a
draft that every vendor implemented. IKEv2 put it in the protocol, RFC 7296
section 3.15: a configuration payload, CFG_REQUEST from the client in
IKE_AUTH, CFG_REPLY with INTERNAL_IP4_ADDRESS from the gateway.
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
    carol (10.3.0.x) --+
                       +==== moon (rw_pool 10.3.0.0/16) -- alice
    dave  (10.3.0.y) --+
  Each roadwarrior gets an inner address from the pool of moon.
"""

MOON_CONF = """\
connections {
  rw {
    pools = rw_pool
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

pools {
  rw_pool {
    addrs = 10.3.0.0/16
  }
}
"""
HOME_CONF = """\
connections {
  home {
    remote_addrs = moon.strongswan.org
    vips = 0.0.0.0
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

    step("act 2: carol and dave connect, each gets an address of rw_pool")
    charon_start(MOON, MOON_CONF)
    in_parallel(lambda who: charon_start(who, HOME_CONF.replace("WHO", who)),
                [CAROL, DAVE], "charon_start")
    ok_two = until(lambda: ike_count(sas(MOON), "rw") == 2, 30, 1)
    vip_c, vip_d = vip_of(sas(CAROL)), vip_of(sas(DAVE))
    ok_vips = (vip_c.startswith("10.3.") and vip_d.startswith("10.3.") and
               vip_c != vip_d)
    on_if = ssh(CAROL, "ip -4 -o addr show", check=False)
    leases = swanctl(MOON, "--list-pools --leases")
    ok_leases = leases.count("online") == 2
    proof("carol, swanctl --list-sas, the virtual IP on the local line:",
          sas(CAROL))
    proof("carol, her addresses, %s among them:" % (vip_c or "no virtual IP"),
          on_if)
    proof("moon, swanctl --list-pools --leases:", leases)
    hold()

    step("act 3: carol pings alice from her virtual IP")
    (from_vip, from_real), out = counts(
        [(ALICE, 0, "icmp and src net 10.3.0.0/16"),
         (ALICE, 0, "icmp and src host 192.168.0.100")],
        lambda: ping(CAROL, "10.1.0.10"))
    proof("alice receives %d pings from 10.3.0.0/16, %d from 192.168.0.100"
          % (from_vip, from_real), out or "")

    verdict([("moon holds two instances of rw", ok_two),
             ("carol and dave get two addresses of rw_pool", ok_vips),
             ("the virtual IP of carol is on her interface",
              bool(vip_c) and vip_c + "/" in on_if),
             ("moon lists two leases online", ok_leases),
             ("carol reaches alice", reached(out or "")),
             ("alice receives carol from her virtual IP", from_vip > 0),
             ("and never from 192.168.0.100", from_real == 0)])
    story("""
the network is left up. Things to try:

the pool and who holds which address:
cloonix cli %s ssh moon "swanctl --list-pools --leases"

the routes charon added for the tunnel, table 220:
cloonix cli %s ssh carol "ip route show table 220"
""" % (NET, NET))


main()
