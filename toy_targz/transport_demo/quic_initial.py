#!/usr/bin/env python3
r"""quic_initial - the first QUIC packets: encrypted, and readable by anyone.

    ./quic_initial.py [net]     the net defaults to nemo

Every QUIC packet is encrypted, the first ones too, but the keys of the
Initial packets come from a public salt and from the destination connection
id the client puts in clear in its first packet, RFC 9001 section 5.2: any
box on the path derives them. curl fetches a page from HAProxy by HTTP/3;
web captures the exchange with tcpdump, and initial.py, a short program of
python, opens the Initial packets the way a middlebox would, and cannot
open any other.
https://www.rfc-editor.org/rfc/rfc9001#section-5.2

    client 10.0.0.1 ---- lan1 ---- web 10.0.0.2, haproxy udp 443
                                   tcpdump -w /root/quic.pcap udp port 443

  ACT 1  curl --http3-only fetches the page; tcpdump on web keeps every
         datagram of udp 443.
  ACT 2  initial.py derives the client and the server Initial keys from
         the destination connection id of the first packet, removes the
         header protection, decrypts: the ClientHello, its server name
         and its ALPN, the key shares; the cipher of the ServerHello.
  ACT 3  what stays closed: the Handshake packets and the short header
         packets, keyed by the Diffie-Hellman of the two hellos. The text
         of the page is in none of the captured bytes.

Image: transport_trixie (haproxy, curl, tcpdump, python3-cryptography)
Size:  2 containers, 1 lan

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf web eth0 sniff=on
    cloonix cli nemo sniff web eth0 --dump "udp port 443"

  The first datagram: a long header, version 1, a destination connection
  id of 8 bytes or more; the server name is in it, behind keys that the
  connection id gives. The webshark of lan1 opens it as initial.py does:
  tls.handshake.extensions_server_name.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, translib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from translib import (
    SERVER_NAME, certificate, install, json_of, opening, proof, put_any, say,
    until, verdict)

HISTORY = """\
The Initial keys of QUIC were argued over at the IETF from 2017: the
packets could not stay in clear, or middleboxes would grow to depend on
their fields and freeze the protocol, as they froze TCP; they could not be
truly secret before any key exchange. Martin Thomson and Sean Turner, editors
of RFC 9001 in 2021, settled for obfuscation: keys anyone derives, enough to
keep a box from reading by accident.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "haproxy curl python3 tcpdump openssl"

