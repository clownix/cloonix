#!/usr/bin/env python3
r"""certificates - Certificates Quickstart.

    ./certificates.py [net]     the net defaults to nemo

The Certificates Quickstart of strongSwan, command by command, on winnetou,
the CA of the strongSwan test environment: an Ed25519 key and the
self-signed certificate of the CA, a key and a PKCS#10 request for moon,
the certificate the CA issues from it with serial 01, the same for carol
and dave, an empty CRL, then a new CRL that revokes the certificate of dave
for key compromise. moon loads that CRL: carol connects, dave is refused.
The connections are those of the Roadwarrior Case of the Configuration
Quickstart.
https://docs.strongswan.org/docs/latest/pki/pkiQuickstart.html

    alice -- lan1 -- moon -- lan0 --+-- carol (192.168.0.100), serial 02
    10.1.0.10   10.1.0.1  192.168.0.1  +-- dave  (192.168.0.200), serial 03
              serial 01                +-- winnetou (192.168.0.150), the CA

  ACT 1  the CA: pki --gen --type ed25519, pki --self --ca, its print.
  ACT 2  moon: a key, a request with its subjectAltName, the certificate
         issued from the request; carol and dave the same.
  ACT 3  pki --signcrl: an empty CRL, then dave revoked, key compromise.
  ACT 4  moon loads the CRL from /etc/swanctl/x509crl: carol connects and
         reaches alice, dave is refused, his certificate revoked.

Image: strongswan_trixie (strongswan)
Size:  5 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf moon eth0 sniff=on
    cloonix cli nemo sniff moon eth0 --dump "udp port 4500 and host 192.168.0.200"

  The IKE_AUTH of dave: his certificate goes to moon, moon finds its serial
  in the CRL and answers AUTHENTICATION_FAILED.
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
    CA, CA_DIR, ca_make, cert_give, cert_make, charon_start, forwarding, hosts,
    ike_count, log_of, opening, ping, pki_print, proof, reached, sas, until,
    verdict)

HISTORY = """\
X.509 came from the ITU-T in 1988; its version 3, with extensions such as
subjectAltName, in 1996, and RFC 5280 of 2008 profiles it and its
certificate revocation lists for the internet. Ed25519, the signature of
Daniel J. Bernstein and his co-authors published in 2011, became RFC 8032 in
2017 and an algorithm of X.509 certificates in RFC 8410 in 2018.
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
    winnetou: CA -> moon 01, carol 02, dave 03 -> CRL: 03 revoked
    carol ==== moon -- alice      dave -X- moon
  A CA, its certificates, and a revocation list that locks one out.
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

    step("act 1: the CA, an Ed25519 key and its self-signed certificate")
    ca_make()
    ca = pki_print("strongswanCert.pem")
    ok_ca = "self-signed" in ca and "CA" in ca
    proof("winnetou, pki --print --in strongswanCert.pem:", ca)
    hold()

    step("act 2: moon, carol, dave: a key, a request, a certificate")
    cert_make("moon", "moon.strongswan.org", "01")
    cert_make("carol", "carol@strongswan.org", "02")
    cert_make("dave", "dave@strongswan.org", "03")
    moon = pki_print("moonCert.pem")
    ok_moon = ("serial:    01" in moon and "altNames:  moon.strongswan.org" in moon
               and "strongSwan Root CA" in moon)
    proof("winnetou, pki --print --in moonCert.pem:", moon)
    hold()

    step("act 3: an empty CRL, then dave revoked for key compromise")
    ssh(CA, "cd %s && pki --signcrl --cacert strongswanCert.pem --cakey "
            "strongswanKey.pem --lifetime 30 > strongswan.crl" % CA_DIR)
    ssh(CA, "cd %s && pki --signcrl --cacert strongswanCert.pem --cakey "
            "strongswanKey.pem --lifetime 30 --lastcrl strongswan.crl "
            "--reason key-compromise --cert daveCert.pem > new.crl" % CA_DIR)
    crl = pki_print("new.crl", crl=True)
    ok_crl = "1 revoked certificate" in crl and "03:" in crl and \
        "key compromise" in crl
    proof("winnetou, pki --print --type crl --in new.crl:", crl)
    hold()

    step("act 4: moon loads the CRL; carol connects, dave is refused")
    cert_give(MOON, ["moon"])
    cert_give(CAROL, ["carol"])
    cert_give(DAVE, ["dave"])
    # a CRL of pki is DER, binary: base64 on the way
    ssh(MOON, "echo %s | base64 -d > /etc/swanctl/x509crl/strongswan.crl"
        % ssh(CA, "base64 -w0 %s/new.crl" % CA_DIR).strip())
    loaded = charon_start(MOON, MOON_CONF)
    ok_loaded = any(l.startswith("loaded") and "strongswan.crl" in l
                    for l in loaded.split("\n"))
    in_parallel(lambda who: charon_start(who, HOME_CONF.replace("WHO", who)),
                [CAROL, DAVE], "charon_start")
    ok_carol = until(lambda: "carol@strongswan.org" in sas(MOON), 30, 1)
    ok_dave = until(lambda: "revoked" in log_of(MOON, "revoked"), 20, 1) and \
        ike_count(sas(DAVE), "home") == 0
    out = ping(CAROL, "10.1.0.10")
    proof("moon, swanctl --load-all:", loaded)
    proof("moon, what it says of the certificate of dave:",
          log_of(MOON, "revoked"))

    verdict([("the CA certificate is self-signed", ok_ca),
             ("moon gets serial 01, its subjectAltName, from the CA", ok_moon),
             ("the new CRL revokes serial 03 for key compromise", ok_crl),
             ("moon loads the CRL", ok_loaded),
             ("carol connects", ok_carol),
             ("dave is refused, his certificate revoked", ok_dave),
             ("carol reaches alice", reached(out))])
    story("""
the network is left up. Things to try:

the CRL and the certificates moon holds:
cloonix cli %s ssh moon "swanctl --list-certs"

the CRL as moon holds it:
cloonix cli %s ssh moon "pki --print --type crl --in /etc/swanctl/x509crl/strongswan.crl"
""" % (NET, NET))


main()
