#!/usr/bin/env python3
"""kvm_denm - a warning of a stopped car, carried by the cars between.

    ./kvm_denm.py [net]             the net defaults to nemo

Three cars on a road along the x axis of the map of the net, 200 m apart,
each a radio in OCB mode on channel 178, 5890 MHz, 20 MHz wide, as in
cnt_v2x. car1 is stopped: socktap of Vanetza repeats every second a DENM,
a Decentralized Environmental Notification Message, of cause 94, a
stationary vehicle, to a circle of 1000 m around it; every car in the
circle sends each DENM on once, the first time it hears it::

      car1 ((( 200 m ))) car2 ((( 200 m ))) car3
      x=0, stopped       x=200              x=400
      sends the DENM     sends it on        hears it

A car of 23 dBm on an open road is heard to about 250 m: car3 never hears
car1, nor its CAMs, yet it gets its DENM through car2.

  ACT 1  car3 hears the CAMs of car2 only, and the DENM of car1: the
         place of the stopped car in it, 400 m away.
  ACT 2  car2 drives away north: car3 no longer hears the warning.
  ACT 3  car3 drives toward car1: at about 250 m it hears its DENM and
         its CAMs straight from it.

The demo wifi/cnt_denm.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: v2x_trixie.qcow2
Size:  3 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The DENM of car1 from car1 then from car2, one hop less, the source
  still car1 in GeoNetworking; the webshark of the air decodes its
  GeoBroadcast, its area, BTP and the station of the DENM, filter
  its.messageID == 1:

      cloonix cli nemo cnf kvmwifi sniff=on
"""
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
    NET, erase_net, failed, guarded, hold, need_image, run, step, story,
    wait_answer, wait_said)
from itslib import Heard, metres

HISTORY = """\
ETSI published the DENM in September 2014: a station that sees a hazard sends
a warning to an area around it, and the stations of the area send it on, so it
goes farther than the radio of the first.

Today: Volkswagen counted in October 2025 more than two million cars of Europe
that have it; breakdown services send the same warnings.
"""


def from_car1(node):
    """the distance of node to car1, stopped at x=0 y=0 of the map"""
    out = run(f"cloonix cli {NET} dump map", check=False).stdout
    m = re.search(r"\n\s*%s\s+x=(-?[\d.]+) y=(-?[\d.]+)" % node, out)
    if not m:
        sys.exit("dump map does not place %s:\n%s" % (node, out))
    return math.hypot(float(m.group(1)), float(m.group(2)))


def drive(node, heard, secs, until):
    """A line every 2 s: the distance of node to car1 on the map, the DENMs
    and the CAMs of car1 car3 heard, those of car2; the rows (distance,
    DENMs of car1, CAMs of car1, CAMs of car2). until(distance) ends the
    drive before secs."""
    story("    %s to car1   DENMs of car1   CAMs of car1   CAMs of car2"
          % node)
    rows, t0 = [], time.time()
    while time.time() - t0 < secs:
        time.sleep(2)
        d = from_car1(node)
        cams, denms = heard.new()
        row = (d, len([x for x in denms if x["station"] == 1]),
               len([c for c in cams if c["station"] == 1]),
               len([c for c in cams if c["station"] == 2]))
        story("      %5.0f m        %4d            %4d           %4d" % row)
        rows.append(row)
        if until(d):
            break
    return rows


def main():
    need_image("v2x_trixie.qcow2")
    story(HISTORY)
    story("""
      car1 ((( 200 m ))) car2 ((( 200 m ))) car3
      stopped

    car1 warns of itself, car2 carries the warning to car3.
""")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf car1 x=-220 y=0
cloonix cli {NET} cnf car2 x=0 y=0
cloonix cli {NET} cnf car3 x=220 y=0
cloonix cli {NET} cnf kvmwifi x=0 y=-110
""")

    step("three cars, one radio each, the air of an open road")
    run(f"""
