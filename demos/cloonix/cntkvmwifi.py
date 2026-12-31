#!/usr/bin/env python3
"""cntkvmwifi - a container and a kvm, a radio each, and a ping over the air.

    ./cntkvmwifi.py [net]        the net defaults to nemo

The wifi of cloonix/cntwifi.py and cloonix/kvmwifi.py, played by a container
and a kvm on one air::

      c1  (((  cntwifi  )))  k1
  10.45.0.1              10.45.0.2

wlan=1 gives each a radio, wlan0. The radio of the container is made by
suid-power in the kernel of the host, the radio of the kvm by the cloonix
agent in the kernel of the guest; suid-power is the medium of every air, so
both kinds meet on one air. The container radio starts on the air cntwifi,
the kvm radio on kvmwifi: one plug puts the kvm radio on cntwifi. The two
radios join one ad hoc network, no access point and no key, and ping each
other both ways.

Image: trixie, trixie.qcow2
Size:  1 cnt, 1 kvm, 1 air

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
    NET, capture, erase_net, failed, guarded, hold, need_image, run, step,
    story, wait_answer, wait_said)
from wifilib import count_icmp, frames_of, hwsim_on_host, wifi_state

HOST_MODULES = ("mac80211_hwsim radios=0",)


def main():
    hwsim_on_host()
    need_image("trixie")
    need_image("trixie.qcow2")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf c1 x=-150 y=0
cloonix cli {NET} cnf cntwifi x=0 y=0
cloonix cli {NET} cnf k1 x=150 y=0
cloonix cli {NET} cnf c1 eth0 angle=270
cloonix cli {NET} cnf k1 eth0 angle=90
""")

    step("a container and a kvm, one radio each")
    run(f"""
cloonix cli {NET} add cnt c1 eth=1 trixie wlan=1
cloonix cli {NET} add kvm k1 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
""")
    wait_answer("c1")
    wait_answer("k1", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh k1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("k1 has no wlan0 after 60 s: its agent did not make the radio, "
             "the reason is in the syslog of the host")

    step("the radio of the kvm put on cntwifi, the air of the container")
    run(f"cloonix cli {NET} plug k1 wlan0 cntwifi")

    step("c1 makes the ad hoc cell, k1 hears it and joins")
    # c1 alone makes the cell 7 s after its join, the IBSS join timeout of
    # mac80211; k1 hears its beacons and joins that cell
    run(f"""
cloonix cli {NET} ssh c1 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh c1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh c1 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh c1 "ip addr add 10.45.0.1/24 dev wlan0"
""")
    made, out = wait_said(f'cloonix cli {NET} ssh c1 "iw dev wlan0 link"',
                          "Joined IBSS", 30)
    if not made:
        sys.exit("c1 made no ad hoc cell:\n" + out)
    cell = out.split("Joined IBSS")[1].split()[0]
    run(f"""
cloonix cli {NET} ssh k1 "iw dev wlan0 set type ibss"
cloonix cli {NET} ssh k1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh k1 "iw dev wlan0 ibss join demoadhoc 2412"
cloonix cli {NET} ssh k1 "ip addr add 10.45.0.2/24 dev wlan0"
""")
    joined, out = wait_said(f'cloonix cli {NET} ssh k1 "iw dev wlan0 link"',
                            cell, 30)
    if not joined:
        sys.exit("k1 is not in the cell %s of c1: the beacons of c1 do not "
             "reach k1 over cntwifi\n%s" % (cell, out))

    step("c1 pings k1, k1 pings c1")
    ok1, out1 = wait_said(f'cloonix cli {NET} ssh c1 "ping -c 5 -W 2 10.45.0.2"',
                          " 0% packet loss", 60, every=3)
    ok2, out2 = wait_said(f'cloonix cli {NET} ssh k1 "ping -c 5 -W 2 10.45.0.1"',
                          " 0% packet loss", 60, every=3)
    if not (ok1 and ok2):
        wifi_state(["c1", "k1"], air_name="cntwifi")
        failed("c1 and k1 do not ping each other over the air:\n%s\n%s"
               % (out1, out2))

    step("the same ping, caught on the air cntwifi")
    run(f"cloonix cli {NET} cnf cntwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff cntwifi --line", 6,
                         during=lambda: run(f'cloonix cli {NET} ssh k1 '
                                        f'"ping -c 5 -W 2 10.45.0.1"',
                                            check=False))
    frames = frames_of(lines, err, "cntwifi")
    nb = count_icmp(frames)
    story()
    story("  c1 and k1 ping each other over the air cntwifi: OK")
    story("  %d ICMP frames caught on the air, %d frames in all"
          % (nb, len(frames)))
    story()
    hold()
    if not nb:
        failed("the ping went, but the capture of cntwifi shows no ICMP")
    story(f"""
A container radio and a kvm radio, one air, a ping. The network is left up.
The capture of the air:
cloonix cli {NET} sniff cntwifi""")


guarded(main, ["c1", "k1"])
