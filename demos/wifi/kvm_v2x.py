#!/usr/bin/env python3
"""kvm_v2x - two cars telling each other where they are, 802.11p.

    ./kvm_v2x.py [net]              the net defaults to nemo

Two cars on a road along the x axis of the map of the net, each a radio
in OCB mode, outside the context of a BSS: no access point and no
association, channel 178, 5890 MHz, 20 MHz wide: hwsim has no rate of
10 MHz, the width of 802.11p. gpsd reads the place of its car from the
map (gps=on), socktap of Vanetza sends a CAM, a Cooperative Awareness
Message, every 500 ms and prints those it hears::

      car2 ((( kvmwifi, 802.11p, 5890 MHz )))  car1
      x=0                                      x=50, then 90 km/h
   station 2                                   station 1

A CAM carries the station, its place, its speed and its heading, over
GeoNetworking and BTP, straight on the radio: no ip address anywhere.

  ACT 1  both parked 50 m apart: each hears the other, the distance
         between the two places of the CAMs is the distance on the map.
  ACT 2  car1 drives away at 90 km/h: its CAMs carry its speed and its
         heading; fewer reach car2 from about 250 m, then none.
  ACT 3  car1 turns back: its CAMs reach car2 again.

The demo wifi/cnt_v2x.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: v2x_trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The CAMs on the air: 802.11, LLC of type 0x8947, GeoNetworking, BTP;
  the webshark of the air decodes the single hop broadcast, the place,
  the speed and the heading of the car, BTP and the station of the CAM,
  filter btpb.dstport == 2001:

      cloonix cli nemo cnf kvmwifi sniff=on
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
    NET, erase_net, failed, guarded, hold, need_image, run, step, story,
    wait_answer, wait_said)
from itslib import Heard, metres

HISTORY = """\
The United States gave a band at 5.9 GHz to the cars in 1999, Europe in 2008.
IEEE published 802.11p in 2010: a wifi with nothing to join. ETSI built on it
a message, the CAM, where each car tells its place and its speed. The
Volkswagen Golf 8, in 2019, was the first large series to have it. Vanetza,
from Ingolstadt, is the software here.

Today: cars and roadside units of Europe exchange CAMs; the United States
chose the cellular form, C-V2X, in 2020.
"""


def apart():
    """the distance of the two cars on the map"""
    out = run(f"cloonix cli {NET} dump map", check=False).stdout
    x = [re.search(r"\n\s*%s\s+x=(-?[\d.]+)" % n, out) for n in ("car1", "car2")]
    if not all(x):
        sys.exit("dump map does not place both cars:\n%s" % out)
    return abs(float(x[0].group(1)) - float(x[1].group(1)))


def drive(heard, parked, secs, until):
    """A line every 2 s: the distance on the map, the CAMs of car1 car2
    heard, the distance from the last of them to car2, its speed and its
    heading; the rows (map distance, CAMs heard). until(distance) ends the
    drive before secs."""
    story("    map      CAMs   CAM distance   speed      heading")
    rows, t0 = [], time.time()
    while time.time() - t0 < secs:
        time.sleep(2)
        d = apart()
        cams = [c for c in heard.new()[0] if c["station"] == 1]
        if cams:
            c = cams[-1]
            story("  %5.0f m   %4d   %8.0f m   %4.0f km/h  %5.1f deg"
                  % (d, len(cams), metres(c, parked), c["kmh"],
                     c["heading"]))
        else:
            story("  %5.0f m   %4d          -          -          -"
                  % (d, 0))
        rows.append((d, cams))
        if until(d):
            break
    return rows


def main():
    need_image("v2x_trixie.qcow2")
    story(HISTORY)
    story("""
      car2 ((( 802.11p, 5890 MHz )))  car1

    Two cars, each telling where it is in a CAM every 500 ms.
