#!/usr/bin/env python3
r"""split_tunneling - Forwarding and Split-Tunneling.

    ./split_tunneling.py [net]     the net defaults to nemo

The how-to Forwarding and Split-Tunneling of strongSwan: moon offers
0.0.0.0/0 to its roadwarriors and gives them a virtual IP of rw_pool, and
the client chooses what goes through the tunnel. With remote_ts =
0.0.0.0/0 all the traffic of carol goes to moon, which forwards it and
masquerades the virtual IPs on its way out, as a home router would. With
remote_ts = 10.1.0.0/16, the split tunnel, only moon-net goes through it
and the rest leaves carol directly. winnetou, the CA, plays a server on the
internet carol and moon share.
https://docs.strongswan.org/docs/latest/howtos/forwarding.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100, gets 10.3.0.x)
    10.1.0.10   10.1.0.1  192.168.0.1  +-- winnetou (192.168.0.150), the CA,
              pool 10.3.0.0/16, NAT        a server on the internet

  ACT 1  winnetou certifies moon and carol.
  ACT 2  the full tunnel: carol pings winnetou, the ping goes to moon in
         ESP, and winnetou receives it from 192.168.0.1, the masquerade of
         moon; carol reaches alice through the tunnel.
  ACT 3  the split tunnel: the same ping now leaves carol in clear and
         winnetou receives it from 192.168.0.100; alice still through ESP.

Image: strongswan_trixie (strongswan, nftables)
Size:  4 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf winnetou eth0 sniff=on
    cloonix cli nemo sniff winnetou eth0 --dump "icmp"

  The source of the pings carol sends to winnetou: 192.168.0.1 with the
  full tunnel, 192.168.0.100 with the split one.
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
    masquerade, opening, ping, proof, put_any, reached, sas, swanctl,
    verdict, vip_of, wait_child)

HISTORY = """\
Split tunneling is the choice every company VPN makes: send all the
traffic of the laptop through the company, which can filter it but carries
the Netflix of its employees, or only the traffic for the company networks.
In IKEv2 the choice is the traffic selectors of the CHILD_SA, RFC 7296
section 2.9: the client asks, the gateway narrows.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl nft"

CAROL, MOON, ALICE, WINNETOU = "carol", "moon", "alice", "winnetou"
ALL = (CAROL, MOON, ALICE, WINNETOU)
WIRING = {
    CAROL: [(0, "lan0", "192.168.0.100/24")],
    MOON: [(0, "lan0", "192.168.0.1/24"), (1, "lan1", "10.1.0.1/16")],
    ALICE: [(0, "lan1", "10.1.0.10/16")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {ALICE: "10.1.0.1"}
LAYOUT = {ALICE: (-510, 0), "lan1": (-340, 0), MOON: (-170, 0), "lan0": (0, 0),
          CAROL: (0, -180), WINNETOU: (0, 180)}
ETHS = {(ALICE, "eth0"): 90, (MOON, "eth1"): 270, (MOON, "eth0"): 90,
        (CAROL, "eth0"): 180, (WINNETOU, "eth0"): 0}
CARD = r"""
    full:  carol ==== moon (NAT) --> winnetou, alice
    split: carol ==== moon --> alice;  carol --> winnetou direct
  All the traffic through the gateway, then only the company network.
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
        local_ts  = 0.0.0.0/0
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
CAROL_CONF = """\
connections {
  home {
    remote_addrs = moon.strongswan.org
    vips = 0.0.0.0
    local {
      auth = pubkey
      certs = carolCert.pem
      id = carol@strongswan.org
    }
    remote {
      auth = pubkey
      id = moon.strongswan.org
    }
    children {
      home {
        remote_ts  = REMOTE
START      }
    }
  }
}
"""


def main():
    opening()
    hosts()
    forwarding(MOON)

    step("act 1: winnetou, the CA, certifies moon and carol")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("carol", "carol@strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(CAROL, ["carol"])
    masquerade(MOON, "eth0", "10.3.0.0/16")
    hold()

    step("act 2: the full tunnel, moon forwards and masquerades")
    charon_start(MOON, MOON_CONF)
    charon_start(CAROL, CAROL_CONF.replace("REMOTE", "0.0.0.0/0").replace(
        "START", "        start_action = start\n"))
    ok_up = wait_child(CAROL, "home", 30)
    vip = vip_of(sas(CAROL))
    (via_moon, direct, esp), out_w = counts(
        [(WINNETOU, 0, "icmp and src host 192.168.0.1"),
         (WINNETOU, 0, "icmp and src host 192.168.0.100"),
         (CAROL, 0, "ip proto 50")],
        lambda: ping(CAROL, "192.168.0.150"))
    out_a = ping(CAROL, "10.1.0.10")
    proof("carol, swanctl --list-sas, remote 0.0.0.0/0:", sas(CAROL))
    proof("carol to winnetou: %d pings at winnetou from 192.168.0.1, %d from "
          "192.168.0.100, %d ESP from carol" % (via_moon, direct, esp),
          out_w or "")
    hold()

    step("act 3: the split tunnel, only moon-net through moon")
    swanctl(CAROL, "--terminate --ike home")
    put_any(CAROL, "/etc/swanctl/swanctl.conf", CAROL_CONF.replace(
        "REMOTE", "10.1.0.0/16").replace("START", ""))
    swanctl(CAROL, "--load-conns")
    init = swanctl(CAROL, "--initiate --child home --timeout 20")
    ok_split = "completed successfully" in init
    (direct2, via_moon2, esp2), out_w2 = counts(
        [(WINNETOU, 0, "icmp and src host 192.168.0.100"),
         (WINNETOU, 0, "icmp and src host 192.168.0.1"),
         (CAROL, 0, "ip proto 50")],
        lambda: ping(CAROL, "192.168.0.150"))
    (esp_a,), out_a2 = counts([(CAROL, 0, "ip proto 50")],
                              lambda: ping(CAROL, "10.1.0.10"))
    proof("carol, swanctl --list-sas, remote 10.1.0.0/16:", sas(CAROL))
    proof("carol to winnetou: %d pings at winnetou from 192.168.0.100, %d "
          "from 192.168.0.1, %d ESP" % (direct2, via_moon2, esp2),
          out_w2 or "")

    verdict([("carol gets a virtual IP of rw_pool",
              ok_up and vip.startswith("10.3.")),
             ("full: carol reaches winnetou", reached(out_w or "")),
             ("full: winnetou receives it from 192.168.0.1, the NAT of moon",
              via_moon > 0 and direct == 0),
             ("full: the ping leaves carol in ESP", esp > 0),
             ("full: carol reaches alice", reached(out_a)),
             ("split: the tunnel comes up again", ok_split),
             ("split: winnetou receives carol from 192.168.0.100",
              reached(out_w2 or "") and direct2 > 0 and via_moon2 == 0),
             ("split: no ESP for winnetou", esp2 == 0),
             ("split: alice still through ESP",
              reached(out_a2 or "") and esp_a > 0)])
    story("""
the network is left up. Things to try:

the masquerade of moon, nftables:
cloonix cli %s ssh moon "nft list ruleset"

the routes of carol for the tunnel, table 220:
cloonix cli %s ssh carol "ip route show table 220"
""" % (NET, NET))


main()
