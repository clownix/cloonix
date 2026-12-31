#!/usr/bin/env python3
"""kvm_drone - a copter of ArduPilot flown over wifi, back home by itself.

    ./kvm_drone.py [net]            the net defaults to nemo

A copter and its ground station on the map of the net. The copter is
arducopter of ArduPilot in sitl, software in the loop: the flight code of a
real copter, its sensors and its motors simulated. Its radio is an access
point, as the wifi bridge of many hobby drones, ArduPilot at 192.168.4.1;
the ground station, a few lines of pymavlink, joins it and speaks MAVLink on
udp 14550::

      gcs  ((( kvmwifi, 2462 MHz, 10 dBm )))  drone
     x=-5                                     x=0, then where it flies
  192.168.4.2                                192.168.4.1

The copter gives its place in NMEA on udp 127.0.0.1:10111 of its own
machine, the agent hands it to the map (follow=on): the radio of the drone
is where the copter flies, its height in the distance to the station.

  ACT 1  the ground station arms the copter once its checks pass, it
         takes off to 15 m
  ACT 2  sent 400 m east: the map follows it, the wifi is lost some
         200 to 300 m out, the copter hears no ground station for 5 s
         and comes back by itself, RTL, return to launch
  ACT 3  back in reach the station joins again, the copter lands where it
         took off and disarms

The demo wifi/cnt_drone.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: drone_trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The MAVLink 2 frames, a first byte of 0xfd, in udp 14550 on the air:

      cloonix cli nemo cnf kvmwifi sniff=on
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the wifi part in
# demos/lib/wifilib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, put, run, step,
    story, wait_answer, wait_said)
from wifilib import wifi_state

HISTORY = """\
Chris Anderson opened DIY Drones in 2007, and the first ArduPilot board, an
Arduino that flew a plane, came in 2009, as did MAVLink, by Lorenz Meier at
ETH Zurich. In 2011 Andrew Tridgell had the flight code run on a PC, its
sensors and motors simulated.

Today: ArduPilot flies copters, planes, boats and rovers; many carry a wifi
bridge, an access point named ArduPilot at 192.168.4.1.
"""

DRONE, GCS = "drone", "gcs"
AIR = "kvmwifi"
ALT = 15
EAST = 400

AP_CONF = """interface=wlan0
driver=nl80211
ssid=ArduPilot
hw_mode=g
channel=11
wpa=2
wpa_passphrase=ardupilot
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

STA_CONF = """network={
    ssid="ArduPilot"
    psk="ardupilot"
}
"""

DRONE_PARM = """# GGA and RMC of NMEA on serial2, for the map
SERIAL2_PROTOCOL 20
# no ground station heard for FS_GCS_TIMEOUT, 5 s: return to launch
FS_GCS_ENABLE 1
"""

# The ground station: reads back the parameters of drone.parm, arms the
# copter in GUIDED once it may, takes off to ALT, sends it EAST metres east
# and asks RTL once it is there; a line a second of what it hears.
GCS_SCRIPT = """import math, os, sys, time
os.environ["MAVLINK20"] = "1"
os.environ["MAVLINK_DIALECT"] = "ardupilotmega"
from pymavlink import mavutil

ALT, EAST = float(sys.argv[1]), float(sys.argv[2])
R = 6371008.8
m = mavutil.mavlink_connection("udpin:0.0.0.0:14550")
t0 = time.time()
# drone.parm, the parameters given to the copter, read back from it
PARM = dict((w[0], float(w[1])) for w in
            (l.split() for l in open("/root/drone.parm"))
            if len(w) == 2 and w[0][0] != "#")

def say(line):
    print("t={:.0f} {}".format(time.time() - t0, line), flush=True)

m.wait_heartbeat()
m.mav.request_data_stream_send(m.target_system, m.target_component,
                               mavutil.mavlink.MAV_DATA_STREAM_ALL, 2, 1)
home = pos = None
armed = 0
took = sent = back = False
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
        if took and not sent and pos[2] > 0.9 * ALT:
            m.mav.set_position_target_global_int_send(0, m.target_system,
                m.target_component,
                mavutil.mavlink.MAV_FRAME_GLOBAL_RELATIVE_ALT_INT, 0x0df8,
                int(home[0] * 1e7),
                int((home[1] + math.degrees(EAST / (R * k))) * 1e7),
                ALT, 0, 0, 0, 0, 0, 0, 0, 0)
            sent = True
            say("sent {:.0f} m east".format(EAST))
        if sent and not back and pos[0] >= EAST - 5:
            m.set_mode("RTL")
            back = True
            say("there, RTL asked")
"""

LINE = re.compile(r"t=(\d+) (.*)")
STATE = re.compile(r"link=up mode=(\S+) armed=(\d) east=(-?\d+) "
                   r"north=(-?\d+) alt=(-?[\d.]+) age=([\d.]+)")
# a place heard more than FRESH s before its line: a lossy edge of reach
FRESH = 1.0