cloonix cli {NET} add kvm car1 ram=1000 cpu=2 eth=1 v2x_trixie.qcow2 wlan=1
cloonix cli {NET} add kvm car2 ram=1000 cpu=2 eth=1 v2x_trixie.qcow2 wlan=1
cloonix cli {NET} add kvm car3 ram=1000 cpu=2 eth=1 v2x_trixie.qcow2 wlan=1
""")
    wait_answer("car1", 180)
    wait_answer("car2", 180)
    wait_answer("car3", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh car1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("car1 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh car2 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("car2 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh car3 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("car3 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    # 802.11p: each radio outside the context of a BSS, on channel 178, 20 MHz
    # wide, hwsim having no rate of 10 MHz; gpsd on the place the map gives,
    # socktap of Vanetza sending its CAM every 500 ms, car1 its DENM of cause
    # 94, a stationary vehicle, each printing what it hears
    run(f"""
cloonix cli {NET} cnf kvmwifi env=open
cloonix cli {NET} cnf car1 map x=0 y=0 power=23 gps=on
cloonix cli {NET} cnf car2 map x=200 y=0 power=23 gps=on
cloonix cli {NET} cnf car3 map x=400 y=0 power=23 gps=on
cloonix cli {NET} ssh car1 "ip link set dev wlan0 down"
cloonix cli {NET} ssh car1 "iw dev wlan0 set type ocb"
cloonix cli {NET} ssh car1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh car1 "iw dev wlan0 ocb join 5890 NOHT"
cloonix cli {NET} ssh car2 "ip link set dev wlan0 down"
cloonix cli {NET} ssh car2 "iw dev wlan0 set type ocb"
cloonix cli {NET} ssh car2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh car2 "iw dev wlan0 ocb join 5890 NOHT"
cloonix cli {NET} ssh car3 "ip link set dev wlan0 down"
cloonix cli {NET} ssh car3 "iw dev wlan0 set type ocb"
cloonix cli {NET} ssh car3 "ip link set dev wlan0 up"
cloonix cli {NET} ssh car3 "iw dev wlan0 ocb join 5890 NOHT"
""")
    info1 = run(f'cloonix cli {NET} ssh car1 "iw dev wlan0 info"').stdout
    info2 = run(f'cloonix cli {NET} ssh car2 "iw dev wlan0 info"').stdout
    info3 = run(f'cloonix cli {NET} ssh car3 "iw dev wlan0 info"').stdout
    if not all("(5890 MHz), width: 20 MHz" in i for i in (info1, info2, info3)):
        sys.exit("a wlan0 not on 5890 MHz 20 MHz wide after ocb join:\n%s\n%s\n%s"
                 % (info1, info2, info3))
    run(f"""
