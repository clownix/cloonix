#!/usr/bin/env python3
r"""retransmission - Retransmission.

    ./retransmission.py [net]     the net defaults to nemo

The Retransmission page of strongSwan: an initiator that gets no answer
sends its request again, each time after a longer wait, timeout times base
to the power of the number of earlier retransmits, and gives up after
retransmit_tries. carol uses 1 s, 1.8 and 4 tries instead of the default
4 s, 1.8 and 5, so the 5 sendings fit in 22 s. Between carol and moon an
a2b drops everything moon sends: moon answers every retransmit, and no
answer arrives. winnetou, the CA, certifies moon and carol.
https://docs.strongswan.org/docs/latest/config/retransmission.html

    carol -- lan3 -- cable (a2b) -- lan0 -- moon (192.168.0.1)
    192.168.0.100    B2A loss 100%    |
                          winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon and carol; the a2b drops everything from
         moon to carol, and each side gets the mac of the other, an answer
         to arp being dropped too.
  ACT 2  carol initiates: IKE_SA_INIT 5 times, at growing intervals, moon
         answers each one, carol receives none and gives up.
  ACT 3  the cable clean again: carol initiates and the IKE_SA comes up in
         one exchange.

Image: strongswan_trixie (strongswan)
Size:  3 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf carol eth0 sniff=on
    cloonix cli nemo sniff carol eth0 --dump "udp port 500"

  The same IKE_SA_INIT request, its message ID 0, five times, the gaps
  growing 1.8 times each.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, swanlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, cli, hold, place, run, step, story
from swanlib import (
    ca_make, cert_give, cert_make, charon_start, counts, hosts, ike_count,
    log_of, neigh_fix, opening, proof, sas, swanctl, times_on, verdict)

HISTORY = """\
IKE runs over UDP, which loses packets: RFC 7296 section 2.1 makes the
initiator responsible for every exchange. It retransmits a request until it
gets the response, the responder answers every copy of a request with the
same response and never retransmits on its own, and the initiator gives up
after a while, then deletes the SA.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"

CAROL, MOON, WINNETOU, CABLE = "carol", "moon", "winnetou", "cable"
ALL = (CAROL, MOON, WINNETOU)
WIRING = {
    CAROL: [(0, "lan3", "192.168.0.100/24")],
    MOON: [(0, "lan0", "192.168.0.1/24")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {}
LAYOUT = {CAROL: (-450, 0), "lan3": (-300, 0), CABLE: (-150, 0),
          "lan0": (0, 0), MOON: (170, 0), WINNETOU: (0, 180)}
ETHS = {(CAROL, "eth0"): 90, (CABLE, "A"): 270, (CABLE, "B"): 90,
        (MOON, "eth0"): 270, (WINNETOU, "eth0"): 0}
CARD = r"""
    carol -- cable (B2A loss 100%) -- moon
  The same request again and again, at growing intervals, then given up.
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
      }
    }
  }
}
"""
RETRANSMIT = """\
  retransmit_tries = 4
  retransmit_timeout = 1
  retransmit_base = 1.8
"""


def main():
    opening()
    hosts()
    cli("add", "a2b", CABLE)
    cli("plug", CABLE, "A", "lan3")
    cli("plug", CABLE, "B", "lan0")
    place()

    step("act 1: certificates, then a cable that drops all moon sends")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("carol", "carol@strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(CAROL, ["carol"])
    neigh_fix(CAROL, "192.168.0.1", MOON)
    neigh_fix(MOON, "192.168.0.100", CAROL)
    run("cloonix cli %s cnf %s B2A loss=10000" % (NET, CABLE), check=False)
    charon_start(MOON, MOON_CONF)
    charon_start(CAROL, CAROL_CONF, RETRANSMIT)
    hold()

    step("act 2: carol initiates, moon answers, nothing comes back")
    times, inner = times_on(
        CAROL, 0, "udp port 500 and src host 192.168.0.100",
        lambda: counts([(MOON, 0, "udp port 500 and src host 192.168.0.1"),
                        (CAROL, 0, "udp port 500 and src host 192.168.0.1")],
                       lambda: swanctl(CAROL, "--initiate --child home "
                                              "--timeout 40")))
    (answered, received), out = inner if inner else ([-1, -1], "")
    gaps = [b - a for a, b in zip(times, times[1:])]
    ok_growing = len(gaps) == 4 and all(b > a for a, b in zip(gaps, gaps[1:]))
    rel = ", ".join("%.1f" % (g / gaps[0]) for g in gaps) if gaps and gaps[0] \
        else "-"
    gave_up = log_of(CAROL, "giving up after 4 retransmits")
    proof("carol, swanctl --initiate:", out or "")
    proof("carol sent %d, moon answered %d, carol received %d; the gaps, "
          "the first as 1: %s" % (len(times), answered, received, rel),
          log_of(CAROL, "retransmit"))
    hold()

    step("act 3: the cable clean, the IKE_SA in one exchange")
    run("cloonix cli %s cnf %s B2A loss=0" % (NET, CABLE), check=False)
    init = swanctl(CAROL, "--initiate --child home --timeout 20")
    ok_up = "completed successfully" in init and ike_count(sas(CAROL), "home") == 1
    proof("carol, swanctl --initiate:", init)

    verdict([("carol sends IKE_SA_INIT 5 times, 1 + 4 retransmits",
              len(times) == 5),
             ("moon answers each of them", answered == 5),
             ("none of the answers reaches carol", received == 0),
             ("each wait is longer than the one before", ok_growing),
             ("carol gives up after 4 retransmits", bool(gave_up.strip())),
             ("the cable clean, carol connects", ok_up)])
    story("""
the network is left up. Things to try:

a lossy cable instead of a cut one, 30%% of moon's packets lost:
cloonix cli %s cnf cable B2A loss=3000
cloonix cli %s ssh carol "swanctl --terminate --ike home; swanctl --initiate --child home"
""" % (NET, NET))


main()