class Station:
    """What the ground station printed since the last read, a whole line at
    a time; each thing the copter says shown once."""

    def __init__(self):
        self.off = 0
        self.said = set()
        self.last = {"link": "-"}
        self.failsafe = None

    def new(self):
        out = run(f'cloonix cli {NET} ssh gcs "tail -c +{self.off + 1} /tmp/gcs.log"',
                  check=False).stdout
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
                             "alt": float(s.group(5)),
                             "age": float(s.group(6))}
            elif what == "link=lost":
                self.last = {"link": "lost"}
            elif what not in self.said:
                self.said.add(what)
                story("  %4s s  %s" % (m.group(1), what))
        return self.last


def map_x():
    """the x of the drone on the map"""
    out = run(f'cloonix cli {NET} dump map', check=False).stdout
    x = re.search(r"\n\s*drone\s+x=(-?[\d.]+)", out)
    if not x:
        sys.exit("dump map does not place the drone:\n%s" % out)
    return float(x.group(1))


def home():
    """the latitude and the longitude of x=0 y=0 of the map"""
    out = run(f'cloonix cli {NET} dump map', check=False).stdout
    o = re.search(r"x=0 y=0 at lat=(-?[\d.]+) lon=(-?[\d.]+)", out)
    if not o:
        sys.exit("dump map gives no lat= lon= of x=0 y=0:\n%s" % out)
    return float(o.group(1)), float(o.group(2))


def watch(gcs, secs, until):
    """A line every 2 s: the x of the drone on the map, what the ground
    station hears; the rows (x, state). until(x, state) ends it."""
    story("    map x    link   mode      east      height")
    rows, t0 = [], time.time()
    while time.time() - t0 < secs:
        time.sleep(2)
        st = gcs.new()
        x = map_x()
        # the copter deaf to the station still heard: its statustext, lost
        # maybe at the edge of reach, or the RTL not asked in a heartbeat;
        # not an RTL seen back after a loss, whose place is that of the
        # return, the first lost place saying it then
        if gcs.failsafe is None and \
           not any(s["link"] == "lost" for _, s in rows) and (
                "says GCS Failsafe" in gcs.said or (
                st["link"] == "up" and st["mode"] == "RTL" and
                "there, RTL asked" not in gcs.said)):
            gcs.failsafe = x
        if st["link"] == "up":
            story("  %6.0f m   up     %-8s %5d m   %5.1f m%s"
                  % (x, st["mode"], st["east"], st["alt"],
                     "" if st["age"] <= FRESH else
                     "   place %.0f s old" % st["age"]))
        else:
            story("  %6.0f m   %-4s      -          -          -"
                  % (x, st["link"]))
        rows.append((x, st))
        if until(x, st):
            break
    return rows


def not_taken(gcs):
    """the parameters of DRONE_PARM the copter did not give back as set"""
    return [w[0] for w in (l.split() for l in DRONE_PARM.splitlines())
            if len(w) == 2 and w[0][0] != "#" and
            "param %s %g" % (w[0], float(w[1])) not in gcs.said]


def told():
    """The state of the flight, in the Comments panel."""
    wifi_state(("drone", "gcs"), air_name="kvmwifi")
    gcs_log = run(f'cloonix cli {NET} ssh gcs "tail -n 12 /tmp/gcs.log"',
                  check=False).stdout
    sitl_log = run(f'cloonix cli {NET} ssh drone "tail -n 12 /tmp/sitl.log"',
                   check=False).stdout
    for title, text in (("gcs /tmp/gcs.log", gcs_log),
                        ("drone /tmp/sitl.log", sitl_log)):
        story("  --- %s ---" % title)
        for line in text.splitlines():
            story("    " + line)


def stop(why):
    """The flight cannot go on: its state told, the demo stopped."""
    told()
    sys.exit(why)


def main():
    need_image("drone_trixie.qcow2")
    story(HISTORY)
    story("""
      gcs  ((( wifi, MAVLink on udp 14550 )))  drone

    A copter and its ground station, the map following the copter.
""")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf gcs x=-150 y=0
cloonix cli {NET} cnf kvmwifi x=0 y=0
cloonix cli {NET} cnf drone x=150 y=0
""")
    step("a copter and a ground station, one radio each")
    run(f"""
cloonix cli {NET} add kvm drone ram=1000 cpu=2 eth=1 drone_trixie.qcow2 wlan=1
cloonix cli {NET} add kvm gcs ram=1000 cpu=2 eth=1 drone_trixie.qcow2 wlan=1
""")
    wait_answer("drone", 180)
    wait_answer("gcs", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh drone "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("drone has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh gcs "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("gcs has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    run(f"""
cloonix cli {NET} cnf kvmwifi env=open
cloonix cli {NET} cnf drone map x=0 y=0 power=10 follow=on
cloonix cli {NET} cnf gcs map x=-5 y=0 power=10
""")
    put("drone", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh drone "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh drone "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        sys.exit("hostapd of drone did not come up:\n" + log)
    put("gcs", "/etc/wpa_wlan0.conf", STA_CONF)
    run(f"""
