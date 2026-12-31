#!/usr/bin/env python3
r"""dnssd - services that announce themselves: DNS-SD over multicast DNS.

    ./dnssd.py [net]     the net defaults to nemo

DNS service discovery, RFC 6763, is ordinary DNS records sent by multicast
DNS: a PTR from the type of service, _http._tcp.local, to the instances; an
SRV giving the host and the port of each; a TXT with its parameters. A
client browses a type and gets every instance on the lan, with what it
needs to use it; nobody typed an address. h2 publishes its web site with a
service file of avahi-daemon; h3 publishes a printer with avahi-publish;
h1 browses, then uses what it found. When h3 withdraws its printer, its
goodbye, the same records with a time-to-live of zero, removes it from
every cache at once.
https://www.rfc-editor.org/rfc/rfc6763

    h1 10.0.0.1 ---+             the client: avahi-browse
    h2 10.0.0.2 ---+--- lan1     _http._tcp, port 8080, path=/hello.html
    h3 10.0.0.3 ---+             _ipp._tcp, port 631, rp=queue

  ACT 1  h2 and h3 publish; h1 runs avahi-browse -artpk: both instances, with
         host, address, port and TXT.
  ACT 2  h1 fetches the page at the address, the port and the path it was
         given.
  ACT 3  h3 withdraws its printer: h1 browses again, the printer is gone,
         the site is still there.

Image: housekeeping_trixie (avahi-daemon, avahi-utils, curl, python3)
Size:  3 containers, 1 lan

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf h1 eth0 sniff=on
    cloonix cli nemo sniff h1 eth0 --dump "udp port 5353"

  The answer of h2 to the browse: a PTR for _http._tcp.local, with its SRV,
  its TXT and its A in the additional section, all in one packet.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, hklib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, in_parallel, ssh, step, story
from hklib import avahi_up, opening, proof, put_any, say, until, verdict

HISTORY = """\
Service discovery came with multicast DNS, from Stuart Cheshire at Apple:
the printers of a Macintosh network found themselves again over IP, Bonjour
in 2002, then the shared music and screens of every home. RFC 6763 of 2013
made it a standard of the IETF; Avahi brought it to Linux in 2004.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "avahi-daemon avahi-browse avahi-publish curl python3"

H1, H2, H3 = "h1", "h2", "h3"
ALL = (H1, H2, H3)
WIRING = {
    H1: [(0, "lan1", "10.0.0.1/24")],
    H2: [(0, "lan1", "10.0.0.2/24")],
    H3: [(0, "lan1", "10.0.0.3/24")],
}
GATEWAY = {}
LAYOUT = {H1: (-260, 120), "lan1": (0, 120), H2: (260, 40), H3: (260, 200)}
ETHS = {(H1, "eth0"): 90, (H2, "eth0"): 240, (H3, "eth0"): 300}
CARD = r"""
    h1 -- lan1 -- h2 _http._tcp, h3 _ipp._tcp
  Browse a type, get host, port and TXT, use it; a goodbye withdraws it.
"""
SERVICE = """\
<?xml version="1.0" standalone="no"?>
<!DOCTYPE service-group SYSTEM "avahi-service.dtd">
<service-group>
  <name>h2 web site</name>
  <service>
    <type>_http._tcp</type>
    <port>8080</port>
    <txt-record>path=/hello.html</txt-record>
  </service>
</service-group>
"""
PAGE = "found without an address\n"


def browse():
    """{(name, type): (host, address, port, txt)} of avahi-browse on h1."""
    out = ssh(H1, "avahi-browse -artpk", check=False)
    got = {}
    for line in out.split("\n"):
        f = line.split(";")
        if len(f) >= 10 and f[0] == "=" and f[2] == "IPv4":
            got[(f[3].replace("\\032", " "), f[4])] = (f[6], f[7], f[8],
                                                      f[9].strip('"'))
    return got


def main():
    opening()

    step("act 1: h2 and h3 publish, h1 browses")
    in_parallel(lambda n: avahi_up(n, n), list(ALL), "avahi")
    ssh(H2, "mkdir -p /srv/site")
    put_any(H2, "/srv/site/hello.html", PAGE)
    ssh(H2, "cd /srv/site && nohup python3 -m http.server 8080 "
            "</dev/null >/var/log/site.log 2>&1 &")
    put_any(H2, "/etc/avahi/services/site.service", SERVICE)
    ssh(H3, "nohup avahi-publish -s 'h3 printer' _ipp._tcp 631 rp=queue "
            "</dev/null >/var/log/publish.log 2>&1 &")
    until(lambda: len(browse()) >= 2, 20, 1)
    found = browse()
    proof("h1, avahi-browse -artpk, the instances resolved:", "\n".join(
        "%s, %s: host %s, address %s, port %s, %s" % (k + v)
        for k, v in sorted(found.items())))
    hold()

    step("act 2: h1 uses what it found")
    web = found.get(("h2 web site", "_http._tcp"))
    page = ""
    if web:
        path = web[3].split("=", 1)[1] if "=" in web[3] else "/"
        page = ssh(H1, "curl -sS http://%s:%s%s" % (web[1], web[2], path),
                   check=False)
        say("h1, curl http://%s:%s%s: %s" % (web[1], web[2], path,
                                             page.strip()))
    hold()

    step("act 3: h3 withdraws its printer")
    ssh(H3, "pkill avahi-publish")
    gone = until(lambda: ("h3 printer", "_ipp._tcp") not in browse(), 10, 1)
    after = browse()
    proof("h1, avahi-browse -artpk:", "\n".join(
        "%s, %s" % k for k in sorted(after)) or "nothing")
    hold()

    verdict([("h1 found the site of h2 at 10.0.0.2 port 8080",
              bool(web) and web[1:3] == ("10.0.0.2", "8080")),
             ("h1 found the printer of h3 at 10.0.0.3 port 631",
              found.get(("h3 printer", "_ipp._tcp"), ())[1:3]
              == ("10.0.0.3", "631")),
             ("the TXT of the site gave the path", bool(web)
              and web[3] == "path=/hello.html"),
             ("the page came from what was found", page == PAGE),
             ("the printer withdrawn is gone", gone),
             ("the site is still there",
              ("h2 web site", "_http._tcp") in after)])
    story("""
the network is left up. Things to try:

the services of the lan, every type
cloonix cli %s ssh h1 "avahi-browse -at"
a service published by hand, then browsed
cloonix cli %s ssh h3 "nohup avahi-publish -s files _sftp-ssh._tcp 22 </dev/null >/dev/null 2>&1 &"
cloonix cli %s ssh h1 "avahi-browse -rt _sftp-ssh._tcp"
""" % (NET, NET, NET))


main()
