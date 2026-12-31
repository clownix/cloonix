#!/usr/bin/env python3
"""cnt_mesh - three radios in an 802.11s mesh, no access point at all.

    ./cnt_mesh.py [net]             the net defaults to nemo

Three mesh points on one air, one mesh name::

      m1  ((( cntwifi )))  m2  ((( cntwifi )))  m3
   10.42.0.1          10.42.0.2           10.42.0.3

802.11s (2011) makes every radio a relay: the mesh points peer with the
ones they hear and route frames among themselves with HWMP, the protocol
of the standard. The Linux implementation, open80211s, was written at
Cozybit by Javier Cardona and Luis Carlos Cobo, in mac80211 since 2008.

Image: trixie
Size:  3 containers, 1 air

THE PACKET TO CATCH
-------------------
  The mesh beacons and the peering, action frames, on the air:

      cloonix cli nemo cnf cntwifi sniff=on
      cloonix cli nemo sniff cntwifi
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, capture, erase_net, failed, guarded, hold, need_image, run, show,
    step, story, wait_answer)
from wifilib import count_mgmt, frames_of, hwsim_on_host

HOST_MODULES = ("mac80211_hwsim radios=0",)


def mesh_points():
    run(f"""
cloonix cli {NET} ssh m1 "iw dev wlan0 set type mp"
cloonix cli {NET} ssh m1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh m1 "iw dev wlan0 mesh join demomesh freq 2412"
cloonix cli {NET} ssh m1 "ip addr add 10.42.0.1/24 dev wlan0"
cloonix cli {NET} ssh m2 "iw dev wlan0 set type mp"
cloonix cli {NET} ssh m2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh m2 "iw dev wlan0 mesh join demomesh freq 2412"
cloonix cli {NET} ssh m2 "ip addr add 10.42.0.2/24 dev wlan0"
cloonix cli {NET} ssh m3 "iw dev wlan0 set type mp"
cloonix cli {NET} ssh m3 "ip link set dev wlan0 up"
cloonix cli {NET} ssh m3 "iw dev wlan0 mesh join demomesh freq 2412"
cloonix cli {NET} ssh m3 "ip addr add 10.42.0.3/24 dev wlan0"
""")


def main():
    hwsim_on_host()
    need_image("trixie")
    story("802.11s, 2011: every radio a relay. open80211s, Javier Cardona")
    story("and Luis Carlos Cobo at Cozybit, in mac80211 since 2008.")
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf m1 x=-200 y=0
cloonix cli {NET} cnf cntwifi x=0 y=90
cloonix cli {NET} cnf m2 x=0 y=0
cloonix cli {NET} cnf m3 x=200 y=0
""")

    step("three containers, one radio each")
    run(f"""
cloonix cli {NET} add cnt m1 eth=1 trixie wlan=1
cloonix cli {NET} add cnt m2 eth=1 trixie wlan=1
cloonix cli {NET} add cnt m3 eth=1 trixie wlan=1
""")
    wait_answer("m1")
    wait_answer("m2")
    wait_answer("m3")

    step("act 1: each radio a mesh point of demomesh, captured as it peers")
    run(f"cloonix cli {NET} cnf cntwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff cntwifi --line", 6,
                         during=mesh_points)
    frames = frames_of(lines, err, "cntwifi")
    story()
    story("  %d beacons, %d action frames of peering on the air"
          % (count_mgmt(frames, 8), count_mgmt(frames, 13)))
    # the peer links of m1, ESTAB in its station dump
    show(f'cloonix cli {NET} ssh m1 "iw dev wlan0 station dump"')
    dump = ""
    for _ in range(15):
        dump = run(f'cloonix cli {NET} ssh m1 "iw dev wlan0 station dump"',
                   check=False, quiet=True).stdout
        if dump.count("ESTAB") >= 2:
            break
        time.sleep(2)
    story("  m1 has %d peer links established" % dump.count("ESTAB"))
    ping = run(f'cloonix cli {NET} ssh m1 "ping -c 5 -W 2 10.42.0.3"', check=False)
    ok = " 0% packet loss" in ping.stdout
    story("  m1 pings m3: %s" % ("OK" if ok else "FAILS"))
    hold()
    if dump.count("ESTAB") < 2 or not ok:
        failed("the mesh did not form:\n%s" % ping.stdout)
    story("""
No access point: the three radios found each other by their mesh name and
peered, and the ping crossed the mesh.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["m1", "m2", "m3"])
