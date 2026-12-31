#!/usr/bin/env python3
r"""mdns - names in .local with no DNS server: multicast DNS, and a conflict.

    ./mdns.py [net]     the net defaults to nemo

Multicast DNS, RFC 6762: a question for a name in .local goes to
224.0.0.251 port 5353, and the machine that owns the name answers it. No
server, no configuration: a printer, a laptop, a phone on the same lan
find each other by name. A name is claimed before it is used: avahi-daemon
probes the lan three times, and a machine that hears its name defended
takes another, h2-2 for h2. Four machines run avahi-daemon of Avahi; their
resolver asks it for .local through nss-mdns.
https://avahi.org

    h1 10.0.0.1 ---+
    h2 10.0.0.2 ---+--- lan1      avahi-daemon on each
    h3 10.0.0.3 ---+
    h4 10.0.0.4 ---+              h4 claims the name h2 too

  ACT 1  h1, h2, h3 up: h1 resolves h2.local and h3.local, avahi-resolve
         and getent alike, and pings h3.local.
  ACT 2  h4 up, configured with the name h2: its probes meet the answers
         of h2, it becomes h2-2; h2.local is still 10.0.0.2.
  ACT 3  the reverse: avahi-resolve -a 10.0.0.4 gives h2-2.local.

Image: housekeeping_trixie (avahi-daemon, avahi-utils, libnss-mdns)
Size:  4 containers, 1 lan

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf h1 eth0 sniff=on
    cloonix cli nemo sniff h1 eth0 --dump "udp port 5353"

  A query for h3.local from 10.0.0.1 to 224.0.0.251, then the answer of
  h3, to the group too, its address in the A record, the cache-flush bit
  set: every listener updates its cache from it.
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
from hklib import avahi_up, opening, ping, proof, say, until, verdict

HISTORY = """\
Stuart Cheshire at Apple wrote multicast DNS and DNS service discovery from
2000, the successors of AppleTalk naming, shipped as Rendezvous in 2002
then Bonjour; the IETF published them as RFC 6762 and 6763 in 2013. Avahi,
started by Lennart Poettering and Trent Lloyd in 2004, is their
implementation on Linux.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "avahi-daemon avahi-resolve dbus-daemon"

H1, H2, H3, H4 = "h1", "h2", "h3", "h4"
ALL = (H1, H2, H3, H4)
WIRING = {
    H1: [(0, "lan1", "10.0.0.1/24")],
    H2: [(0, "lan1", "10.0.0.2/24")],
    H3: [(0, "lan1", "10.0.0.3/24")],
    H4: [(0, "lan1", "10.0.0.4/24")],
}
GATEWAY = {}
LAYOUT = {H1: (-260, 40), H2: (-260, 200), "lan1": (0, 120),
          H3: (260, 40), H4: (260, 200)}
ETHS = {(H1, "eth0"): 120, (H2, "eth0"): 60, (H3, "eth0"): 240,
        (H4, "eth0"): 300}
CARD = r"""
    h1, h2, h3, h4 -- lan1      avahi-daemon on each
  Names in .local with no server; h4 claims h2 and becomes h2-2.
"""


def resolve(node, name):
    out = ssh(node, "avahi-resolve -4 -n %s" % name, check=False).split()
    return out[1] if len(out) == 2 else None


def main():
    opening()

    step("act 1: avahi-daemon on h1, h2, h3")
    in_parallel(lambda n: avahi_up(n, n), [H1, H2, H3], "avahi")
    got = {}
    until(lambda: all(resolve(H1, "%s.local" % n) for n in (H2, H3)), 15, 1)
    for n in (H2, H3):
        got[n] = resolve(H1, "%s.local" % n)
        say("h1, avahi-resolve -n %s.local: %s" % (n, got[n]))
    nss = ssh(H1, "getent hosts h3.local", check=False).split()
    say("h1, getent hosts h3.local, by nss-mdns: %s"
        % (nss[0] if nss else "nothing"))
    pinged = ping(H1, "h3.local", 3)
    proof("h1, ping h3.local:", "\n".join(
        l for l in pinged.split("\n") if l.startswith("PING")
        or "packet loss" in l))
    hold()

    step("act 2: h4 up, configured with the name h2")
    avahi_up(H4, H2)
    log = ssh(H4, "cat /var/log/avahi.log", check=False)
    proof("h4, the log of avahi-daemon:", "\n".join(
        l for l in log.split("\n") if "conflict" in l.lower()
        or "Host name is" in l))
    still = resolve(H1, "h2.local")
    say("h1, avahi-resolve -n h2.local: %s" % still)
    hold()

    step("act 3: the reverse, by address")
    rev = ssh(H1, "avahi-resolve -a 10.0.0.4", check=False).split()
    say("h1, avahi-resolve -a 10.0.0.4: %s" % (rev[1] if len(rev) == 2
                                              else "nothing"))
    two = resolve(H1, "h2-2.local")
    hold()

    verdict([("h2.local is 10.0.0.2", got.get(H2) == "10.0.0.2"),
             ("h3.local is 10.0.0.3", got.get(H3) == "10.0.0.3"),
             ("the resolver of h1 finds h3.local", nss[:1] == ["10.0.0.3"]),
             ("h1 pings h3.local", " 0% packet loss" in pinged),
             ("h4 met the conflict and took h2-2",
              "Host name is h2-2.local" in log),
             ("h2.local is still 10.0.0.2", still == "10.0.0.2"),
             ("10.0.0.4 is h2-2.local", rev[1:] == ["h2-2.local"]
              and two == "10.0.0.4")])
    story("""
the network is left up. Things to try:

every name and service of the lan, as avahi caches them
cloonix cli %s ssh h1 "avahi-browse -art"
h2 leaves: its goodbye removes h2.local from every cache
cloonix cli %s ssh h2 "pkill avahi-daemon"
cloonix cli %s ssh h1 "avahi-resolve -n h2.local"
""" % (NET, NET, NET))


main()
