#!/usr/bin/env python3
r"""drone - a copter of ArduPilot flown over an lte, then high above it.

    ./drone.py [net]               the net defaults to nemo

The copter of wifi/cnt_drone.py with a modem in place of its wifi: its
MAVLink goes up the radio of ue1, through the core, to the ground
station on the lan of the PDN. Three masts on a street 500 m apart, 100 m
south of the flight, each cell busy at 70 % with phones of its own; ue1
goes where the copter flies (ue1 at=drone), its height counted::

                         gcs 172.17.0.2
                              |
                           lan_pdn
                              |
                              P1
                        [ lte lte1 ]
                              U1
                              |
                           lan_ue1
                              |
                        drone 172.16.0.2

     drone x=0  ---- 15 m high ---->  x=600, then up to 120 m
       enb1 x=0          enb2 x=500          enb3 x=1000
                  the masts at y=-100

Under 22.5 m the cells are those of a street, TR 36.942: the walls cut
the far masts. Above, TR 36.777 of Release 15: a copter above the roofs
sees every mast in line of sight.

  ACT 1  on the ground near enb1, the copter armed by its ground station
         over the cell, then taking off to 15 m.
  ACT 2  sent 600 m east at 15 m: the wifi of cnt_drone was lost near
         250 m, the cell carries it; a handover from enb1 to enb2 on the
         way, the telemetry never lost.
  ACT 3  up to 120 m beside enb2: its signal some 13 dB stronger, the
         far masts stronger still, the SINR some 9 dB lower, the CQI and
         the rate with it: the interference of the connected drones.
  ACT 4  back to 15 m: the SINR again; then home by itself, RTL, landed
         where it took off.

Image: drone_trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The MAVLink 2 frames, a first byte of 0xfd, in udp 14550 on the lan of
  the PDN, from 172.17.0.1 with nat=on:

    cloonix cli nemo cnf gcs eth0 sniff=on
    cloonix cli nemo sniff gcs eth0 --dump udp port 14550

  On the air the same frames ride uplink transport blocks, then GTP-U to
  the core: double-click on lte1 once captured, filter udp.port == 14550.
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the lte part in
# demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, cli, erase_net, failed, field,
    guarded, hold, num, place, put, run, ssh, step, story, tools_present)
from ltelib import attached, events, now_of

ROOTFS_CHOICES = ("drone_trixie",)

HISTORY = """\
The first drones with an LTE modem, in 2016, showed that above the roofs a
copter hears every mast, and every mast hears it. 3GPP studied it in 2017, TR
36.777: in line of sight of the masts above 100 m over a city.

Today: drones fly over 4G and 5G beyond the sight of their pilot.
"""

DRONE, GCS = "drone", "gcs"
ALL = (DRONE, GCS)
LTE = "lte1"
LAN_PDN, LAN_1 = "lan_pdn", "lan_ue1"
WIRING = {
    GCS: [(0, LAN_PDN, "172.17.0.2/24")],
    DRONE: [(0, LAN_1, "172.16.0.2/24")],
}
GATEWAY = {DRONE: "172.16.0.1"}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1))
GCS_IP = "172.17.0.2"
CELLS = ((1, 0), (2, 500), (3, 1000))
MAST_Y = -100
LOAD = 70
LOW, HIGH, EAST = 15, 120, 600

LAYOUT = {
    GCS: (-320, 0),
    LAN_PDN: (-160, 0),
    LTE: (0, 0),
    LAN_1: (160, 0),
    DRONE: (320, 0),
}

ETHS = {
    (GCS, "eth0"): 90,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 90,
    (DRONE, "eth0"): 270,
}

DRONE_PARM = """# GGA and RMC of NMEA on serial2, for the map
SERIAL2_PROTOCOL 20
# 5 m/s up and down
WP_SPD_UP 5
WP_SPD_DN 5
# no ground station heard for FS_GCS_TIMEOUT, 5 s: return to launch
FS_GCS_ENABLE 1
"""

# The ground station: reads back the parameters of drone.parm, arms the
# copter in GUIDED once it may, takes off to argv[1]; then the orders of
# /tmp/gcs.go, "<east> <north> <alt>" or "rtl", an order to a landed
# copter arming it and taking off first; a line a second of what it hears.
GCS_SCRIPT = """import math, os, sys, time
os.environ["MAVLINK20"] = "1"
os.environ["MAVLINK_DIALECT"] = "ardupilotmega"
from pymavlink import mavutil

