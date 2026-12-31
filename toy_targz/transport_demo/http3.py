#!/usr/bin/env python3
r"""http3 - HTTP/3: one round trip less than HTTP/2.

    ./http3.py [net]     the net defaults to nemo

HAProxy, the load balancer in front of a large part of the web, serves one
site twice on web: HTTP/2 over TLS over TCP on tcp 443, HTTP/3 over QUIC on
udp 443, the page behind it from a python server on 127.0.0.1:8080. Its
replies carry the header Alt-Svc: h3=":443", the way a site tells a client
that HTTP/3 is there. curl fetches the page across a cable of 50 ms each
way, a round trip of 100 ms, and times it.
https://docs.haproxy.org/3.0/configuration.html#limited-quic

    client 10.0.0.1 -- lanA -- [cable] -- lanB -- web 10.0.0.2
                         50 ms each way      haproxy tcp 443, udp 443

  ACT 1  curl --http2: TCP handshake, then TLS 1.3, then the request: the
         first byte comes after three round trips. The Alt-Svc header goes
         into the cache file of curl.
  ACT 2  curl again, told nothing but its Alt-Svc cache: it takes HTTP/3.
  ACT 3  curl --http3-only, timed: QUIC carries the transport and the TLS
         handshake in the same packets, the first byte comes after two
         round trips.

Image: transport_trixie (haproxy, curl, python3)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf web eth0 sniff=on
    cloonix cli nemo sniff web eth0 --dump "udp port 443"

  The first datagram of the client, 1200 bytes at least: a long header
  Initial packet, the ClientHello inside, padded so that a server may
  answer three times as much before the address is proved.

Important
  HAProxy of trixie is built with the OpenSSL compatibility layer of QUIC:
  its configuration needs "limited-quic", and it does no 0-RTT.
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
    SERVER_NAME, cable, cable_set, certificate, opening, proof, put_any, say,
    until, verdict)

HISTORY = """\
QUIC began at Google in 2012, Jim Roskind's design for carrying the web over
UDP, so that a new transport could be deployed in a browser and a server
without waiting for the kernels and the middleboxes of the world. The IETF
rewrote it from 2016, Jana Iyengar and Martin Thomson the editors of RFC 9000
in 2021; HTTP/3, RFC 9114, is HTTP over it. HAProxy, written by Willy Tarreau
from 2000, serves it since its version 2.6.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "haproxy curl python3 openssl"

