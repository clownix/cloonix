#!/usr/bin/env python3
"""kvm_open - an open wifi, and every frame readable on the air.

    ./kvm_open.py [net]             the net defaults to nemo

One access point, one station, no encryption::

      ap  ((( kvmwifi )))  sta
  192.168.7.1         192.168.7.10

In 1997 the IEEE published 802.11: a lan with no cable, the frames carried
by radio between stations and an access point. The first networks were
open, and many still are, in cafes and trains: anyone on the channel reads
every frame. The access point here is hostapd, the station wpa_supplicant,
both written by Jouni Malinen since 2002, and the radios are
mac80211_hwsim, the kernel's simulated card.

The demo wifi/cnt_open.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The ping itself, in clear inside 802.11 data frames:

      cloonix cli nemo cnf kvmwifi sniff=on
      cloonix cli nemo sniff kvmwifi

  In webshark, double-click the air kvmwifi: the ICMP echo is decoded under
  the 802.11 header and the LLC/SNAP header, as it would be on a lan.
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
    NET, capture, erase_net, failed, guarded, hold, need_image, put, run,
    step, story, wait_answer, wait_said)
from wifilib import count_icmp, frames_of, wifi_state

AP_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-open
hw_mode=g
channel=1
auth_algs=1
"""

STA_CONF = """network={
    ssid="cloonix-open"
    key_mgmt=NONE
}
"""


def main():
    need_image("trixie.qcow2")
    story("802.11, 1997: a lan with no cable. hostapd and wpa_supplicant,")
    story("Jouni Malinen, since 2002. An open network: no key at all.")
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

    step("act 1: hostapd makes wlan0 of ap an access point, sta joins it")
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

    step("act 2: the air kvmwifi captured while sta pings the access point")
    run(f"cloonix cli {NET} cnf kvmwifi sniff=on")
    pinged = []
    lines, err = capture(f"cloonix cli {NET} sniff kvmwifi --line", 3,
                         during=lambda: pinged.append(run(
                             f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 192.168.7.1"',
                             check=False)))
    frames = frames_of(lines, err, "kvmwifi")
    out = pinged[0].stdout
    icmp = count_icmp(frames)
    story()
    story("  %d frames on the air, %d of them ICMP readable in clear"
          % (len(frames), icmp))
    story(out.strip().splitlines()[-2] if out.strip() else "no ping output")
    hold()
    if " 0% packet loss" not in out or icmp < 8:
        wifi_state(["ap", "sta"])
        failed("the ping or its capture failed: %d icmp frames" % icmp)
    story("""
Nothing hides the traffic of an open network: the capture of the air reads
the ping as a sniff of a lan would. The next demo, kvm_wpa3.py, is the same
network with a key.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap", "sta"])
