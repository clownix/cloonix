#!/usr/bin/env python3
"""kvm_walk - a station walking away, its signal and rate falling.

    ./kvm_walk.py [net]             the net defaults to nemo

One access point at the origin of the map of the net, one station placed
along the x axis, metres from it::

      ap  ((( kvmwifi )))  sta
     x=0                   x=5, 15, 25, 40, 60, 80, 200
  192.168.7.1         192.168.7.10

A radio wave spreads as it goes: Harald Friis wrote the loss of free space
at Bell Labs in 1946, and walls make it fall faster. A frame is decoded
when its signal stands far enough above the noise, the more bits a symbol
carries the farther, so a station picks its rate by what gets through:
minstrel, written by Derek Smithies for MadWifi in 2005 and brought into
Linux by Felix Fietkau, tries the rates and keeps the best. Here the air
places each radio on the map of the net and gives every frame the signal
of its distance.

The demo wifi/cnt_walk.py played by kvm: the agent of each guest decides
each unicast of its radio by the snr of the link the air tells it.

Image: trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The signal the station reads and the throughput minstrel expects of
  its best rate, at each place:

      cloonix cli nemo cnf sta map x=40 y=0
      cloonix cli nemo cnf kvmwifi show
      cloonix cli nemo ssh sta "iw dev wlan0 link"
      cloonix cli nemo ssh sta "iw dev wlan0 station dump"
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
    NET, erase_net, failed, guarded, hold, need_image, put, run, step,
    story, wait_answer, wait_said)
from wifilib import wifi_state

AP_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-walk
hw_mode=g
channel=1
ieee80211n=1
"""

STA_CONF = """network={
    ssid="cloonix-walk"
    key_mgmt=NONE
}
"""


def main():
    need_image("trixie.qcow2")
    story("Friis, 1946: the loss of a wave in free space. minstrel, Derek")
    story("Smithies 2005: the rate that gets through. A station walking away.")
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf ap x=-150 y=0
cloonix cli {NET} cnf kvmwifi x=0 y=0
cloonix cli {NET} cnf sta x=150 y=0
""")

    step("an access point and a station, one radio each")
    run(f"""
cloonix cli {NET} add kvm ap ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm sta ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
""")
    wait_answer("ap", 180)
    wait_answer("sta", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")

    step("act 1: the two placed on the map, 5 m apart, the station joins")
    run(f"""
cloonix cli {NET} cnf ap map x=0 y=0
cloonix cli {NET} cnf sta map x=5 y=0
""")
    put("ap", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap did not come up:\n" + log)
    put("sta", "/etc/wpa_wlan0.conf", STA_CONF)
    run(f"""
cloonix cli {NET} ssh sta "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
                            "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        failed("sta did not join:\n" + log)
    run(f"""
cloonix cli {NET} ssh ap "ip addr add 192.168.7.1/24 dev wlan0 && ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "ip addr add 192.168.7.10/24 dev wlan0 && ip link set dev wlan0 up"
""")
    ok, out = wait_said(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 192.168.7.1"',
                        " 0% packet loss", 60, every=3)
    if not ok:
        wifi_state(["ap", "sta"], air_name="kvmwifi")
        sys.exit("sta does not ping the access point over the air:\n" + out)
    r = run(f"cloonix cli {NET} cnf kvmwifi show", check=False)
    for line in r.stdout.splitlines():
        story("  " + line)
    hold()

    step("act 2: the station placed farther, at each place 10 echoes")
    story()
    story("  distance   signal     throughput   echoes")
    # at each place 50 frames that let minstrel try the rates, then 10 echoes
    # counted; the signal of iw link, the throughput minstrel expects of its
    # best rate, in the station dump
    table = []
    for d in (5, 15, 25, 40, 60, 80, 200):
        run(f"cloonix cli {NET} cnf sta map x={d} y=0")
        time.sleep(1)
        run(f'cloonix cli {NET} ssh sta "ping -q -c 50 -i 0.02 -W 1 192.168.7.1"', check=False)
        echoes = run(f'cloonix cli {NET} ssh sta "ping -c 10 -i 0.2 -W 1 192.168.7.1"', check=False).stdout
        link = run(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"', check=False).stdout
        dump = run(f'cloonix cli {NET} ssh sta "iw dev wlan0 station dump"', check=False).stdout
        got = re.search(r"(\d+) received", echoes)
        got = int(got.group(1)) if got else 0
        sig = re.search(r"signal: (-?\d+) dBm", link)
        sig = sig.group(1) if sig else "-"
        # iw prints the kb/s of it as %u.%u, the thousandths not padded
        tput = re.search(r"expected throughput:\s*(\d+)\.(\d+)Mbps", dump)
        tput = ("%.1f" % (int(tput.group(1)) + int(tput.group(2)) / 1000.0)
                if tput else "-")
        table.append((d, got, tput))
        story("  %5d m   %4s dBm   %6s Mb/s   %2d of 10" % (d, sig, tput, got))
    hold()
    if table[0][1] < 9 or table[-1][1] > 0:
        wifi_state(["ap", "sta"], air_name="kvmwifi")
        failed("the walk: %s, every echo at 5 m and none at 200 m wanted"
               % table)
    tputs = [float(t) for d, got, t in table if got and t != "-"]
    if len(tputs) < 2 or tputs[0] <= tputs[-1]:
        failed("the walk: %s, a throughput at 5 m above that of the last "
           "place in reach wanted" % table)

    step("act 3: back at 5 m, then riding away at 18 km/h")
    run(f"""
cloonix cli {NET} ssh sta ": > /tmp/wpa_wlan0.log"
cloonix cli {NET} cnf sta map x=5 y=0
""")
    back, _ = wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
                        "CTRL-EVENT-CONNECTED", 60)
    if not back:
        back, _ = wait_said(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"',
                            "Connected to", 30)
    if not back:
        wifi_state(["ap", "sta"], air_name="kvmwifi")
        sys.exit("back at 5 m, sta does not join again")
    run(f"cloonix cli {NET} cnf sta map speed=18 heading=0")
    t0 = time.time()
    link = ""
    while time.time() - t0 < 60:
        link = run(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"',
                   check=False, quiet=True).stdout
        sig = re.search(r"signal: (-?\d+) dBm", link)
        story("  %4.0f m  %s" % (5 + 5 * (time.time() - t0),
                                 ("%s dBm" % sig.group(1)) if sig else
                                 "not connected"))
        if "Not connected" in link:
            break
        time.sleep(2)
    hold()
    if "Not connected" not in link:
        failed("riding away, sta keeps its access point")

    step("act 4: home again, the station joins its access point")
    run(f"""
cloonix cli {NET} ssh sta ": > /tmp/wpa_wlan0.log"
cloonix cli {NET} cnf sta map x=5 y=0 speed=0
""")
    back, _ = wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
                        "CTRL-EVENT-CONNECTED", 60)
    if not back:
        back, _ = wait_said(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"',
                            "Connected to", 30)
    if not back:
        wifi_state(["ap", "sta"], air_name="kvmwifi")
        failed("home again, sta does not join")
    ok, out = wait_said(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 192.168.7.1"',
                        " 0% packet loss", 60, every=3)
    if not ok:
        wifi_state(["ap", "sta"], air_name="kvmwifi")
        failed("sta does not ping the access point over the air:\n" + out)
    else:
        story("  back at 5 m: joined again, every echo answered")
        hold()
    story("""
Each metre farther took signal away; the throughput minstrel expects followed
the signal down, then no frame got through and the station lost its access
point. The next demo,
kvm_wpa3.py, is a network with a key.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap", "sta"])
