#!/usr/bin/env python3
r"""host_to_host - Host-to-Host Case.

    ./host_to_host.py [net]     the net defaults to nemo

The second case of the Configuration Quickstart of strongSwan: two single
hosts with no subnet behind them, moon and sun, protect all the traffic
between their two addresses. Transport mode would be enough, the page uses
the default tunnel mode, and so does this demo; the tunnel is started by the
first packet (start_action = trap). The two swanctl.conf are those of the
page; winnetou, the CA of the strongSwan test environment, issues the two
certificates.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    moon (192.168.0.1) ---- lan0 ---- sun (192.168.0.2)
                             |
                 winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon and sun.
  ACT 2  charon-systemd on both, swanctl --load-all: host-host loaded, its
         trap policy covers the two addresses.
  ACT 3  moon pings sun: the first packet starts IKE, then every ping is
         ESP on lan0, in tunnel mode; winnetou, outside the policy, is
         still pinged in clear.

Image: strongswan_trixie (strongswan)
Size:  3 containers, 1 lan

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "ip proto 50"

  The ESP between moon and sun. In tunnel mode the packet inside carries a
  second IP header, 192.168.0.1 to 192.168.0.2 again: the price of the
  default mode, 20 bytes per packet.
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
    ca_make, cert_give, cert_make, charon_start, counts, hosts, opening,
    ping, proof, reached, sas, swanctl, verdict, wait_child)

HISTORY = """\
RFC 4301, the Security Architecture for the Internet Protocol of Stephen
Kent and Karen Seo, 2005, gives IPsec its two modes: transport mode
protects the payload of a packet between two hosts, tunnel mode wraps the
whole packet in a new one, what gateways need. Between two hosts both work;
tunnel mode is the default of strongSwan.
"""

ROOTFS_CHOICES = ("strongswan_trixie",)
TOOL = "swanctl"

MOON, SUN, WINNETOU = "moon", "sun", "winnetou"
ALL = (MOON, SUN, WINNETOU)
WIRING = {
    MOON: [(0, "lan0", "192.168.0.1/24")],
    SUN: [(0, "lan0", "192.168.0.2/24")],
    WINNETOU: [(0, "lan0", "192.168.0.150/24")],
}
GATEWAY = {}
LAYOUT = {MOON: (-220, 0), "lan0": (0, 0), SUN: (220, 0), WINNETOU: (0, 180)}
ETHS = {(MOON, "eth0"): 90, (SUN, "eth0"): 270, (WINNETOU, "eth0"): 0}
CARD = r"""
    moon ====== sun
    192.168.0.1  192.168.0.2
  Two hosts, every packet between them in ESP.
"""

MOON_CONF = """\
connections {
  host-host {
    remote_addrs = 192.168.0.2
    local {
      auth=pubkey
      certs = moonCert.pem
    }
    remote {
      auth = pubkey
      id = "C=CH, O=strongSwan, CN=sun.strongswan.org"
    }
    children {
      host-host {
        start_action = trap
      }
    }
  }
}
"""
SUN_CONF = """\
connections {
  host-host {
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
      host-host {
        start_action = trap
      }
    }
  }
}
"""


def main():
    opening()
    hosts()

    step("act 1: winnetou, the CA, certifies moon and sun")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("sun", "sun.strongswan.org", "02")
    cert_give(MOON, ["moon"])
    cert_give(SUN, ["sun"])
    hold()

    step("act 2: charon on both, host-host loaded, its trap installed")
    charon_start(MOON, MOON_CONF)
    charon_start(SUN, SUN_CONF)
    pols = swanctl(MOON, "--list-pols")
    ok_trap = "host-host" in pols and "192.168.0.2/32" in pols
    proof("moon, swanctl --list-pols:", pols)
    hold()

    step("act 3: moon pings sun, the first packet starts IKE")
    ping(MOON, "192.168.0.2", 2)
    ok_up = wait_child(MOON, "host-host", 30)
    listed = sas(MOON)
    ok_tunnel = "INSTALLED, TUNNEL" in listed
    (esp, clear), out = counts([(MOON, 0, "ip proto 50"), (MOON, 0, "icmp")],
                               lambda: ping(MOON, "192.168.0.2"))
    ok_ping = reached(out or "")
    (esp_w, clear_w), out_w = counts(
        [(MOON, 0, "ip proto 50"), (MOON, 0, "icmp")],
        lambda: ping(MOON, "192.168.0.150"))
    proof("moon, swanctl --list-sas:", listed)
    proof("moon to sun, 5 pings: %d ESP, %d ICMP on lan0" % (esp, clear),
          out or "")
    proof("moon to winnetou, 5 pings: %d ESP, %d ICMP on lan0"
          % (esp_w, clear_w), out_w or "")

    verdict([("moon loads host-host and installs its trap", ok_trap),
             ("the first ping brings the tunnel up", ok_up),
             ("the CHILD_SA is in tunnel mode", ok_tunnel),
             ("moon reaches sun", ok_ping),
             ("the pings to sun are ESP on lan0", esp > 0 and clear == 0),
             ("the pings to winnetou stay clear ICMP",
              reached(out_w or "") and esp_w == 0 and clear_w > 0)])
    story("""
the network is left up. Things to try:

the states of the kernel, mode tunnel:
cloonix cli %s ssh moon "ip xfrm state"

transport mode instead: add mode = transport to the child host-host of
both swanctl.conf, then on each:
cloonix cli %s ssh moon "swanctl --load-conns"
""" % (NET, NET))


main()
