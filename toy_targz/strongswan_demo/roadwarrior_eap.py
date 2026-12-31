#!/usr/bin/env python3
r"""roadwarrior_eap - Roadwarrior Case with EAP.

    ./roadwarrior_eap.py [net]     the net defaults to nemo

The fifth case of the Configuration Quickstart of strongSwan: the
roadwarriors have no certificate; moon proves who it is with its own and
asks each client for a password through EAP-MD5, the secrets of carol and
dave in the secrets section of moon. send_certreq = no on moon: a client
without a certificate is not asked for one. The swanctl.conf and the two
secrets are those of the page; winnetou, the CA, certifies moon only.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100, a password)
    10.1.0.10   10.1.0.1  192.168.0.1  +-- dave  (192.168.0.200, a password)
                                       +-- winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon; carol and dave get the CA certificate only,
         to check the certificate of moon.
  ACT 2  carol connects with her password; dave types his with one wrong
         letter: moon answers EAP failure and dave has no tunnel.
  ACT 3  dave loads the right password and connects; both reach alice.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "udp port 4500 and host 192.168.0.200"

  The IKE_AUTH exchanges of dave: the EAP rounds travel inside them,
  encrypted; the password itself never travels, only an MD5 of it and of
  the challenge of moon.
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
    ike_count, log_of, opening, ping, proof, put_any, reached, sas, swanctl,
    until, verdict)

HISTORY = """\
EAP, the Extensible Authentication Protocol, RFC 3748 of 2004, carries a
login over any link: PPP first, then 802.1X, then IKEv2, which runs it
inside IKE_AUTH (RFC 7296 section 2.16). EAP-MD5, type 4, is its oldest
method: the server sends a challenge, the client answers the MD5 of the
challenge and of its password.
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
    carol (password) --+
                       +==== moon (certificate, EAP-MD5) -- alice
    dave  (password) --+
  Roadwarriors log in with a password; a wrong one is refused.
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
      auth = eap-md5
    }
    children {
      rw {
        local_ts  = 10.1.0.0/16
      }
    }
    send_certreq = no
  }
}

secrets {
  eap-carol {
    id = carol@strongswan.org
    secret = Ar3etTnp
  }
  eap-dave {
    id = dave@strongswan.org
    secret = W7R0g3do
  }
}
"""
HOME_CONF = """\
connections {
  home {
    remote_addrs = moon.strongswan.org
    local {
      auth = eap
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

secrets {
  eap-WHO {
    id = WHO@strongswan.org
    secret = SECRET
  }
}
"""


def home(who, secret):
    return HOME_CONF.replace("WHO", who).replace("SECRET", secret)


def main():
    opening()
    hosts()
    forwarding(MOON)

    step("act 1: winnetou certifies moon; the roadwarriors get the CA only")
    ca_make()
    cert_make("moon", "moon.strongswan.org", "01")
    cert_give(MOON, ["moon"])
    cert_give(CAROL)
    cert_give(DAVE)
    hold()

    step("act 2: carol logs in; dave types a wrong password")
    charon_start(MOON, MOON_CONF)
    charon_start(CAROL, home(CAROL, "Ar3etTnp"))
    charon_start(DAVE, home(DAVE, "W7R0g3dX"))
    ok_carol = until(lambda: "carol@strongswan.org" in sas(MOON), 30, 1)
    ok_eap = "carol@strongswan.org" in log_of(MOON, "with EAP successful")
    ok_refused = until(lambda: "dave@strongswan.org" in log_of(
        MOON, "failed for peer"), 20, 1) and ike_count(sas(DAVE), "home") == 0
    proof("moon, the EAP of carol and of dave:",
          log_of(MOON, "EAP"))
    hold()

    step("act 3: dave loads the right password and connects")
    put_any(DAVE, "/etc/swanctl/swanctl.conf", home(DAVE, "W7R0g3do"))
    swanctl(DAVE, "--load-creds")
    init = swanctl(DAVE, "--initiate --child home --timeout 20")
    ok_dave = "completed successfully" in init
    (esp,), out_c = counts([(MOON, 0, "ip proto 50")],
                           lambda: ping(CAROL, "10.1.0.10"))
    out_d = ping(DAVE, "10.1.0.10")
    proof("dave, swanctl --initiate, the EAP rounds:", init)
    proof("moon, swanctl --list-sas:", sas(MOON))

    verdict([("carol connects with her password", ok_carol),
             ("moon authenticates carol by EAP", ok_eap),
             ("a wrong password: EAP failure, no tunnel for dave", ok_refused),
             ("dave connects with the right password", ok_dave),
             ("carol reaches alice", reached(out_c or "")),
             ("dave reaches alice", reached(out_d)),
             ("ESP on lan0", esp > 0)])
    story("""
the network is left up. Things to try:

the EAP rounds as moon logged them:
cloonix cli %s ssh moon "grep -E 'EAP|authentication' /var/log/charon.log"

carol again, through the IKE_AUTH log of swanctl:
cloonix cli %s ssh carol "swanctl --terminate --ike home; swanctl --initiate --child home"
""" % (NET, NET))


main()