cloonix cli {NET} ssh gcs "ip link set dev wlan0 up"
cloonix cli {NET} ssh gcs "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(f'cloonix cli {NET} ssh gcs "cat /tmp/wpa_wlan0.log"',
                            "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        sys.exit("gcs did not join:\n" + log)
    run(f"""
cloonix cli {NET} ssh drone "ip addr add 192.168.4.1/24 dev wlan0 && ip link set dev wlan0 up"
cloonix cli {NET} ssh gcs "ip addr add 192.168.4.2/24 dev wlan0 && ip link set dev wlan0 up"
""")
    ok, out = wait_said(f'cloonix cli {NET} ssh gcs "ping -c 5 -W 2 192.168.4.1"',
                        " 0% packet loss", 60, every=3)
    if not ok:
        wifi_state(['drone', 'gcs'], air_name='kvmwifi')
        sys.exit("gcs does not ping 192.168.4.1 over the air:\n" + out)
    lat, lon = home()
    put("drone", "/root/drone.parm", DRONE_PARM)
    put("gcs", "/root/drone.parm", DRONE_PARM)
    put("gcs", "/root/gcs.py", GCS_SCRIPT)
    run(f'cloonix cli {NET} ssh gcs "python3 /root/gcs.py 15 400 </dev/null >/tmp/gcs.log 2>&1 &"', check=False)
    run(f'cloonix cli {NET} ssh drone "cd /root && arducopter --model + --home {lat:.6f},{lon:.6f},0,0 --defaults /usr/share/ardupilot/copter.parm,/root/drone.parm --serial0 udpclient:192.168.4.2:14550 --serial2 udpclient:127.0.0.1:10111 </dev/null >/tmp/sitl.log 2>&1 &"', check=False)
    gcs = Station()

    step("act 1: the checks of the copter, then the takeoff to %d m" % ALT)
    story("  what the copter says, each thing once:")
    rows = watch(gcs, 150, lambda x, st: st["link"] == "up" and
                 st["armed"] and st["alt"] >= ALT - 2)
    if not rows or not rows[-1][1].get("alt", 0) >= ALT - 2:
        stop("the copter did not take off to %d m in 150 s" % ALT)
    bad = not_taken(gcs)
    if bad:
        told()
        failed("the copter did not take %s of drone.parm" % ", ".join(bad))
    hold()

    step("act 2: sent %d m east, out of reach" % EAST)
    rows = watch(gcs, 150, lambda x, st: st["link"] == "up" and
                 st["mode"] == "RTL")
    hold()
    lost = [x for x, st in rows if st["link"] == "lost"][:1]
    lost = sorted(lost + [gcs.failsafe] if gcs.failsafe is not None else lost)
    fresh = [(x, st) for x, st in rows
             if st["link"] == "up" and st["age"] <= FRESH]
    far = max(x for x, st in rows)
    off = max([abs(x - st["east"]) for x, st in fresh] or [0])
    if not lost or not (150 <= lost[0] <= 400):
        stop("flying east: the link lost at %s, by the ground station "
             "or by the failsafe of the copter, between 150 and 400 m "
             "wanted" % (("%.0f m" % lost[0]) if lost else "no place"))
    if rows[-1][1]["link"] != "up" or rows[-1][1]["mode"] != "RTL" or \
       "there, RTL asked" in gcs.said:
        told()
        failed("the link not back with the copter in RTL of its failsafe: %s"
               % rows[-1][1])
    if off > 40:
        told()
        failed("the map %.0f m away from the place the copter gives" % off)
    story("""
    The link lost %.0f m out, the copter turned back by itself at %.0f m:
    5 s with no heartbeat of its ground station, the GCS failsafe set
    RTL. Back in reach, the station joined the access point again and
    hears it in RTL. The map stayed within %.0f m of the place the copter
    gives, through the agent, while the wifi was out.""" % (lost[0], far, off))

    step("act 3: the copter lands where it took off")
    rows = watch(gcs, 120, lambda x, st: st["link"] == "up" and
                 not st["armed"])
    hold()
    x, st = rows[-1]
    if st["link"] != "up" or st["armed"] or abs(x) > 5:
        told()
        failed("landing: %s at map x=%.0f, disarmed within 5 m of x=0 "
               "wanted" % (st, x))
    story("""
    Landed %.0f m from where it took off, disarmed.""" % abs(x))
    story(f"""
Things to try:

  the MAVLink frames in the webshark of the air, filter udp.port == 14550:
cloonix cli {NET} cnf kvmwifi sniff=on

  the fixes the copter gives the map:
cloonix cli {NET} ssh drone "tcpdump -n -A -c 4 -i lo udp port 10111"

  stronger radios, 100 mW, then the same flight: in reach all along, the
  ground station asks RTL at 400 m (Ctrl-C once landed):
cloonix cli {NET} cnf drone map power=20
cloonix cli {NET} cnf gcs map power=20
cloonix cli {NET} ssh gcs "pkill -f '^python3 /root/gcs'; python3 /root/gcs.py 15 400"
""")


guarded(main, ["drone", "gcs"])
