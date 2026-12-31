#!/usr/bin/env python3
r"""ais - two ships and a coast station of gpsd: AIS on VHF, to 40 km.

    ./ais.py [net]                 the net defaults to nemo

Three containers on the map of the net, no lan: coast, a station at x=0
y=0 whose GPS is the map (gps=on), gpsd reading it on udp 10110; ferry,
a ship of MMSI 227006760 sailing at 10 knots; tug, a ship of MMSI
227123450 at anchor. The map makes the AIS message 1 of each ship, every
2 s while it moves, every 10 s still, its message 5 when it gets its
MMSI then every 6 min, its name that of the machine, and adds them as
!AIVDM lines to the stream of the machines with a GPS within 40 km, as
on the NMEA line of a bridge where the GPS and the AIS share one wire::

        tug     -2 km, at anchor
           \
            )))  VHF 162 MHz  )))   coast  x=0 y=0, gps=on, gpsd
           /
        ferry   5 km, 10 knots north

  ACT 1  gpsd of coast decodes both: the name and the MMSI, the place of
         the map, 10 knots and a course of 0 for the ferry, at anchor
         for the tug, three reports of the ferry for one of the tug.
  ACT 2  the ferry turns east at 20 knots: its course 90, its speed 20.
  ACT 3  the ferry 45 km away, beyond the 40 km of the VHF: gpsd hears
         the tug only.

Image: tracking_trixie
Size:  3 containers

THE PACKET TO CATCH
-------------------
  No frame of a wire of cloonix carries AIS: the !AIVDM lines come to
  coast by its agent, after its GGA and RMC on udp 127.0.0.1:10110:

    cloonix cli nemo ssh coast "tcpdump -i lo -A -n -c 4 udp port 10110"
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
The International Maritime Organization made the AIS compulsory in December
2000: every passenger ship, and every large ship on a voyage between
countries, carried it by the end of 2004. Two channels near 162 MHz are shared
by the ships that hear one another. gpsd, the GPS daemon of linux, has decoded
it since 2009.

Today: the coast stations, the ships around and satellites hear it, and web
sites gather it.
"""

COAST, FERRY, TUG = "coast", "ferry", "tug"
ALL = (COAST, FERRY, TUG)
MMSI = {FERRY: 227006760, TUG: 227123450}
WIRING = {n: [] for n in ALL}
LAYOUT = {TUG: (-150, 0), COAST: (0, 0), FERRY: (0, 150)}
ETHS = {}


def reports(secs, out=None):
    """{ship: [its AIS reports of message 1 gpsd gave in secs, scaled]},
    {ship: its name of message 5}; of out, the json gpspipe wrote, if
    given"""
    if out is None:
        out = ssh(COAST, "gpspipe -w -S -x %d" % secs, check=False)
    got, names = {FERRY: [], TUG: []}, {}
    for ln in out.splitlines():
        try:
            j = json.loads(ln)
        except ValueError:
            continue
        for ship, mmsi in MMSI.items():
            if j.get("class") == "AIS" and j.get("mmsi") == mmsi:
                if j.get("type") == 1:
                    got[ship].append(j)
                elif j.get("type") == 5:
                    names[ship] = j.get("shipname")
    return got, names


def line(ship, r):
    return ("  %-6s mmsi %d  %-24s %4.1f kn  course %5.1f  lat %.5f lon %.5f"
            % (ship, r["mmsi"], r.get("status_text", "-"), r.get("speed", 0),
               r.get("course", 0), r.get("lat", 0), r.get("lon", 0)))


def metres(r, name):
    """the distance from the place gpsd decoded in r to name on the map"""
    out = cli("dump", "map", check=False).stdout
    o = re.search(r"x=0 y=0 at lat=(-?[\d.]+) lon=(-?[\d.]+)", out)
    m = re.search(r"\n\s*%s\s+x=(-?[\d.]+) y=(-?[\d.]+)" % name, out)
    if not (o and m):
        sys.exit("dump map does not give %s:\n%s" % (name, out))
    lat0, lon0 = float(o.group(1)), float(o.group(2))
    rr = 6371008.8
    dy = math.radians(r["lat"] - lat0) * rr
    dx = math.radians(r["lon"] - lon0) * rr * math.cos(math.radians(lat0))
    return math.hypot(dx - float(m.group(1)), dy - float(m.group(2)))


def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
        tug at anchor
            )))  VHF 162 MHz  )))   coast, gpsd
        ferry, 10 knots

    Two ships telling who they are and where, a coast station decoding
    them, within 40 km.