ALT = float(sys.argv[1])
GO = "/tmp/gcs.go"
R = 6371008.8
m = mavutil.mavlink_connection("udpin:0.0.0.0:14550")
t0 = time.time()
# drone.parm, the parameters given to the copter, read back from it
PARM = dict((w[0], float(w[1])) for w in
            (l.split() for l in open("/root/drone.parm"))
            if len(w) == 2 and w[0][0] != "#")

def say(line):
    print("t={:.0f} {}".format(time.time() - t0, line), flush=True)

def go(words):
    e, n, a = (float(w) for w in words)
    k = math.cos(math.radians(home[0]))
    m.mav.set_position_target_global_int_send(0, m.target_system,
        m.target_component,
        mavutil.mavlink.MAV_FRAME_GLOBAL_RELATIVE_ALT_INT, 0x0df8,
        int((home[0] + math.degrees(n / R)) * 1e7),
        int((home[1] + math.degrees(e / (R * k))) * 1e7),
        a, 0, 0, 0, 0, 0, 0, 0, 0)
    say("go east={:.0f} north={:.0f} alt={:.0f}".format(e, n, a))

m.wait_heartbeat()
m.mav.request_data_stream_send(m.target_system, m.target_component,
                               mavutil.mavlink.MAV_DATA_STREAM_ALL, 2, 1)
home = pos = want = None
armed = 0
took = False
heard = beat = tried = shown = fix = asked = time.time()
while True:
    now = time.time()
    if now - beat >= 1:
        beat = now
        m.mav.heartbeat_send(mavutil.mavlink.MAV_TYPE_GCS,
                             mavutil.mavlink.MAV_AUTOPILOT_INVALID, 0, 0, 0)
    if PARM and now - asked >= 2:
        asked = now
        for name in PARM:
            m.param_fetch_one(name)
    if home and not took and not armed and now - tried >= 2:
        tried = now
        m.set_mode("GUIDED")
        m.arducopter_arm()
    if took and os.path.exists(GO):
        words = open(GO).read().split()
        os.remove(GO)
        if words == ["rtl"]:
            m.set_mode("RTL")
            say("RTL asked")
        elif len(words) == 3 and not armed:
            want = words
            took = False
            say("landed: armed again first")
        elif len(words) == 3:
            go(words)
    if took and want and pos and pos[2] >= ALT - 1:
        go(want)
        want = None
    if now - shown >= 1 and pos:
        shown = now
        if now - heard > 3:
            say("link=lost")
        else:
            say("link=up mode={} armed={} east={:.0f} north={:.0f} "
                "alt={:.1f} age={:.1f}".format(m.flightmode, armed, *pos,
                                               now - fix))
    msg = m.recv_match(blocking=True, timeout=0.2)
    if msg is None or msg.get_srcSystem() != m.target_system:
        continue
    heard = now
    t = msg.get_type()
    if t == "HEARTBEAT":
        armed = 1 if msg.base_mode & 128 else 0
    elif t == "STATUSTEXT":
        say("says " + msg.text)
    elif t == "PARAM_VALUE" and msg.param_id in PARM:
        v = PARM.pop(msg.param_id)
        say("param {} {:g}{}".format(msg.param_id, msg.param_value,
            "" if abs(msg.param_value - v) < 1e-3 else ", not {:g}".format(v)))
    elif t == "PARAM_ERROR" and msg.param_id in PARM:
        del PARM[msg.param_id]
        say("param {} {}".format(msg.param_id, "unknown to the copter"
            if msg.error == mavutil.mavlink.MAV_PARAM_ERROR_DOES_NOT_EXIST
            else "refused, error {}".format(msg.error)))
    elif t == "GLOBAL_POSITION_INT" and msg.lat:
        fix = now
        lat, lon = msg.lat / 1e7, msg.lon / 1e7
        if home is None:
            home = (lat, lon)
        k = math.cos(math.radians(home[0]))
        pos = (math.radians(lon - home[1]) * R * k,
               math.radians(lat - home[0]) * R, msg.relative_alt / 1000.0)
        if armed and not took:
            m.mav.command_long_send(m.target_system, m.target_component,
                mavutil.mavlink.MAV_CMD_NAV_TAKEOFF, 0, 0, 0, 0, 0, 0, 0, ALT)
            took = True
            say("takeoff to {:.0f} m".format(ALT))
