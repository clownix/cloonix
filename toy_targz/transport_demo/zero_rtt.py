#!/usr/bin/env python3
r"""zero_rtt - 0-RTT: the second visit sends its request in the first packet.

    ./zero_rtt.py [net]     the net defaults to nemo

At the end of a first connection the server gives the client a session
ticket. On the next visit the client resumes that session and, in the same
flight as its ClientHello, sends its request encrypted with keys derived
from the ticket: 0-RTT, RFC 9001 section 4.6. The answer comes one round
trip sooner. The price: anyone who captured those packets can send them
again, and the server takes the request twice, so a server accepts in
0-RTT only what is safe to repeat, a GET. The server is aioquic, the
client quicdemo.py, across a cable of 50 ms each way.
https://www.rfc-editor.org/rfc/rfc9001#section-4.6

    client 10.0.0.1 -- lanA -- [cable 50 ms each way] -- lanB -- server 10.0.0.2
                                                       HTTP/3 udp 443 (aioquic)

  ACT 1  a first visit, no ticket: the handshake, then the request; the
         first byte after two round trips. The ticket is kept.
  ACT 2  a second visit with the ticket: the request rides with the
         ClientHello, the server takes it before the handshake ends; the
         first byte after one round trip.
  ACT 3  the ticket thrown away: two round trips again.

Image: transport_trixie (python3-aioquic)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth0 sniff=on
    cloonix cli nemo sniff server eth0 --dump "udp port 443"

  On the second visit, the first datagram of the client holds two QUIC
  packets: the Initial, then a long header packet of type 0-RTT, the
  request inside; the webshark opens it with the secrets quicdemo.py
  sends: quic.long.packet_type == 1.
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
    cable, cable_set, certificate, install, json_of, opening, proof, put_any,
    until, verdict)

HISTORY = """\
Session resumption came with SSL 3.0 in 1996; sending data in the first
flight came from Google's QUIC crypto of 2013, Adam Langley and Wan-Teh Chang,
then from TLS 1.3, RFC 8446 of Eric Rescorla in 2018, as early data. The
warning came with it: early data has no protection against replay.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3"

CLIENT, SERVER, CABLE = "client", "server", "cable"
ALL = (CLIENT, SERVER)
WIRING = {
    CLIENT: [(0, "lanA", "10.0.0.1/24")],
    SERVER: [(0, "lanB", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-360, 120), "lanA": (-180, 120), CABLE: (0, 120),
          "lanB": (180, 120), SERVER: (360, 120)}
ETHS = {(CLIENT, "eth0"): 90, (SERVER, "eth0"): 270,
        (CABLE, "A"): 270, (CABLE, "B"): 90}
CARD = r"""
    client -- [ 50 ms each way ] -- server, HTTP/3
  Visit with a ticket: the request in the first flight, one round trip.
"""
RTT = 100
GET = ("python3 /root/quicdemo.py get 10.0.0.2 443 /index.html /root/page "
       "/root/ticket")


def visit(what):
    got = json_of(CLIENT, GET) or {}
    proof("%s:" % what,
          "first byte after %s ms, session resumed %s, early data accepted %s"
          % (got.get("first_byte_ms"), got.get("resumed"),
             got.get("early_data")))
    return got


def main():
    opening()
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=50)

    step("server: aioquic, HTTP/3 on udp 443")
    certificate(SERVER)
    install(SERVER, "quicdemo.py")
    install(CLIENT, "quicdemo.py")
    ssh(SERVER, "mkdir -p /srv/page")
    put_any(SERVER, "/srv/page/index.html", "one round trip sooner\n")
    ssh(SERVER, "nohup python3 /root/quicdemo.py serve /root/cert.pem "
                "/root/key.pem 443 /srv/page /var/log/quic.log "
                "</dev/null >/var/log/quic.out 2>&1 &")
    until(lambda: "443" in ssh(SERVER, "ss -ulnH sport = 443", check=False),
          20, 1)
    ssh(CLIENT, "ping -c 2 -W 1 10.0.0.2 >/dev/null; rm -f /root/ticket",
        check=False)
    hold()

    step("act 1: a first visit, no ticket")
    one = visit("first visit")
    ticket = ssh(CLIENT, "test -s /root/ticket && echo kept", check=False)
    hold()

    step("act 2: a second visit, with the ticket")
    two = visit("second visit")
    log = ssh(SERVER, "cat /var/log/quic.log", check=False)
    proof("server, /var/log/quic.log:", log)
    hold()

    step("act 3: the ticket thrown away")
    ssh(CLIENT, "rm -f /root/ticket")
    three = visit("third visit, no ticket")
    hold()

    early = [l for l in log.split("\n") if '"get"' in l]
    first = lambda v: v.get("first_byte_ms") or 1e9
    verdict([("the first visit: a full handshake",
              one.get("status") == "200" and one.get("resumed") is False),
             ("a session ticket was kept", "kept" in ticket),
             ("the second visit: resumed, early data accepted",
              two.get("resumed") is True and two.get("early_data") is True),
             ("the server took the request before its handshake ended",
              len(early) == 2 and '"early": true' in early[1]),
             ("the second visit: half a round trip sooner at least",
              first(two) <= first(one) - RTT / 2),
             ("no ticket: back to the full handshake",
              three.get("resumed") is False and
              first(three) >= first(two) + RTT / 2)])
    story("""
the network is left up. Things to try:

a visit with the ticket of the last one
cloonix cli %s ssh client "%s"
""" % (NET, GET))


main()
