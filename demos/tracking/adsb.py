#!/usr/bin/env python3
r"""adsb - two aircraft heard by readsb: ADS-B on 1090 MHz, to the horizon.

    ./adsb.py [net]                the net defaults to nemo

Three containers on the map of the net, no lan: tower, a receiver of
ADS-B at x=0 y=0, its antenna 30 m high, readsb its decoder; cnx101, an
airliner 100 km south at 1500 m, at the edge of the map, 850 km/h toward
the north; cnx202, an aircraft on a runway 6 km west. Each second the map
makes the extended squitters of each aircraft, its place, its altitude,
its velocity and, every 5 s, its callsign, and sends them to tower when
the aircraft is within the radio horizon of the two; the agent of tower
gives them to readsb on its tcp port 30001, as a dongle of a few euros on
an antenna gives them::

        cnx202 -6 km, 0 m, then 280 km/h east, climbing 8 m/s
           \
            )))  1090 MHz  )))   tower  x=0 y=0, 30 m, readsb
           /
        cnx101 -100 km, 1500 m, 850 km/h north

  ACT 1  cnx101: readsb gives its callsign, its altitude, its speed, its
         track and its place, the place of the map.
  ACT 2  cnx202 takes off, 280 km/h east, climbing 8 m/s: readsb gives
         its altitude growing and a vertical rate of 1600 ft/min.
  ACT 3  cnx101 descends 60 m/s: below some 300 m it is behind the radio
         horizon of tower, 4.12 km times the sum of the square roots of
         the two heights, and readsb hears it no more.

Image: tracking_trixie
Size:  3 containers

THE PACKET TO CATCH
-------------------
  No frame of a wire of cloonix carries ADS-B: the squitters come to
  tower by its agent, raw lines on tcp 127.0.0.1:30001, caught in it:

    cloonix cli nemo ssh tower "tcpdump -i lo -A -n -c 6 tcp port 30001"
"""
import json
import math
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
    NET, check_net, choose_rootfs, cli, create_cnt, erase_net, failed,
    guarded, hold, in_parallel, place, ssh, step, story, tools_present,
    wait_answer)

ROOTFS_CHOICES = ("tracking_trixie",)

HISTORY = """\
MIT Lincoln Laboratory designed in the 1970s a transponder with an address of
its own, which became Mode S. It also sends, unasked, the place that the
aircraft measures itself: ADS-B. The United States and Europe have required it
since 2020. Salvatore Sanfilippo published dump1090 in 2013, a decoder for a
television dongle of a few euros; readsb comes from it.

Today: the sites that follow the flights are fed by the receivers of tens of
thousands of volunteers.
"""

TOWER, CNX101, CNX202 = "tower", "cnx101", "cnx202"
ALL = (TOWER, CNX101, CNX202)
ICAO = {CNX101: "3944e8", CNX202: "4ca7b2"}
WIRING = {n: [] for n in ALL}
LAYOUT = {CNX202: (-150, 0), TOWER: (0, 0), CNX101: (0, 150)}
ETHS = {}
JSON = "/run/readsb/aircraft.json"
ANTENNA = 30


def heard():
    """{hex: the entry of readsb} of aircraft.json, {} while it is not
    written yet"""
    out = ssh(TOWER, "cat %s 2>/dev/null" % JSON, check=False)
    try:
        return {a["hex"]: a for a in json.loads(out).get("aircraft", [])}
    except ValueError:
        return {}


def wait_heard(plane, secs, ok):
    """the entry of plane once ok(entry), else the last one or None"""
    end, last = time.time() + secs, None
    while time.time() < end:
        last = heard().get(ICAO[plane])
        if last and ok(last):
            return last
        time.sleep(1)
    return last


def ft(a):
    """the altitude of an entry, 0 while it has none"""
    v = a.get("alt_baro") if a else None
    return v if isinstance(v, (int, float)) else 0


def line(a):
    return ("  %s %-8s %6s ft %4s kt  track %5s  %6s ft/min  seen %4s s"
            % (a.get("hex"), a.get("flight", "").strip() or "-",
               a.get("alt_baro", "-"), a.get("gs", "-"), a.get("track", "-"),
               a.get("baro_rate", "-"), a.get("seen", "-")))


def on_map(name):
    """x, y and alt of name in dump map, the lat and lon of x=0 y=0"""
    out = cli("dump", "map", check=False).stdout
    o = re.search(r"x=0 y=0 at lat=(-?[\d.]+) lon=(-?[\d.]+)", out)
    m = re.search(r"\n\s*%s\s+x=(-?[\d.]+) y=(-?[\d.]+)(?: alt=([\d.]+))?"
                  % name, out)
    if not (o and m):
        sys.exit("dump map does not give %s:\n%s" % (name, out))
    return (float(m.group(1)), float(m.group(2)), float(m.group(3) or 0),
            float(o.group(1)), float(o.group(2)))


def metres(a, name):
    """the distance from the place readsb decoded for a to name on the map"""
    x, y, _, lat0, lon0 = on_map(name)
    r = 6371008.8
    dy = math.radians(a["lat"] - lat0) * r
    dx = math.radians(a["lon"] - lon0) * r * math.cos(math.radians(lat0))
    return math.hypot(dx - x, dy - y)