"""

LINE = re.compile(r"t=(\d+) (.*)")
STATE = re.compile(r"link=up mode=(\S+) armed=(\d) east=(-?\d+) "
                   r"north=(-?\d+) alt=(-?[\d.]+) age=([\d.]+)")


class Station:
    """What the ground station printed since the last read, a whole line at
    a time; each thing the copter says shown once."""

    def __init__(self):
        self.off = 0
        self.said = set()
        self.last = {"link": "-"}
        self.lost = 0

    def new(self):
        out = ssh(GCS, "tail -c +%d /tmp/gcs.log" % (self.off + 1),
                  check=False)
        whole = out[:out.rfind("\n") + 1]
        self.off += len(whole.encode())
        for line in whole.splitlines():
            m = LINE.match(line)
            if not m:
                continue
            what = m.group(2)
            s = STATE.match(what)
            if s:
                self.last = {"link": "up", "mode": s.group(1),
                             "armed": s.group(2) == "1",
                             "east": int(s.group(3)),
                             "alt": float(s.group(5))}
            elif what == "link=lost":
                self.last = {"link": "lost"}
                self.lost += 1
            elif what not in self.said:
                self.said.add(what)
                story("  %4s s  %s" % (m.group(1), what))
        return self.last


def map_x():
    """the x of the drone on the map"""
    out = cli("dump", "map", check=False).stdout
    x = re.search(r"\n\s*%s\s+x=(-?[\d.]+)" % DRONE, out)
    if not x:
        sys.exit("dump map does not place the drone:\n%s" % out)
    return float(x.group(1))


def home():
    """the latitude and the longitude of x=0 y=0 of the map"""
    out = cli("dump", "map", check=False).stdout
    o = re.search(r"x=0 y=0 at lat=(-?[\d.]+) lon=(-?[\d.]+)", out)
    if not o:
        sys.exit("dump map gives no lat= lon= of x=0 y=0:\n%s" % out)
    return float(o.group(1)), float(o.group(2))


def ue1(quiet=True):
    """the line of ue1 in cnf show"""
    r = run("cloonix cli %s cnf %s show" % (NET, LTE), quiet=quiet, check=False)
    for line in r.stdout.splitlines():
        if line.startswith("ue1 "):
            return line
    return ""


def go(east, north, alt):
    ssh(GCS, "echo %d %d %d > /tmp/gcs.go" % (east, north, alt))


def watch(gcs, secs, until):
    """A line every 2 s: the copter on the map and in the air, what its
    cell gives it; the rows of it. until(row) ends it."""
    story("    map x  height  link  mode      cell  rsrp dBm  sinr dB  cqi")
    rows, t0 = [], time.time()
    while time.time() - t0 < secs:
        time.sleep(2)
        st = gcs.new()
        u = ue1()
        row = {"x": map_x(), "st": st, "cell": field(u, "cell"),
               "rsrp": num(u, "rsrp"), "sinr": num(u, "sinr"),
               "cqi": num(u, "cqi"), "cells": field(u, "rsrp_cells")}
        if st["link"] == "up":
            story("  %6.0f  %5.1f m  up    %-8s  enb%-2s %8.1f  %7.1f  %3.0f"
                  % (row["x"], st["alt"], st["mode"], row["cell"],
                     row["rsrp"], row["sinr"], row["cqi"]))
        else:
            story("  %6.0f      -    %-4s  -         enb%-2s %8.1f  %7.1f  %3.0f"
                  % (row["x"], st["link"], row["cell"], row["rsrp"],
                     row["sinr"], row["cqi"]))
        rows.append(row)
        if until(row):
            break
    return rows


def at_height(gcs, alt, secs):
    """The copter held at alt: its row once there 4 s, None at secs."""
    rows = watch(gcs, secs, lambda r: r["st"]["link"] == "up" and
                 abs(r["st"]["alt"] - alt) < 1.5)
    if not rows or rows[-1]["st"]["link"] != "up" or \
       abs(rows[-1]["st"]["alt"] - alt) >= 1.5:
        return None
    time.sleep(4)
    u = ue1(quiet=False)
    return {"cell": field(u, "cell"), "rsrp": num(u, "rsrp"),
            "sinr": num(u, "sinr"), "cqi": num(u, "cqi"),
            "cells": field(u, "rsrp_cells"), "alt": field(u, "alt")}


def said(what, r):
    story("      at %s m: enb%s, rsrp %.1f dBm, sinr %.1f dB, cqi %.0f"
          % (r["alt"], r["cell"], r["rsrp"], r["sinr"], r["cqi"]))
    story("      the rsrp of enb1, enb2, enb3: %s dBm" % r["cells"])


def not_taken(gcs):
    """the parameters of DRONE_PARM the copter did not give back as set"""
    return [w[0] for w in (l.split() for l in DRONE_PARM.splitlines())
            if len(w) == 2 and w[0][0] != "#" and
            "param %s %g" % (w[0], float(w[1])) not in gcs.said]


def told():
    """The state of the flight, in the Comments panel."""
    story("  --- ue1: %s" % ue1(quiet=False))
    for n, f in ((GCS, "/tmp/gcs.log"), (DRONE, "/tmp/sitl.log")):
        story("  --- %s %s ---" % (n, f))
        for line in ssh(n, "tail -n 12 %s" % f, check=False).splitlines():
            story("    " + line)


def stop(why):
    """The flight cannot go on: its state told, the demo stopped."""
    told()
    sys.exit(why)


def main():
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     drone --- lan_ue1 --- [ lte1 ] --- lan_pdn --- gcs
     the copter in the air, its telemetry over the cell

    A copter and its ground station, three masts along its flight.
""")
    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("the copter, its ground station, the lte, their lans")
    build(rootfs)
    for n in ALL:
        tools_present(n, "python3")
    tools_present(DRONE, "arducopter")
    r = run("cloonix cli %s add lte %s enbs=3 pdns=1 ues=1" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    attached(LTE, ("ue1",))

    step("the masts on the map, the copter at x=0, ue1 with it")
    for c, x in CELLS:
        r = run("cloonix cli %s cnf %s enb%d x=%d y=%d load=%d"
                % (NET, LTE, c, x, MAST_Y, LOAD), check=False)
        if r.returncode:
            sys.exit("enb%d refused: %s" % (c, (r.stdout + r.stderr).strip()))
    cli("cnf", DRONE, "map", "x=0", "y=0", "follow=on")
    r = run("cloonix cli %s cnf %s ue1 at=%s" % (NET, LTE, DRONE), check=False)
    if r.returncode:
        sys.exit("ue1 at=%s refused: %s" % (DRONE, (r.stdout + r.stderr)
                                            .strip()))
    lat, lon = home()
    put(DRONE, "/root/drone.parm", DRONE_PARM)
    put(GCS, "/root/drone.parm", DRONE_PARM)
    put(GCS, "/root/gcs.py", GCS_SCRIPT)
    ssh(GCS, "python3 /root/gcs.py %d </dev/null >/tmp/gcs.log 2>&1 &" % LOW,
        check=False)
    ssh(DRONE, "cd /root && arducopter --model + --home %.6f,%.6f,0,0 "
               "--defaults /usr/share/ardupilot/copter.parm,/root/drone.parm "
               "--serial0 udpclient:%s:14550 "
               "--serial2 udpclient:127.0.0.1:10111 "
               "</dev/null >/tmp/sitl.log 2>&1 &" % (lat, lon, GCS_IP),
        check=False)
    gcs = Station()

    step("act 1: armed over the cell, then the takeoff to %d m" % LOW)
    story("  what the copter says, each thing once:")
    rows = watch(gcs, 150, lambda r: r["st"]["link"] == "up" and
                 r["st"]["armed"] and r["st"]["alt"] >= LOW - 2)
    if not rows or not rows[-1]["st"].get("alt", 0) >= LOW - 2:
        stop("the copter did not take off to %d m in 150 s" % LOW)
    bad = not_taken(gcs)
    if bad:
        told()
        failed("the copter did not take %s of drone.parm" % ", ".join(bad))
    hold()

    step("act 2: sent %d m east at %d m, the cell carrying it" % (EAST, LOW))
    after = now_of(LTE)
    lost = gcs.lost
    go(EAST, 0, LOW)
    rows = watch(gcs, 120, lambda r: r["st"]["link"] == "up" and
                 r["st"]["east"] >= EAST - 5)
    story()
    hos = [e for e in events(LTE, after) if e[1] == "handover"]
    story()
    hold()
    if not rows or rows[-1]["st"]["link"] != "up" or \
       rows[-1]["st"]["east"] < EAST - 5:
        stop("the copter not %d m east in 120 s" % EAST)
    if gcs.lost > lost or not hos or rows[-1]["cell"] != "2":
        told()
        failed("flying east: %d lines of link lost, %d handovers, on enb%s; "
               "none lost, a handover and enb2 wanted"
               % (gcs.lost - lost, len(hos), rows[-1]["cell"]))
    story("""
    %d m out, past the 250 m where its wifi was lost: the cell carried
    every MAVLink frame, a handover to enb2 on the way.""" % EAST)
    low = at_height(gcs, LOW, 20)
    if low is None:
        stop("the copter not held at %d m" % LOW)
    said("low", low)
    hold()

    step("act 3: up to %d m, above the roofs" % HIGH)
    go(EAST, 0, HIGH)
    high = at_height(gcs, HIGH, 90)
    if high is None:
        stop("the copter not at %d m in 90 s" % HIGH)
    said("high", high)
    hold()
    if high["rsrp"] < low["rsrp"] + 8 or high["sinr"] > low["sinr"] - 5:
        told()
        failed("from %d m to %d m: rsrp %.1f to %.1f dBm, sinr %.1f to %.1f "
               "dB; 8 dB up and 5 dB down wanted"
               % (LOW, HIGH, low["rsrp"], high["rsrp"], low["sinr"],
                  high["sinr"]))
    story("""
    At %d m every mast is in line of sight: enb2 %.0f dB stronger, enb1
    and enb3 stronger still; their interference took %.0f dB of SINR, the
    CQI from %.0f to %.0f. The telemetry, a few kbit/s, still goes."""
          % (HIGH, high["rsrp"] - low["rsrp"], low["sinr"] - high["sinr"],
             low["cqi"], high["cqi"]))

    step("act 4: back to %d m, then home" % LOW)
    go(EAST, 0, LOW)
    back = at_height(gcs, LOW, 60)
    if back is None:
        stop("the copter not back at %d m in 60 s" % LOW)
    said("back", back)
    hold()
    if back["sinr"] < high["sinr"] + 5:
        told()
        failed("back at %d m: sinr %.1f dB, %.1f at %d m; 5 dB more wanted"
               % (LOW, back["sinr"], high["sinr"], HIGH))
    ssh(GCS, "echo rtl > /tmp/gcs.go")
    rows = watch(gcs, 150, lambda r: r["st"]["link"] == "up" and
                 not r["st"]["armed"])
    hold()
    if not rows or rows[-1]["st"]["link"] != "up" or \
       rows[-1]["st"]["armed"] or abs(rows[-1]["x"]) > 10:
        told()
        failed("RTL: %s at map x=%.0f, disarmed within 10 m of x=0 wanted"
               % (rows[-1]["st"] if rows else "nothing",
                  rows[-1]["x"] if rows else 0))
    story("""
    Landed %.0f m from where it took off, disarmed, its telemetry over the
    cell all along.""" % abs(rows[-1]["x"]))
    story("""
Things to try:

  the MAVLink frames on the lan of the PDN, udp 14550:
cloonix cli %s cnf %s eth0 sniff=on
cloonix cli %s sniff %s eth0 --dump udp port 14550

  the masts in the country, rural, line of sight above 40 m:
cloonix cli %s cnf %s pathloss=rural

  the copter up again by hand, armed again if landed, 600 m east at
  120 m; the line of ue1 following it:
cloonix cli %s ssh %s "echo 600 0 120 > /tmp/gcs.go"
cloonix cli %s cnf %s show

  the map in the browser, its height under the copter: the Map button
of the canvas; the height of ue1 in the lte panel: double-click on %s.
""" % (NET, GCS, NET, GCS, NET, LTE, NET, GCS, NET, LTE, LTE))


if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