CLIENT, WEB = "client", "web"
ALL = (CLIENT, WEB)
WIRING = {
    CLIENT: [(0, "lan1", "10.0.0.1/24")],
    WEB: [(0, "lan1", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-240, 120), "lan1": (0, 120), WEB: (240, 120)}
ETHS = {(CLIENT, "eth0"): 90, (WEB, "eth0"): 270}
CARD = r"""
    client ---- lan1 ---- web: haproxy udp 443, tcpdump
  The Initial packets opened with keys the connection id gives.
"""

HAPROXY_CFG = """\
global
    limited-quic

defaults
    mode http
    timeout connect 5s
    timeout client 30s
    timeout server 30s

frontend web
    bind quic4@:443 ssl crt /etc/haproxy/site.pem alpn h3
    default_backend page

backend page
    server local 127.0.0.1:8080
"""
SECRET = "the-text-of-the-page-7c1f"
CIPHERS = {"0x1301": "TLS_AES_128_GCM_SHA256",
           "0x1302": "TLS_AES_256_GCM_SHA384",
           "0x1303": "TLS_CHACHA20_POLY1305_SHA256"}
GROUPS = {"0x001d": "x25519", "0x0017": "secp256r1", "0x0018": "secp384r1",
          "0x001e": "x448", "0x11ec": "X25519MLKEM768, post-quantum hybrid"}
PCAP = "/root/quic.pcap"


def main():
    opening()

    step("web: haproxy on udp 443, the page behind it")
    pem = certificate(WEB)
    ssh(WEB, "mkdir -p /etc/haproxy /srv/page; "
             "cat /root/cert.pem /root/key.pem > /etc/haproxy/site.pem")
    put_any(WEB, "/srv/page/index.html", SECRET + "\n")
    put_any(WEB, "/etc/haproxy/haproxy.cfg", HAPROXY_CFG)
    put_any(CLIENT, "/root/web.pem", pem)
    ssh(WEB, "cd /srv/page && nohup python3 -m http.server --bind 127.0.0.1 "
             "8080 </dev/null >/var/log/page.log 2>&1 &")
    ssh(WEB, "haproxy -D -f /etc/haproxy/haproxy.cfg")
    until(lambda: "443" in ssh(WEB, "ss -ulnH sport = 443", check=False),
          20, 1)
    install(WEB, "initial.py")
    hold()

    step("act 1: curl --http3-only, tcpdump on web")
    ssh(WEB, "rm -f %s; nohup tcpdump -i eth0 -U -w %s udp port 443 "
             "</dev/null >/var/log/tcpdump.log 2>&1 &" % (PCAP, PCAP))
    until(lambda: "listening" in ssh(WEB, "cat /var/log/tcpdump.log",
                                     check=False), 10, 0.5)
    page = ssh(CLIENT, "curl -sS --cacert /root/web.pem --resolve "
                       "%s:443:10.0.0.2 --http3-only https://%s/"
               % (SERVER_NAME, SERVER_NAME), check=False)
    ssh(WEB, "sleep 1; pkill -INT tcpdump; sleep 1", check=False)
    count = ssh(WEB, "tcpdump -r %s 2>/dev/null | wc -l" % PCAP,
                check=False).strip()
    proof("the page by HTTP/3:", page or "nothing")
    say("datagrams captured on udp 443: %s" % count)
    hold()

    step("act 2: the Initial packets opened with the connection id")
    got = json_of(WEB, "python3 /root/initial.py %s 443" % PCAP) or {}
    ch = got.get("client_hello", {})
    sh = got.get("server_hello", {})
    lines = ["destination connection id %s" % got.get("dcid")]
    for p in got.get("initial_packets", []):
        lines.append("Initial from the %-6s version %s, packet number %d, "
                     "%d bytes of CRYPTO"
                     % (p["from"], p["version"], p["pn"], p["crypto_bytes"]))
    proof("initial.py, the packets it opened:", "\n".join(lines))
    proof("the ClientHello, read from the capture:",
          "server name   %s\nALPN          %s\nkey shares    %s"
          % (ch.get("server_name"), ", ".join(ch.get("alpn", [])),
             ", ".join(GROUPS.get(g, g) for g in ch.get("key_shares", []))))
    say("the ServerHello: cipher %s" % CIPHERS.get(sh.get("cipher"),
                                                   sh.get("cipher")))
    hold()

    step("act 3: what the connection id does not open")
    found = ssh(WEB, "grep -ac %s %s" % (SECRET, PCAP), check=False).strip()
    say("packets these keys cannot open, Handshake and short header: %d"
        % got.get("closed_packets", 0))
    say("the text of the page in the capture: %s time(s)" % found)
    hold()

    verdict([("the page came by HTTP/3", page.strip() == SECRET),
             ("initial.py opened the Initial of the client and of the server",
              any(p["from"] == "client" for p in got.get("initial_packets", []))
              and any(p["from"] == "server"
                      for p in got.get("initial_packets", []))),
             ("the server name read from the capture is %s" % SERVER_NAME,
              ch.get("server_name") == SERVER_NAME),
             ("the ALPN offered is h3", "h3" in ch.get("alpn", [])),
             ("the cipher of the ServerHello is read",
              sh.get("cipher") in CIPHERS),
             ("the other packets stay closed", got.get("closed_packets", 0) > 0),
             ("the text of the page is in no captured byte", found == "0")])
    story("""
the network is left up. Things to try:

the capture, as tcpdump prints it
cloonix cli %s ssh web "tcpdump -r %s -n"
the same decoding on a new capture, a fetch of the client running meanwhile
cloonix cli %s ssh web "python3 /root/initial.py %s 443"
""" % (NET, PCAP, NET, PCAP))


main()
