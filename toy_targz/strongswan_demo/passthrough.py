#!/usr/bin/env python3
r"""passthrough - Passthrough/bypass policies.

    ./passthrough.py [net]     the net defaults to nemo

The last section of the Configuration Quickstart of strongSwan, "For a
local LAN": carol sends all her traffic to moon (remote_ts = 0.0.0.0/0),
and that cuts her off her own lan: the answer of a neighbour comes back in
clear, and the inbound policy of the tunnel drops it. A passthrough policy
of the page, its connection passthrough-lan with remote_addrs = 127.0.0.1
and a child in mode = pass started as a trap, exempts the lan, here
192.168.0.0/24, from IPsec. winnetou, the CA, certifies moon and carol.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100), all to moon
    10.1.0.10   10.1.0.1  192.168.0.1  +-- winnetou (192.168.0.150), the CA,
                                           a neighbour of carol on lan0

  ACT 1  winnetou certifies moon and carol.
  ACT 2  carol tunnels everything to moon: alice answers through the tunnel,
         winnetou, on the same lan, does not answer at all.
  ACT 3  carol loads passthrough-lan: a PASS policy for 192.168.0.0/24,
         winnetou answers in clear, alice still through ESP.

Image: strongswan_trixie (strongswan)
Size:  4 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf winnetou eth0 sniff=on
    cloonix cli nemo sniff winnetou eth0 --dump "icmp and host 192.168.0.100"

  In ACT 2, the echo request of carol reaches winnetou through moon and
  the reply leaves winnetou for carol, in clear: carol drops it. In ACT 3,
  request and reply go straight between the two.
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
    opening, ping, proof, put_any, reached, sas, swanctl, verdict, wait_child)

HISTORY = """\
RFC 4301 gives every packet one of three fates in the security policy
database: PROTECT, through an SA, BYPASS, in clear, or DISCARD. A tunnel
for everything protects too much when the local network has to stay
reachable; a bypass policy, more specific than the tunnel, wins for the
traffic it names.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"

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
    carol ==== moon -- alice      everything to moon,
      |                           but 192.168.0.0/24 in clear
    winnetou (same lan as carol)
  A bypass policy keeps the local lan out of a tunnel for everything.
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
        local_ts  = 0.0.0.0/0
      }
    }
  }
}
"""
CAROL_CONF = """\
connections {
  home {
    remote_addrs = moon.strongswan.org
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
        remote_ts  = 0.0.0.0/0
        start_action = start
      }
    }
  }
PASSTHROUGH}
"""
PASSTHROUGH = """\
  passthrough-lan {
    remote_addrs = 127.0.0.1
    children {
      passthrough-lan {
        local_ts  = 192.168.0.0/24
        remote_ts = 192.168.0.0/24
        mode = pass
        start_action = trap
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
    hold()

    step("act 2: carol sends everything to moon, winnetou goes silent")
    charon_start(MOON, MOON_CONF)
    charon_start(CAROL, CAROL_CONF.replace("PASSTHROUGH", ""))
    ok_up = wait_child(CAROL, "home", 30)
    out_a = ping(CAROL, "10.1.0.10")
    out_w = ping(CAROL, "192.168.0.150")
    proof("carol, swanctl --list-sas, remote 0.0.0.0/0:", sas(CAROL))
    proof("carol to winnetou, her neighbour, through the tunnel:", out_w)
    hold()

    step("act 3: passthrough-lan, 192.168.0.0/24 in clear")
    put_any(CAROL, "/etc/swanctl/swanctl.conf",
            CAROL_CONF.replace("PASSTHROUGH", PASSTHROUGH))
    loaded = swanctl(CAROL, "--load-conns")
    pols = swanctl(CAROL, "--list-pols")
    ok_pass = "passthrough-lan" in pols and "PASS" in pols
    (esp_w, clear_w), out_w2 = counts(
        [(CAROL, 0, "ip proto 50"), (WINNETOU, 0, "icmp and host 192.168.0.100")],
        lambda: ping(CAROL, "192.168.0.150"))
    (esp_a,), out_a2 = counts([(CAROL, 0, "ip proto 50")],
                              lambda: ping(CAROL, "10.1.0.10"))
    proof("carol, swanctl --load-conns:", loaded)
    proof("carol, swanctl --list-pols:", pols)
    proof("carol to winnetou: %d ESP, %d ICMP at winnetou" % (esp_w, clear_w),
          out_w2 or "")

    verdict([("carol tunnels everything to moon", ok_up),
             ("carol reaches alice through the tunnel", reached(out_a)),
             ("with the tunnel alone, winnetou never answers",
              "100% packet loss" in out_w),
             ("passthrough-lan installs a PASS policy", ok_pass),
             ("then carol reaches winnetou", reached(out_w2 or "")),
             ("in clear ICMP, no ESP", clear_w > 0 and esp_w == 0),
             ("alice still through ESP", reached(out_a2 or "") and esp_a > 0)])
    story("""
the network is left up. Things to try:

the policies of the kernel, the PASS ones with a higher priority:
cloonix cli %s ssh carol "ip xfrm policy"

the same exemption from a plugin: bypass-lan installs one for every lan
carol is on.
""" % NET)


main()