""")
    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("three containers, gpsd in coast")
    in_parallel(lambda n: create_cnt(n, rootfs), list(ALL), "add cnt")
    for n in ALL:
        wait_answer(n)
    tools_present(COAST, "gpsd", "gpspipe")
    cli("cnf", COAST, "map", "x=0", "y=0", "gps=on")
    ssh(COAST, "gpsd -n udp://127.0.0.1:10110")

    step("act 1: gpsd of coast decodes the ferry and the tug")
    ssh(COAST, "gpspipe -w -S -x 14 </dev/null >/tmp/ais.json 2>&1 &",
        check=False)
    time.sleep(1)
    cli("cnf", FERRY, "map", "x=3000", "y=-4000", "speed=18.52",
        "heading=90", "ais=%09d" % MMSI[FERRY])
    cli("cnf", TUG, "map", "x=-2000", "y=1500", "ais=%09d" % MMSI[TUG])
    time.sleep(14)
    got, names = reports(0, ssh(COAST, "cat /tmp/ais.json", check=False))
    for ship in (FERRY, TUG):
        for r in got[ship][-1:]:
            story(line(ship, r))
    story("  in 13 s: %d reports of the ferry, %d of the tug; their names "
          "%s" % (len(got[FERRY]), len(got[TUG]),
                  ", ".join("%s" % names.get(s) for s in (FERRY, TUG))))
    hold()
    if not got[FERRY] or not got[TUG] or names.get(FERRY) != "FERRY" or \
       names.get(TUG) != "TUG":
        sys.exit("gpsd of coast in 13 s: %d reports of the ferry, %d of the "
                 "tug, names %s; each and the names FERRY and TUG wanted"
                 % (len(got[FERRY]), len(got[TUG]), names))
    f, t = got[FERRY][-1], got[TUG][-1]
    gap = metres(f, FERRY)
    if abs(f.get("speed", 0) - 10) > 0.1 or \
       min(f.get("course", 9), 360 - f.get("course", 9)) > 0.2 or \
       f.get("status", 9) != 0 or gap > 100 or t.get("speed", 9) != 0 or \
       t.get("status", 9) != 1 or len(got[FERRY]) < 4 or len(got[TUG]) > 2:
        failed("gpsd of coast: ferry %s %.0f m from the map, tug %s, %d "
               "and %d reports; 10 knots course 0 under way within 100 m, "
               "0 knots at anchor, 4 reports of the ferry and more, 2 of "
               "the tug at most wanted" % (f, gap, t, len(got[FERRY]),
                                           len(got[TUG])))
    story("""
    The ferry %.0f m from its place on the map, 18.52 km/h as 10 knots,
    the heading of 90 degrees from x as the course 0 from the north; the
    tug still, at anchor, its report every 10 s, the ferry every 2 s.""" %
          gap)

    step("act 2: the ferry turns east at 20 knots")
    cli("cnf", FERRY, "map", "speed=37.04", "heading=0")
    got = reports(6)[0]
    for r in got[FERRY][-1:]:
        story(line(FERRY, r))
    hold()
    if not got[FERRY] or abs(got[FERRY][-1].get("speed", 0) - 20) > 0.1 or \
       abs(got[FERRY][-1].get("course", 0) - 90) > 0.2:
        failed("the ferry east at 20 knots: %s; 20 knots course 90 "
               "wanted" % got[FERRY][-1:])

    step("act 3: the ferry 45 km away, beyond the VHF of coast")
    cli("cnf", FERRY, "map", "x=45000", "y=0")
    got = reports(12)[0]
    story("  in 12 s: %d reports of the ferry, %d of the tug"
          % (len(got[FERRY]), len(got[TUG])))
    hold()
    if got[FERRY] or not got[TUG]:
        failed("the ferry at 45 km: %d reports of it, %d of the tug; "
               "none of the ferry, the tug still wanted"
               % (len(got[FERRY]), len(got[TUG])))
    story("""
    Beyond 40 km the map gives the ferry to no machine of its gps: coast
    hears the tug alone.""")

    story("""
Things to try:

  every report gpsd decodes, in json:
cloonix cli %s ssh %s "gpspipe -w -S -x 10"

  the !AIVDM lines after the fix of coast, on udp 10110:
cloonix cli %s ssh %s "tcpdump -i lo -A -n -c 4 udp port 10110"

  the ferry back within reach:
cloonix cli %s cnf %s map x=5000 y=0
""" % (NET, COAST, NET, COAST, NET, FERRY))


if __name__ == "__main__":
    guarded(main, list(ALL))