cloonix cli {NET} ssh car1 "gpsd -n udp://127.0.0.1:10110"
cloonix cli {NET} ssh car1 "socktap -i wlan0 -p gpsd --station-id 1 --cam-interval 500 --print-rx-cam -a ca den --denm-cause 94 </dev/null >/tmp/its.log 2>&1 &"
cloonix cli {NET} ssh car2 "gpsd -n udp://127.0.0.1:10110"
cloonix cli {NET} ssh car2 "socktap -i wlan0 -p gpsd --station-id 2 --cam-interval 500 --print-rx-cam -a ca den </dev/null >/tmp/its.log 2>&1 &"
cloonix cli {NET} ssh car3 "gpsd -n udp://127.0.0.1:10110"
cloonix cli {NET} ssh car3 "socktap -i wlan0 -p gpsd --station-id 3 --cam-interval 500 --print-rx-cam -a ca den </dev/null >/tmp/its.log 2>&1 &"
""")
    # what each car prints in /tmp/its.log, read as it grows
    heard2, heard3 = Heard("car2"), Heard("car3")

    step("act 1: car1 stopped, its DENM reaches car3 through car2")
    time.sleep(8)
    cams3, denms3 = heard3.new()
    cams2 = heard2.new()[0]
    warn = [x for x in denms3 if x["station"] == 1]
    of1 = [c for c in cams3 if c["station"] == 1]
    of2 = [c for c in cams3 if c["station"] == 2]
    car3 = [c for c in cams2 if c["station"] == 3]
    if len(warn) < 3 or len(of1) > 1 or len(of2) < 3 or not car3 or \
       any(x["cause"] != 94 for x in warn):
        sys.exit("in 8 s car3 heard %d DENMs of car1, %d CAMs of car1, %d "
             "of car2, car2 %d CAMs of car3; 3 DENMs of cause 94 and "
             "more, 1 CAM of car1 at most, 3 of car2 and more, 1 of "
             "car3 wanted:\n%s"
                 % (len(warn), len(of1), len(of2), len(car3),
                    run(f'cloonix cli {NET} ssh car3 "tail -n 20 /tmp/its.log"',
                        check=False).stdout))
    gap = metres(warn[-1], car3[-1])
    story("  car3 heard %d CAMs of car2, %d of car1" % (len(of2), len(of1)))
    story("  car3 heard %d DENMs of station 1, cause %d, a stationary "
      "vehicle" % (len(warn), warn[-1]["cause"]))
    story("  the stopped car at lat %.6f lon %.6f, %.0f m from car3"
          % (warn[-1]["lat"], warn[-1]["lon"], gap))
    hold()
    if abs(gap - 400) > 10:
        failed("the place of the DENM is %.0f m from car3, the map 400 m" % gap)
    story("""
    Out of reach of car1, car3 gets its DENM all the same: car2, in the
    circle of the DENM, sends it on, its GeoNetworking source still
    car1.""")

    step("act 2: car2 drives away north, the chain is broken")
    run(f"cloonix cli {NET} cnf car2 map speed=90 heading=90")
    rows = drive("car2", heard3, 24, lambda d: d > 420)
    run(f"cloonix cli {NET} cnf car2 map speed=0")
    hold()
    near = [r for r in rows if r[0] <= 230]
    far = [r for r in rows if r[0] >= 350]
    if (not near) or not any(r[1] for r in near) or \
       (not far) or any(r[1] for r in far):
        sys.exit("car2 away: %s; DENMs at car3 while car2 is under 230 m "
             "from car1, none from 350 m wanted"
                 % [(round(r[0]), r[1]) for r in rows])
    story("""
    car2 far from both, no car carries the DENM between car1 and car3:
    the warning goes only as far as cars in reach of one another.""")

    step("act 3: car3 drives toward the stopped car")
    run(f"cloonix cli {NET} cnf car3 map speed=90 heading=180")
    rows = drive("car3", heard3, 20, lambda d: d < 120)
    run(f"cloonix cli {NET} cnf car3 map speed=0")
    hold()
    near = [r for r in rows if r[0] <= 180]
    if (not near) or not all(r[1] and r[2] for r in near):
        sys.exit("car3 toward car1: %s; DENMs and CAMs of car1 under 180 m "
             "wanted" % [(round(r[0]), r[1], r[2]) for r in rows])
    first = max(r[0] for r in rows if r[1])
    story("""
    car3 heard the DENM of car1 again %.0f m away, its CAMs with it:
    straight from car1 now, within the reach of its radio.""" % first)
    story(f"""
Things to try:

  the DENMs in the webshark of the air, filter its.messageID == 1:
cloonix cli {NET} cnf kvmwifi sniff=on

  car2 and car3 back where they were, the DENM through car2 again:
cloonix cli {NET} cnf car2 map x=200 y=0
cloonix cli {NET} cnf car3 map x=400 y=0

  the last DENMs car3 received:
cloonix cli {NET} ssh car3 "grep DENM /tmp/its.log | tail -n 3"
""")


guarded(main, ["car1", "car2", "car3"])
