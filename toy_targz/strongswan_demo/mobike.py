#!/usr/bin/env python3
r"""mobike - MOBIKE.

    ./mobike.py [net]     the net defaults to nemo

The MOBIKE page of strongSwan: charon watches the interfaces, addresses and
routes, and when the path of a tunnel goes, it finds another one and moves
the IKE_SA and its CHILD_SAs there with an UPDATE_SA_ADDRESSES, RFC 4555,
with no new key exchange. alice, on two networks as in testing.conf, holds
a virtual IP from sun and reaches sun directly on lan0; the demo pulls that
cable during a ping: alice moves to her other path, through moon, a NAT
router, and the tunnel follows. winnetou, the CA, certifies sun and alice.
https://docs.strongswan.org/docs/latest/features/mobike.html

                     +-------- lan0 -------+
    alice eth1 (192.168.0.50)  |            sun (192.168.0.2) - lan2 - bob
    alice eth0 (10.1.0.10) - lan1 - moon (NAT, 192.168.0.1)    10.2.0.10
                                    winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies sun and alice.
  ACT 2  alice connects through eth1, straight to sun: sun sees her at
         192.168.0.50, no NAT; her virtual IP comes from the pool of sun.
  ACT 3  a ping of alice to bob runs; the cable of eth1 is pulled and eth1
         goes down: charon moves the SAs to eth0, through the masquerade of
         moon; sun now sees 192.168.0.1, the ESP goes in UDP, the ping goes on.
  ACT 4  same virtual IP, same SPIs: the SAs moved, no new key was made.

Image: strongswan_trixie (strongswan, nftables)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf sun eth0 sniff=on
    cloonix cli nemo sniff sun eth0 --dump "udp port 4500 and host 192.168.0.1"

  The UPDATE_SA_ADDRESSES of alice arriving from 192.168.0.1, the address
  of moon, then her ESP in UDP from there.
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, swanlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, run, ssh, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, child_spis, forwarding,
    hosts, log_of, masquerade, opening, proof, sas, until, verdict, vip_of,
    wait_child)

HISTORY = """\
MOBIKE, the IKEv2 Mobility and Multihoming protocol of RFC 4555, edited by
Pasi Eronen in 2006, lets a peer tell the other that its address changed;
the SAs are updated in place, with no new IKE_SA and no new keys, so a
laptop moving from one network to another keeps its tunnel.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl nft"

ALICE, MOON, SUN, BOB, WINNETOU = "alice", "moon", "sun", "bob", "winnetou"
ALL = (ALICE, MOON, SUN, BOB, WINNETOU)
WIRING = {
    ALICE: [(0, "lan1", "10.1.0.10/16"), (1, "lan0", "192.168.0.50/24")],
    MOON: [(0, "lan0", "192.168.0.1/24"), (1, "lan1", "10.1.0.1/16")],
    SUN: [(0, "lan0", "192.168.0.2/24"), (1, "lan2", "10.2.0.1/16")],
    BOB: [(0, "lan2", "10.2.0.10/16")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {ALICE: "10.1.0.1", BOB: "10.2.0.1"}
LAYOUT = {ALICE: (-340, -180), "lan1": (-340, 0), MOON: (-170, 0),
          "lan0": (0, 0), SUN: (170, 0), "lan2": (340, 0), BOB: (510, 0),
          WINNETOU: (0, 180)}
ETHS = {(ALICE, "eth0"): 180, (ALICE, "eth1"): 118, (MOON, "eth1"): 270,
        (MOON, "eth0"): 90, (SUN, "eth0"): 270, (SUN, "eth1"): 90,
        (BOB, "eth0"): 270, (WINNETOU, "eth0"): 0}
CARD = r"""
    alice ---- lan0 ---------- sun -- bob     before the pull
    alice -- moon (NAT) ====== sun -- bob     after: same SAs, in UDP
  A cable pulled, and the tunnel moves to the other path.
"""

SUN_CONF = """\
connections {
  rw {
    pools = rw_pool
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
ALICE_CONF = """\
connections {
  home {
    remote_addrs = sun.strongswan.org
    vips = 0.0.0.0
    local {
      auth = pubkey
      certs = aliceCert.pem
      id = alice@strongswan.org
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
PING = "/tmp/mobike.ping"


def main():
    opening()
    hosts()
    forwarding(MOON)
    forwarding(SUN)

    step("act 1: winnetou, the CA, certifies sun and alice")
    ca_make()
    cert_make("sun", "sun.strongswan.org", "01")
    cert_make("alice", "alice@strongswan.org", "02")
    cert_give(SUN, ["sun"])
    cert_give(ALICE, ["alice"])
    masquerade(MOON, "eth0", "10.1.0.0/16")
    hold()

    step("act 2: alice connects through eth1, straight to sun")
    charon_start(SUN, SUN_CONF)
    charon_start(ALICE, ALICE_CONF)
    ok_up = wait_child(SUN, "rw", 30)
    before = sas(SUN)
    ok_direct = "@ 192.168.0.50[" in before and "TUNNEL-in-UDP" not in before
    vip, spis = vip_of(sas(ALICE)), child_spis(before, "rw")
    proof("sun, swanctl --list-sas, alice at 192.168.0.50:", before)
    hold()

    step("act 3: during a ping, the cable of eth1 is pulled")
    ssh(ALICE, "nohup ping -c 40 -i 0.5 10.2.0.10 </dev/null > %s 2>&1 &" % PING)
    time.sleep(4)
    ssh(ALICE, "ip link set dev eth1 down")
    run("cloonix cli %s unplug alice eth1" % NET, check=False)
    ok_moved = until(lambda: "@ 192.168.0.1[" in sas(SUN), 30, 1)
    until(lambda: "packets transmitted" in ssh(ALICE, "cat %s" % PING,
                                                check=False), 40, 1)
    pinged = ssh(ALICE, "cat %s" % PING, check=False)
    after = sas(SUN)
    replies = [int(s) for s in re.findall(r"icmp_seq=(\d+) ", pinged)]
    ok_ping = bool(replies) and max(replies) > 20 and len(replies) >= 28
    proof("sun, swanctl --list-sas, alice now at 192.168.0.1:", after)
    proof("alice, what charon did:", log_of(ALICE, "MOBIKE"))
    proof("alice, the ping across the move:", "\n".join(
        l for l in pinged.split("\n") if "statistics" in l or "transmitted" in l))
    hold()

    step("act 4: same virtual IP, same SPIs")
    vip2, spis2 = vip_of(sas(ALICE)), child_spis(after, "rw")
    proof("virtual IP %s then %s, SPIs %s then %s"
          % (vip or "-", vip2 or "-", "/".join(spis), "/".join(spis2)), "")

    verdict([("alice connects through eth1", ok_up),
             ("sun sees her at 192.168.0.50, no NAT", ok_direct),
             ("after the pull, sun sees her at 192.168.0.1, moon", ok_moved),
             ("the CHILD_SA is now in UDP", "TUNNEL-in-UDP" in after),
             ("alice logged the MOBIKE update",
              "MOBIKE" in log_of(ALICE, "address change")),
             ("the ping goes on after the move, 70% answered at least",
              ok_ping),
             ("the virtual IP is the same", bool(vip) and vip == vip2),
             ("the SPIs are the same: no new key", bool(spis[0]) and
              spis == spis2)])
    story("""
the network is left up. Things to try:

eth1 back up, cabled again: charon finds the shorter path again
cloonix cli %s plug alice eth1 lan0
cloonix cli %s ssh alice "ip link set dev eth1 up"
cloonix cli %s ssh sun "swanctl --list-sas"
""" % (NET, NET, NET))


main()
