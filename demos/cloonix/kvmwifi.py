#!/usr/bin/env python3
"""kvmwifi - two virtual machines with a radio each, and a ping over the air.

    ./kvmwifi.py [net]           the net defaults to nemo

The wifi of cloonix/cntwifi.py, played by two kvm::

      k1  (((  kvmwifi  )))  k2
  10.44.0.1              10.44.0.2

wlan=1 gives a kvm a radio, wlan0: the cloonix agent of the guest loads
mac80211_hwsim of the guest kernel and makes the radio, then carries its
frames to the host, where doorways relays them to suid-power, the medium of
every air, which gives them to the other radios of the air. The air is
kvmwifi, the amber lan of the canvas, joined by every kvm radio. The host
loads no module. The two radios join one ad hoc network, no access
point and no key, and ping each other.

Image: trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The ping on the air, decoded under the 802.11 header:

      cloonix cli nemo cnf kvmwifi sniff=on
      cloonix cli nemo sniff kvmwifi

  or double-click the air kvmwifi, then the button Data only of webshark.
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
    NET, capture, erase_net, failed, guarded, hold, need_image, run, step,
    story, wait_answer, wait_said)
from wifilib import count_icmp, frames_of, wifi_state


def main():
    need_image("trixie.qcow2")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf k1 x=-150 y=0
cloonix cli {NET} cnf kvmwifi x=0 y=0
cloonix cli {NET} cnf k2 x=150 y=0
cloonix cli {NET} cnf k1 eth0 angle=270
cloonix cli {NET} cnf k2 eth0 angle=90
""")

    step("two kvm, one radio each, both on the air kvmwifi")
    run(f"""
cloonix cli {NET} add kvm k1 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm k2 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
""")
    wait_answer("k1", 180)
    wait_answer("k2", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got1, _ = wait_said(f'cloonix cli {NET} ssh k1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    got2, _ = wait_said(f'cloonix cli {NET} ssh k2 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not (got1 and got2):
        sys.exit("a kvm has no wlan0 after 60 s: its agent did not make the "
             "radio, the reason is in the syslog of the host")

    step("k1 makes the ad hoc cell, k2 hears it and joins, then k1 pings k2")
    # k1 alone makes the cell 7 s after its join, the IBSS join timeout of
    # mac80211; k2 hears its beacons and joins that cell
    run(f"""
cloonix cli {NET} ssh k1 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh k1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh k1 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh k1 "ip addr add 10.44.0.1/24 dev wlan0"
""")
    made, out = wait_said(f'cloonix cli {NET} ssh k1 "iw dev wlan0 link"',
                          "Joined IBSS", 30)
    if not made:
        sys.exit("k1 made no ad hoc cell:\n" + out)
    cell = out.split("Joined IBSS")[1].split()[0]
    run(f"""
cloonix cli {NET} ssh k2 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh k2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh k2 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh k2 "ip addr add 10.44.0.2/24 dev wlan0"
""")
    joined, out = wait_said(f'cloonix cli {NET} ssh k2 "iw dev wlan0 link"',
                            cell, 30)
    if not joined:
        sys.exit("k2 is not in the cell %s of k1: the beacons of k1 do not "
             "reach k2 over kvmwifi\n%s" % (cell, out))
    ok, out = wait_said(f'cloonix cli {NET} ssh k1 "ping -c 5 -W 2 10.44.0.2"',
                        " 0% packet loss", 60, every=3)
    if not ok:
        wifi_state(["k1", "k2"], air_name="kvmwifi")
        failed("k1 does not ping k2 over the air:\n" + out)

    step("the same ping, caught on the air kvmwifi")
    run(f"cloonix cli {NET} cnf kvmwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff kvmwifi --line", 6,
                         during=lambda: run(f'cloonix cli {NET} ssh k1 '
                                        f'"ping -c 5 -W 2 10.44.0.2"',
                                            check=False))
    frames = frames_of(lines, err, "kvmwifi")
    nb = count_icmp(frames)
    story()
    story("  k1 pings k2 over the air kvmwifi: OK")
    story("  %d ICMP frames caught on the air, %d frames in all"
          % (nb, len(frames)))
    story()
    hold()
    if not nb:
        failed("the ping went, but the capture of kvmwifi shows no ICMP")
    story(f"""
Two kvm radios, one air, a ping. The network is left up. The capture of
the air:
cloonix cli {NET} sniff kvmwifi""")


guarded(main, ["k1", "k2"])
