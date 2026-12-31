#!/usr/bin/env python3
r"""rekeying - IKE and IPsec SA Renewal.

    ./rekeying.py [net]     the net defaults to nemo

The page IKE and IPsec SA Renewal of strongSwan, with lifetimes short
enough to watch: on moon the CHILD_SA is rekeyed every 20 s (rekey_time,
life_time 30 s, rand_time 0 for exact times) and the IKE_SA every 40 s.
A rekeying makes new SAs with new keys and SPIs in a CREATE_CHILD_SA
exchange, the new installed before the old one goes, so a ping running
across them goes on. The Site-to-Site Case with these lifetimes; winnetou,
the CA, certifies moon and sun.
https://docs.strongswan.org/docs/latest/config/rekeying.html

    alice -- lan1 -- moon -- lan0 -- sun -- lan2 -- bob
    10.1.0.10   10.1.0.1  CHILD_SA 20s  10.2.0.1   10.2.0.10
                          IKE_SA 40s

  ACT 1  winnetou certifies moon and sun.
  ACT 2  moon starts the tunnel: the SPIs of its CHILD_SA and IKE_SA, and
         rekeying in 20 s.
  ACT 3  a ping of alice to bob, one a second for 55 s: the CHILD_SA is
         rekeyed, then the IKE_SA; new SPIs each time, the ping goes on.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "udp port 4500"

  The CREATE_CHILD_SA exchanges every 20 s, then the ESP of the ping under
  a new SPI.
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
    ca_make, cert_give, cert_make, charon_start, child_spis, forwarding,
    hosts, ike_spis, log_of, opening, proof, sas, until, verdict, wait_child)

HISTORY = """\
An SA lives as long as its keys may: IKEv2, RFC 7296 sections 1.3 and 2.8,
renews them with CREATE_CHILD_SA, new nonces and, with perfect forward
secrecy, a new Diffie-Hellman exchange, for the CHILD_SAs and for the IKE_SA
itself; the old SA is deleted once the new one works.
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
             new keys every 20 s, the IKE_SA every 40 s
  The keys change under a running ping.
"""

MOON_CONF = """\
connections {
  net-net {
    remote_addrs = 192.168.0.2
    rekey_time = 40s
    rand_time = 0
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
        rekey_time = 20s
        life_time = 30s
        rand_time = 0
        start_action = start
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
      }
    }
  }
}
"""
PING = "/tmp/rekey.ping"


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
    hold()

    step("act 2: moon starts the tunnel, its SPIs")
    charon_start(SUN, SUN_CONF)
    charon_start(MOON, MOON_CONF)
    ok_up = wait_child(MOON, "net-net", 30)
    first = sas(MOON)
    ike0, child0 = ike_spis(first, "net-net"), child_spis(first, "net-net")
    proof("moon, swanctl --list-sas, rekeying in 20s:", first)
    hold()

    step("act 3: a ping across the rekeyings")
    ssh(ALICE, "nohup ping -c 55 -i 1 10.2.0.10 </dev/null > %s 2>&1 &" % PING)
    ok_child = until(lambda: child_spis(sas(MOON), "net-net")[0] not in
                     ("", child0[0]), 40, 1)
    child1 = child_spis(sas(MOON), "net-net")
    ok_ike = until(lambda: ike_spis(sas(MOON), "net-net")[0] not in
                   ("", ike0[0]), 40, 1)
    ike1 = ike_spis(sas(MOON), "net-net")
    until(lambda: "packets transmitted" in ssh(ALICE, "cat %s" % PING,
                                                check=False), 60, 1)
    pinged = ssh(ALICE, "cat %s" % PING, check=False)
    m = re.search(r"(\d+) packets transmitted, (\d+) received", pinged)
    sent, got = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
    proof("moon, the exchanges of the rekeyings:",
          log_of(MOON, "CREATE_CHILD_SA"))
    proof("CHILD_SA SPIs %s then %s, IKE_SA SPIs %s then %s"
          % ("/".join(child0), "/".join(child1), " ".join(ike0),
             " ".join(ike1)), "\n".join(l for l in pinged.split("\n")
                                        if "transmitted" in l))

    verdict([("moon starts the tunnel", ok_up),
             ("the CHILD_SA is rekeyed: new SPIs in and out",
              ok_child and child1[0] != child0[0] and child1[1] != child0[1]),
             ("the IKE_SA is rekeyed: new SPIs", ok_ike),
             ("the ping goes on across the rekeyings, one loss at most",
              sent >= 50 and got >= sent - 1)])
    story("""
the network is left up. Things to try:

the next rekeying, as it comes:
cloonix cli %s ssh moon "swanctl --list-sas"

a rekeying by hand:
cloonix cli %s ssh moon "swanctl --rekey --child net-net"
""" % (NET, NET))


main()
