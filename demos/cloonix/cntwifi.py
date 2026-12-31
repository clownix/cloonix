#!/usr/bin/env python3
"""cntwifi - two containers with a radio each, and a ping over the air.

    ./cntwifi.py [net]           the net defaults to nemo

The first wifi network, the smallest one::

      w1  (((  cntwifi  )))  w2
  10.43.0.1              10.43.0.2

wlan=1 gives a container a radio, wlan0. Every radio starts on the air
"cntwifi", the amber lan of the canvas. The two radios join one ad hoc
network, no access point and no key, and ping each other. Package 10 of the
course, wifi/, has the access points, WPA2, WPA3, a bridge, roaming and a
mesh.

Image: trixie
Size:  2 containers, 1 air

THE PACKET TO CATCH
-------------------
  The ping on the air, decoded under the 802.11 header:

      cloonix cli nemo cnf cntwifi sniff=on
      cloonix cli nemo sniff cntwifi

  or double-click the air cntwifi, then the button Data only of webshark.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, run, step, story,
    wait_answer, wait_said)
from wifilib import hwsim_on_host, wifi_state

HOST_MODULES = ("mac80211_hwsim radios=0",)


def main():
    hwsim_on_host()
    need_image("trixie")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf w1 x=-150 y=0
cloonix cli {NET} cnf cntwifi x=0 y=0
cloonix cli {NET} cnf w2 x=150 y=0
""")

    step("two containers, one radio each, both on the air cntwifi")
    run(f"""
cloonix cli {NET} add cnt w1 eth=1 trixie wlan=1
cloonix cli {NET} add cnt w2 eth=1 trixie wlan=1
""")
    wait_answer("w1")
    wait_answer("w2")

    step("w1 makes the ad hoc cell, w2 hears it and joins, then w1 pings w2")
    # w1 alone makes the cell 7 s after its join, the IBSS join timeout of
    # mac80211; w2 hears its beacons and joins that cell
    run(f"""
cloonix cli {NET} ssh w1 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh w1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh w1 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh w1 "ip addr add 10.43.0.1/24 dev wlan0"
""")
    made, out = wait_said(f'cloonix cli {NET} ssh w1 "iw dev wlan0 link"',
                          "Joined IBSS", 30)
    if not made:
        sys.exit("w1 made no ad hoc cell:\n" + out)
    cell = out.split("Joined IBSS")[1].split()[0]
    run(f"""
cloonix cli {NET} ssh w2 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh w2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh w2 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh w2 "ip addr add 10.43.0.2/24 dev wlan0"
""")
    joined, out = wait_said(f'cloonix cli {NET} ssh w2 "iw dev wlan0 link"',
                            cell, 30)
    if not joined:
        sys.exit("w2 is not in the cell %s of w1: the beacons of w1 do not "
             "reach w2 over cntwifi\n%s" % (cell, out))
    ok, out = wait_said(f'cloonix cli {NET} ssh w1 "ping -c 5 -W 2 10.43.0.2"',
                        " 0% packet loss", 60, every=3)
    if not ok:
        wifi_state(["w1", "w2"], air_name="cntwifi")
        failed("w1 does not ping w2 over the air:\n" + out)
    story()
    story("  w1 pings w2 over the air: %s" % ("OK" if ok else "FAILS"))
    hold()
    story(f"""
Two radios, one air, a ping. The network is left up. The capture of the
air, and the other wifi demos:
cloonix cli {NET} cnf cntwifi sniff=on
cloonix cli {NET} sniff cntwifi
cloonix cli {NET} demo wifi/cnt_wpa2.py""")


guarded(main, ["w1", "w2"])
