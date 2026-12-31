#!/usr/bin/env python3
r"""internet - a home on the internet: geostationary, medium and low orbits.

    ./internet.py [net]            the net defaults to nemo

One sat, a gateway and one terminal; a web server behind the gateway
stands for the internet, a home behind the terminal; one subnet::

                           web 10.0.0.1
                              |
                            lan_gw
                              |
                              G1
                         [ sat sat1 ]
                              T1
                              |
                           lan_st1
                              |
                            home
                          10.0.0.11

Where no cable goes, a dish on the roof reaches a gateway, a big antenna
on a site joined to the internet by fibre. The light takes 120 ms to
cross 35 786 km: what the distance to the satellite does to a ping and
to a download is the subject of this demo.

  ACT 1  geostationary orbit, 35 786 km, 125 ms a crossing: half a
         second a ping; a file of 1 MB takes about ten round trips of TCP.
  ACT 2  bandwidth on demand: no rate reserved for the home, cra=0. A
         packet after a silence waits for the request of its terminal
         and the grant of the gateway; a stream rides the grant.
  ACT 3  medium orbit, 8 062 km, 30 ms a crossing: a ping in 140 ms.
  ACT 4  low orbit, 550 km, 4 ms a crossing: a ping in 40 ms, the frames
         of the sat now the larger part of it; the same file many times
         faster.

Image: proxy_trixie (nginx and curl)
Size:  2 containers, 2 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The handshake of TCP and the request of the file, on the wire of the
  home: the SYN, then the SYN-ACK one round trip later:

    cloonix cli nemo cnf home eth0 sniff=on
    cloonix cli nemo sniff home eth0 --dump tcp port 80

  Then the data in bursts, one burst per round trip, each twice the one
  before: the slow start of TCP waiting for its acknowledgements.
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, erase_net, failed, guarded, hold,
    median, needs_subuid, pings, place, put, run, ssh, step, story,
    tools_present)
from satlib import logged_on

ROOTFS_CHOICES = ("proxy_trixie",)

HISTORY = """\
On 22 November 1977 the program of Vint Cerf and Bob Kahn carried its packets
across three networks, one of them a satellite over the Atlantic: TCP had half
a second of satellite in its path from its first test. Satellites in medium
orbit came in 2013, those in low orbit from 2019.