""")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf car2 x=-150 y=0
cloonix cli {NET} cnf kvmwifi x=0 y=0
cloonix cli {NET} cnf car1 x=150 y=0
""")

    step("two cars, one radio each, the air of an open road")
    run(f"""
cloonix cli {NET} add kvm car1 ram=1000 cpu=2 eth=1 v2x_trixie.qcow2 wlan=1
cloonix cli {NET} add kvm car2 ram=1000 cpu=2 eth=1 v2x_trixie.qcow2 wlan=1
""")
    wait_answer("car1", 180)
    wait_answer("car2", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh car1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("car1 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh car2 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("car2 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    # 802.11p: each radio outside the context of a BSS, on channel 178, 20 MHz
    # wide, hwsim having no rate of 10 MHz; gpsd on the place the map gives,
    # socktap of Vanetza sending its CAM every 500 ms, printing what it hears
    run(f"""
cloonix cli {NET} cnf kvmwifi env=open
cloonix cli {NET} cnf car2 map x=0 y=0 power=23 gps=on
cloonix cli {NET} cnf car1 map x=50 y=0 power=23 gps=on
cloonix cli {NET} ssh car1 "ip link set dev wlan0 down"
cloonix cli {NET} ssh car1 "iw dev wlan0 set type ocb"
cloonix cli {NET} ssh car1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh car1 "iw dev wlan0 ocb join 5890 NOHT"
cloonix cli {NET} ssh car2 "ip link set dev wlan0 down"
cloonix cli {NET} ssh car2 "iw dev wlan0 set type ocb"
cloonix cli {NET} ssh car2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh car2 "iw dev wlan0 ocb join 5890 NOHT"
""")
    info1 = run(f'cloonix cli {NET} ssh car1 "iw dev wlan0 info"').stdout
    info2 = run(f'cloonix cli {NET} ssh car2 "iw dev wlan0 info"').stdout
    if "(5890 MHz), width: 20 MHz" not in info1 or \
       "(5890 MHz), width: 20 MHz" not in info2:
        sys.exit("a wlan0 not on 5890 MHz 20 MHz wide after ocb join:\n%s\n%s"
                 % (info1, info2))
    run(f"""
cloonix cli {NET} ssh car1 "gpsd -n udp://127.0.0.1:10110"
cloonix cli {NET} ssh car1 "socktap -i wlan0 -p gpsd --station-id 1 --cam-interval 500 --print-rx-cam </dev/null >/tmp/its.log 2>&1 &"
cloonix cli {NET} ssh car2 "gpsd -n udp://127.0.0.1:10110"
cloonix cli {NET} ssh car2 "socktap -i wlan0 -p gpsd --station-id 2 --cam-interval 500 --print-rx-cam </dev/null >/tmp/its.log 2>&1 &"
""")
    # what each car prints in /tmp/its.log, read as it grows
    heard1, heard2 = Heard("car1"), Heard("car2")

    step("act 1: both parked 50 m apart, each hears the other")
    time.sleep(6)
    of1 = [c for c in heard2.new()[0] if c["station"] == 1]
    of2 = [c for c in heard1.new()[0] if c["station"] == 2]
    if len(of1) < 3 or len(of2) < 3:
        sys.exit("parked 50 m apart: car2 heard %d CAMs of car1, car1 %d of "
             "car2 in 6 s, 3 and more each wanted:\n%s"
                 % (len(of1), len(of2),
                    run(f'cloonix cli {NET} ssh car2 "tail -n 20 /tmp/its.log"',
                        check=False).stdout))
    parked = of2[-1]
    gap = metres(of1[-1], parked)
    for who, c in (("car2 heard", of1[-1]), ("car1 heard", parked)):
        story("  %s station %d at lat %.6f lon %.6f, %.0f km/h"
              % (who, c["station"], c["lat"], c["lon"], c["kmh"]))
    story("  the two places %.1f m apart" % gap)
    hold()
    if abs(gap - 50) > 5:
        failed("the places of the CAMs are %.1f m apart, the map 50 m" % gap)

    step("act 2: car1 drives away at 90 km/h")
    run(f"cloonix cli {NET} cnf car1 map speed=90 heading=0")
    rows = drive(heard2, parked, 24, lambda d: d > 550)
    run(f"cloonix cli {NET} cnf car1 map speed=0")
    hold()
    near = [r for r in rows if r[0] <= 200]
    far = [r for r in rows if r[0] >= 450]
    moving = [c for r in rows for c in r[1]
              if abs(c["kmh"] - 90) < 1 and abs(c["heading"] - 90) < 1]
    if (not near) or max(len(r[1]) for r in near) < 3 or \
       (not far) or any(r[1] for r in far) or not moving:
        failed("driving away: %s; 3 CAMs and more in 2 s under 200 m, "
           "none from 450 m and a CAM of 90 km/h east wanted"
               % [(round(r[0]), len(r[1])) for r in rows])
    story("""
    Under 200 m every CAM of car1 reached car2, beyond 450 m none: the
    signal of 23 dBm at 5890 MHz on an open road falls under what the
    rate of 6 Mbit/s of a broadcast needs. The CAM carried 90 km/h and
    a heading of 90 degrees, east, from the place gpsd read.""")

    step("act 3: car1 turns back toward car2")
    run(f"cloonix cli {NET} cnf car1 map speed=90 heading=180")
    rows = drive(heard2, parked, 30, lambda d: d < 100)
    run(f"cloonix cli {NET} cnf car1 map speed=0")
    hold()
    back = [r for r in rows if r[0] <= 200]
    if (not back) or max(len(r[1]) for r in back) < 3:
        failed("coming back: %s; 3 CAMs and more in 2 s under 200 m "
           "wanted" % [(round(r[0]), len(r[1])) for r in rows])
    story("""
    Back under 250 m the CAMs of car1 reach car2 again: no association to
    redo, a station of 802.11p is heard as soon as it is in reach.""")
    story(f"""
Things to try:

  the CAMs in the webshark of the air, filter btpb.dstport == 2001:
cloonix cli {NET} cnf kvmwifi sniff=on

  a stronger car, heard farther:
cloonix cli {NET} cnf car1 map power=30

  the fixes gpsd reads in car2:
cloonix cli {NET} ssh car2 "gpspipe -w -n 6"
""")


guarded(main, ["car1", "car2"])