def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
        cnx202 6 km west, on its runway
            )))  1090 MHz  )))   tower, readsb
        cnx101 100 km south, 1500 m, 850 km/h

    Two aircraft telling their place on 1090 MHz, a ground station
    decoding them, as far as its radio horizon.
""")
    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("three containers, readsb in tower")
    in_parallel(lambda n: create_cnt(n, rootfs), list(ALL), "add cnt")
    for n in ALL:
        wait_answer(n)
    tools_present(TOWER, "readsb")
    ssh(TOWER, "mkdir -p /run/readsb")
    ssh(TOWER, "readsb --net-only --net-ri-port 30001 --write-json "
               "/run/readsb --quiet </dev/null >/tmp/readsb.log 2>&1 &",
        check=False)
    cli("cnf", TOWER, "map", "x=0", "y=0", "alt=%d" % ANTENNA, "adsb=rx")
    cli("cnf", CNX101, "map", "x=0", "y=-100000", "alt=1500", "speed=850",
        "heading=90", "adsb=%s" % ICAO[CNX101])
    cli("cnf", CNX202, "map", "x=-6000", "y=0", "adsb=%s" % ICAO[CNX202])

    step("act 1: cnx101 at 1500 m, 850 km/h toward the north")
    a = wait_heard(CNX101, 20, lambda e: "lat" in e and "flight" in e)
    if not a or "lat" not in a or "flight" not in a:
        sys.exit("readsb of tower has no callsign and no place of cnx101 "
                 "in 20 s: %s\n%s" % (a, ssh(TOWER, "tail -n 5 "
                                             "/tmp/readsb.log", check=False)))
    gap = metres(a, CNX101)
    story(line(a))
    story("  lat %.5f lon %.5f, %.0f m from the place of the map"
          % (a["lat"], a["lon"], gap))
    hold()
    if a["flight"].strip() != "CNX101" or \
       abs(ft(a) - 1500 / 0.3048) > 25 or \
       abs(a.get("gs", 0) - 850 / 1.852) > 2 or \
       min(abs(a.get("track", 99)), abs(360 - a.get("track", 99))) > 2 or \
       gap > 1500:
        failed("cnx101 in readsb: %s, %.0f m from the map; CNX101, 4925 "
               "ft, 459 kt, track 0 and 1500 m at most wanted" % (a, gap))
    story("""
    The callsign of its name, the altitude of alt= by steps of 25 ft,
    850 km/h as 459 knots, the heading of 90 degrees from x as the track
    0 from the north, and the place of the map, from the even and the
    odd positions of CPR.""")

    step("act 2: cnx202 takes off, climbing 8 m/s")
    cli("cnf", CNX202, "map", "speed=280", "heading=0", "climb=8")
    a = wait_heard(CNX202, 10, lambda e: e.get("baro_rate", 0) > 0)
    time.sleep(6)
    b = heard().get(ICAO[CNX202])
    for e in (a, b):
        if e:
            story(line(e))
    hold()
    if not (a and b) or b.get("baro_rate") != 1600 or ft(b) - ft(a) < 50:
        failed("cnx202 climbing 8 m/s: %s then %s in readsb; 1600 ft/min "
               "and 50 ft more 6 s later wanted" % (a, b))
    story("""
    8 m/s are 1575 ft/min, sent by steps of 64: 1600. The altitude of each
    position grows with it, by steps of 25 ft.""")

    step("act 3: cnx101 descends 60 m/s, past the radio horizon of tower")
    cli("cnf", CNX101, "map", "climb=-60")
    story("    alt on the map    last heard    seen")
    for _ in range(14):
        time.sleep(2)
        _, _, h, _, _ = on_map(CNX101)
        a = heard().get(ICAO[CNX101], {})
        story("    %6.0f m        %6s ft    %4s s"
              % (h, a.get("alt_baro", "-"), a.get("seen", "-")))
        if h == 0 and a.get("seen", 0) > 6:
            break
    x, y, h, _, _ = on_map(CNX101)
    d = math.hypot(x, y)
    horizon = (d / 4120 - math.sqrt(ANTENNA)) ** 2
    last = ft(a) * 0.3048
    story("  %.0f km from tower: heard down to %.0f m, its horizon %.0f m"
          % (d / 1000, last, horizon))
    hold()
    if h != 0 or a.get("seen", 0) <= 6 or abs(last - horizon) > 150:
        failed("cnx101 down 60 m/s at %.0f km: %.0f m on the map, readsb "
               "%s; on the ground, unheard for 6 s and more, heard last "
               "within 150 m of %.0f m wanted" % (d / 1000, h, a, horizon))
    story("""
    At %.0f km the squitters of cnx101 reach tower while the two heights
    give a horizon farther than the distance; below %.0f m the earth is
    between them, and readsb keeps the last altitude it heard.""" % (
        d / 1000, horizon))

    story("""
Things to try:

  the json of readsb, every aircraft it hears:
cloonix cli %s ssh %s "cat %s"

  the squitters, raw on tcp 30001 of tower:
cloonix cli %s ssh %s "tcpdump -i lo -A -n -c 6 tcp port 30001"

  cnx101 up again, heard again above its horizon:
cloonix cli %s cnf %s map climb=60
""" % (NET, TOWER, JSON, NET, TOWER, NET, CNX101))


if __name__ == "__main__":
    guarded(main, list(ALL))