Today: ships, aircraft and villages reach the internet this way; a
geostationary link answers in 600 ms, a low orbit one in a few tens.
"""

WEB, HOME = "web", "home"
ALL = (WEB, HOME)
SAT = "sat1"
LAN_GW, LAN_1 = "lan_gw", "lan_st1"
WIRING = {
    WEB: [(0, LAN_GW, "10.0.0.1/24")],
    HOME: [(0, LAN_1, "10.0.0.11/24")],
}
GATEWAY = {}
ADDR = {WEB: "10.0.0.1", HOME: "10.0.0.11"}
ATTACH = (("gw1", LAN_GW), ("st1", LAN_1))
URL = "http://10.0.0.1/file.bin"

LAYOUT = {
    WEB: (-320, 0),
    LAN_GW: (-160, 0),
    SAT: (0, 0),
    LAN_1: (160, 0),
    HOME: (320, 0),
}

ETHS = {
    (WEB, "eth0"): 90,
    (SAT, "gw1"): 270,
    (SAT, "st1"): 90,
    (HOME, "eth0"): 270,
}

NGINX_CONF = """user root;
worker_processes 1;
error_log /var/log/nginx/error.log;
pid /run/nginx.pid;
events { worker_connections 64; }
http {
    access_log off;
    server {
        listen 80 default_server;
        root /var/www/html;
    }
}
"""

def nginx_start():
    ssh(WEB, "mkdir -p /etc/nginx /var/log/nginx /var/lib/nginx /var/www/html")
    put(WEB, "/etc/nginx/nginx.conf", NGINX_CONF)
    ssh(WEB, "dd if=/dev/urandom of=/var/www/html/file.bin bs=1024 "
             "count=1024 2>/dev/null")
    ssh(WEB, "nginx </dev/null >/dev/null 2>&1", check=False)
    for _ in range(20):
        if ssh(WEB, "ss -ltn | grep -q ':80 ' && echo up",
               check=False).strip():
            return
        time.sleep(0.5)
    sys.exit("nginx did not start on %s:\n%s"
             % (WEB, ssh(WEB, "cat /var/log/nginx/error.log", check=False)))

def download():
    """The file fetched by the home: seconds to the connection, to the
    first byte, to the last."""
    out = ssh(HOME, "curl -s -o /dev/null -w '%%{time_connect} "
                    "%%{time_starttransfer} %%{time_total}' %s" % URL,
              check=False)
    m = re.search(r"([\d.]+) ([\d.]+) ([\d.]+)", out)
    if not m:
        sys.exit("curl of %s gave no times: %s" % (URL, out.strip()))
    t = tuple(float(x) for x in m.groups())
    story("      connected in %.3f s, first byte at %.3f s, 1 MB at %.3f s"
          % t)
    story()
    return t

def orbit(what, delay, rtt_lo, rtt_hi):
    """delay ms on every crossing, five pings and the file; the median round
    trip in ms and the times of the file."""
    run("cloonix cli %s cnf %s delay=%d" % (NET, SAT, delay), check=False)
    time.sleep(2)
    loss, rtts = pings(HOME, WEB)
    rtt = median(rtts)
    if rtt is None:
        sys.exit("%s: no reply" % what)
    if loss or not rtt_lo <= rtt <= rtt_hi:
        failed("%s: %s%% loss, round trip %s ms, %d to %d wanted"
               % (what, loss, rtt, rtt_lo, rtt_hi))
    return rtt, download()

def main():
    step("checking the net and the image")
    check_net()
    needs_subuid()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
          web 10.0.0.1  (the internet)
           |
        [ sat1 ]
           |
          home 10.0.0.11

    A gateway on the side of the internet, a terminal at the home: the
    distance of the satellite is the delay of each crossing, delay=.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the sat, their lans, a web server")
    build(rootfs)
    tools_present(WEB, "nginx")
    tools_present(HOME, "curl")
    r = run("cloonix cli %s add sat %s gateways=1 terminals=1" % (NET, SAT), check=False)
    if r.returncode:
        sys.exit("add sat %s refused: %s"
                 % (SAT, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, SAT, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (SAT, side, lan, (r.stdout + r.stderr).strip()))
    nginx_start()
    logged_on(SAT, ("st1",))
    ssh(HOME, "ping -c 1 -W 4 %s" % ADDR[WEB], check=False)

    step("act 1: geostationary orbit, 35 786 km")
    geo = orbit("geostationary", 125, 480, 750)
    if not 0.45 <= geo[1][0] <= 1.2 or not 2.0 <= geo[1][2] <= 30:
        failed("geostationary: connected in %.3f s, file in %.3f s; 0.45 "
               "to 1.2 and 2 to 30 wanted" % (geo[1][0], geo[1][2]))
    else:
        story("    Four crossings of 125 ms for a ping: home up to the")
        story("    satellite, down to the gateway, up again, down to the home.")
        story("    TCP opens its connection in one round trip, asks for the")
        story("    file in a second, then doubles what it sends at each round")
        story("    trip, the acknowledgements of each burst a round trip away.")
        hold()

    step("act 2: bandwidth on demand, nothing reserved for the home")
    run("cloonix cli %s cnf %s st1 cra=0 rbdc=20000" % (NET, SAT), check=False)
    time.sleep(3)
    loss, rtts = pings(HOME, WEB, 5, 4)
    story("      a ping every 4 s: %s ms" % " ".join("%.0f" % v for v in rtts))
    story()
    story("    A ping that finds its terminal silent and without slots")
    story("    waits: the request rides the next SAC, up to a second later,")
    story("    reaches the gateway a quarter of a second after, and the")
    story("    grant comes back in the TTP a quarter of a second later still.")
    if any(v < 800 for v in rtts):
        story("    A ping under 800 ms rode the grant of another packet the")
        story("    home sent a moment before: a host talks on its own, ARP")
        story("    checks of its neighbours, IPv6 solicitations of a router.")
    rtt = median(rtts)
    if loss or len(rtts) != 5 or rtt is None or not 800 <= rtt <= 2600 \
       or max(rtts) > 2600:
        failed("a ping every 4 s: %s%% loss, %s ms; a median of 800 to "
               "2600 wanted, none over 2600" % (loss, rtts))
    time.sleep(3)
    loss, rtts = pings(HOME, WEB, 15, 0.2)
    story("      a ping every 0.2 s: %s ms"
          % " ".join("%.0f" % v for v in rtts))
    story()
    story("    The first pays the request and the grant, the next ones")
    story("    wait behind it; once the requests of each second follow")
    story("    the traffic, the pings ride the grant at half a second.")
    tail = median(rtts[-5:])
    if loss or len(rtts) != 15 or tail is None or tail > 750:
        failed("a ping every 0.2 s: %s%% loss, %s ms; the last five under "
               "750 wanted" % (loss, rtts))
    run("cloonix cli %s cnf %s st1 cra=3000 rbdc=0" % (NET, SAT), check=False)
    hold()

    step("act 3: medium orbit, 8 062 km")
    meo = orbit("medium orbit", 30, 110, 220)
    story("    The same four crossings at 30 ms: a ping in 140 ms, the round")
    story("    trips of TCP four times shorter, the file faster as much.")
    hold()

    step("act 4: low orbit, 550 km")
    leo = orbit("low orbit", 4, 15, 90)
    if not leo[1][2] < meo[1][2] < geo[1][2] or leo[1][0] > 0.2:
        failed("the file in %.3f s, %.3f s, %.3f s from geostationary to "
               "low orbit, faster each time wanted; connected in %.3f s "
               "in low orbit, under 0.2 wanted"
               % (geo[1][2], meo[1][2], leo[1][2], leo[1][0]))
    else:
        story("    Four crossings of 4 ms: 16 ms of light, and the wait for the")
        story("    superframe of 26.5 ms of the return link and for the forward")
        story("    frame of 10 ms; the frames of the system now weigh more")
        story("    than the distance.")
        story()
    story("      %-14s %-10s %-8s %-10s %s" % ("orbit", "altitude", "ping",
                                               "connect", "1 MB"))
    for name, alt, got in (("geostationary", "35 786 km", geo),
                           ("medium", "8 062 km", meo),
                           ("low", "550 km", leo)):
        story("      %-14s %-10s %4.0f ms  %6.3f s  %6.3f s"
              % (name, alt, got[0], got[1][0], got[1][2]))
    story()
    hold()
    run("cloonix cli %s cnf %s delay=125" % (NET, SAT), check=False)

    story("""
The sat is left in place, geostationary again. Things to try:

  the pass of a low orbit satellite, the delay of a file played in a
  loop, a line of <seconds> <ms> per point:
printf '0 8\\n7 3\\n14 8\\nloop\\n' > /tmp/leo.txt
cloonix cli %s cnf %s st1 delay=/tmp/leo.txt

  the return link of the home under a storm, its waveform lowered:
cloonix cli %s cnf %s st1 fade_up=10
cloonix cli %s cnf %s show

  the slow start, burst by burst, on the wire of the home:
cloonix cli %s sniff home eth0 --dump tcp port 80
""" % (NET, SAT, NET, SAT, NET, SAT, NET))

if __name__ == "__main__":
    guarded(main, list(ALL) + [SAT])