CLIENT, WEB, CABLE = "client", "web", "cable"
ALL = (CLIENT, WEB)
WIRING = {
    CLIENT: [(0, "lanA", "10.0.0.1/24")],
    WEB: [(0, "lanB", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-360, 120), "lanA": (-180, 120), CABLE: (0, 120),
          "lanB": (180, 120), WEB: (360, 120)}
ETHS = {(CLIENT, "eth0"): 90, (WEB, "eth0"): 270,
        (CABLE, "A"): 270, (CABLE, "B"): 90}
CARD = r"""
    client -- [ 50 ms each way ] -- web: haproxy, tcp 443 and udp 443
  The same page by HTTP/2 then by HTTP/3, timed: one round trip less.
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
    bind :443 ssl crt /etc/haproxy/site.pem alpn h2,http/1.1
    bind quic4@:443 ssl crt /etc/haproxy/site.pem alpn h3
    http-response set-header alt-svc "h3=\\":443\\"; ma=600"
    default_backend page

backend page
    server local 127.0.0.1:8080
"""
PAGE = "hello over the long cable\n"
RTT = 100
CURL = "curl -sS --cacert /root/web.pem --resolve %s:443:10.0.0.2" % SERVER_NAME
TIMES = ("-o /dev/null -w '%{http_version} %{time_connect} "
         "%{time_appconnect} %{time_starttransfer}\\n'")
URL = "https://%s/index.html" % SERVER_NAME


def timed(flag, times=3):
    """[version, connect, tls, first byte] in ms of the fastest of three
    fetches; None when curl got nothing."""
    best = None
    for _ in range(times):
        out = ssh(CLIENT, "%s %s %s %s" % (CURL, flag, TIMES, URL),
                  check=False).split()
        if len(out) != 4:
            continue
        got = [out[0]] + [round(float(x) * 1000) for x in out[1:]]
        if best is None or got[3] < best[3]:
            best = got
    return best


def main():
    opening()
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=50)

    step("web: the page on 127.0.0.1:8080, haproxy in front of it")
    pem = certificate(WEB)
    ssh(WEB, "mkdir -p /etc/haproxy /srv/page; "
             "cat /root/cert.pem /root/key.pem > /etc/haproxy/site.pem")
    put_any(WEB, "/srv/page/index.html", PAGE)
    put_any(WEB, "/etc/haproxy/haproxy.cfg", HAPROXY_CFG)
    put_any(CLIENT, "/root/web.pem", pem)
    ssh(WEB, "cd /srv/page && nohup python3 -m http.server --bind 127.0.0.1 "
             "8080 </dev/null >/var/log/page.log 2>&1 &")
    ssh(WEB, "haproxy -c -f /etc/haproxy/haproxy.cfg")
    ssh(WEB, "haproxy -D -f /etc/haproxy/haproxy.cfg")
    up = until(lambda: "443" in ssh(WEB, "ss -ulnH sport = 443", check=False),
               20, 1)
    features = ssh(CLIENT, "curl -V", check=False)
    if "HTTP3" not in features:
        raise RuntimeError("the curl of this image has no HTTP3 feature:\n%s"
                           % features)
    proof("curl -V, its features:", [l for l in features.split("\n")
                                     if l.startswith("Features")][0])
    ssh(CLIENT, "ping -c 2 -W 1 10.0.0.2 >/dev/null", check=False)
    hold()

    step("act 1: HTTP/2 over TLS over TCP, across 100 ms of round trip")
    ssh(CLIENT, "rm -f /root/altsvc.txt")
    h2 = timed("--http2")
    got2 = ssh(CLIENT, "%s --http2 --alt-svc /root/altsvc.txt -D - "
                       "-o /dev/null %s" % (CURL, URL), check=False)
    cache = ssh(CLIENT, "cat /root/altsvc.txt", check=False)
    if h2:
        proof("curl --http2, the fastest of three, in ms:",
              "version %s, tcp connected %d, tls done %d, first byte %d"
              % tuple(h2))
    proof("the reply, its Alt-Svc header:", "\n".join(
        l for l in got2.split("\n")
        if l.lower().startswith(("http/", "alt-svc"))))
    proof("/root/altsvc.txt, the Alt-Svc cache of curl:", cache)
    hold()

    step("act 2: curl again, with nothing but its Alt-Svc cache")
    out = ssh(CLIENT, "%s --alt-svc /root/altsvc.txt %s %s" % (CURL, TIMES, URL),
              check=False).split()
    upgraded = bool(out) and out[0] == "3"
    proof("curl --alt-svc /root/altsvc.txt, the version it spoke:",
          out[0] if out else "nothing")
    hold()

    step("act 3: HTTP/3 over QUIC, the same page, the same cable")
    h3 = timed("--http3-only")
    page3 = ssh(CLIENT, "%s --http3-only %s" % (CURL, URL), check=False)
    if h3:
        proof("curl --http3-only, the fastest of three, in ms:",
              "version %s, quic connected %d, tls done %d, first byte %d"
              % tuple(h3))
    if h2 and h3:
        say("first byte: HTTP/2 %d ms, HTTP/3 %d ms, a round trip is %d ms"
            % (h2[3], h3[3], RTT))
    hold()

    verdict([("haproxy listens on udp 443", up),
             ("the page by HTTP/2", bool(h2) and h2[0] == "2"),
             ("the reply offers h3 in Alt-Svc", "h3=\":443\"" in got2),
             ("curl keeps it in its Alt-Svc cache", "h3" in cache),
             ("with that cache alone curl speaks HTTP/3", upgraded),
             ("the page by HTTP/3", bool(h3) and h3[0] == "3"
              and page3 == PAGE),
             ("HTTP/2: the first byte after three round trips at least",
              bool(h2) and h2[3] >= 2.7 * RTT),
             ("HTTP/3: half a round trip sooner at least",
              bool(h2) and bool(h3) and h3[3] <= h2[3] - RTT / 2)])
    story("""
the network is left up. Things to try:

the same fetch, verbose: the QUIC handshake as curl tells it
cloonix cli %s ssh client "%s -v --http3-only %s"
2%% lost on the cable, then the two versions again
cloonix cli %s cnf cable B2A loss=200
""" % (NET, CURL, URL, NET))


main()
