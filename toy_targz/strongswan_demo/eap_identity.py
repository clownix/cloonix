#!/usr/bin/env python3
r"""eap_identity - Roadwarrior Case with EAP Identity.

    ./eap_identity.py [net]     the net defaults to nemo

The sixth case of the Configuration Quickstart of strongSwan: the identity
a roadwarrior gives in IKE, its IPv4 address by default, is not its login;
moon asks for the login inside EAP, with an EAP-Identity request
(eap_id = %any), then checks the password of that login with EAP-MD5. The
secrets of moon are keyed by the logins carol and dave. The swanctl.conf
are those of the page; winnetou, the CA, certifies moon only.
https://docs.strongswan.org/docs/latest/config/quickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100, login carol)
    10.1.0.10   10.1.0.1  192.168.0.1  +-- dave  (192.168.0.200, login dave)
                                       +-- winnetou (192.168.0.150), the CA

  ACT 1  winnetou certifies moon; the roadwarriors get the CA certificate.
  ACT 2  carol and dave connect with no id: their IKE identities are their
         addresses; inside EAP they answer carol and dave, and moon lists
         each SA with both identities.
  ACT 3  both reach alice through their tunnels.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "udp port 4500 and host 192.168.0.100"

  The extra IKE_AUTH round of carol: the EAP-Identity request of moon and
  her answer, encrypted inside IKE, before the MD5 challenge.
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
    ca_make, cert_give, cert_make, charon_start, forwarding, hosts,
    ike_count, opening, ping, proof, reached, sas, until, verdict)

HISTORY = """\
EAP-Identity, type 1 of RFC 3748, is the first round of most EAP logins:
the server asks who is there and the client gives the name its password
belongs to. Between a laptop and a company VPN, that login is the one of
the user, while the IKE identity can stay the address of the machine.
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
    192.168.0.100, login carol --+
                                 +==== moon (EAP-Identity, EAP-MD5) -- alice
    192.168.0.200, login dave  --+
  The login is asked inside EAP, not taken from the IKE identity.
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
      eap_id = %any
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
    id = carol
    secret = Ar3etTnp
  }
  eap-dave {
    id = dave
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
      eap_id = WHO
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
    id = WHO
    secret = SECRET
  }
}
"""
SECRETS = {CAROL: "Ar3etTnp", DAVE: "W7R0g3do"}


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

    step("act 2: carol and dave connect, their logins asked inside EAP")
    charon_start(MOON, MOON_CONF)
    in_parallel(lambda who: charon_start(who, HOME_CONF.replace(
        "WHO", who).replace("SECRET", SECRETS[who])), [CAROL, DAVE],
        "charon_start")
    ok_two = until(lambda: ike_count(sas(MOON), "rw") == 2, 30, 1)
    listed = sas(MOON)
    ok_ike = ("remote '192.168.0.100'" in listed and
              "remote '192.168.0.200'" in listed)
    ok_eap = "EAP: 'carol'" in listed and "EAP: 'dave'" in listed
    proof("moon, swanctl --list-sas, the IKE identity then the EAP one:",
          listed)
    hold()

    step("act 3: both reach alice")
    out_c = ping(CAROL, "10.1.0.10")
    out_d = ping(DAVE, "10.1.0.10")
    proof("carol to alice:", out_c)

    verdict([("moon holds two instances of rw", ok_two),
             ("their IKE identities are their addresses", ok_ike),
             ("their EAP identities are carol and dave", ok_eap),
             ("carol reaches alice", reached(out_c)),
             ("dave reaches alice", reached(out_d))])
    story("""
the network is left up. Things to try:

the EAP-Identity round, then EAP-MD5, as moon logged them:
cloonix cli %s ssh moon "grep -E 'EAP' /var/log/charon.log"
""" % NET)


main()
