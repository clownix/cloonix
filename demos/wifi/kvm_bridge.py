#!/usr/bin/env python3
"""kvm_bridge - an access point bridging the air to a wired lan.

    ./kvm_bridge.py [net]           the net defaults to nemo

A station on the air reaches a server on a cable through the AP::

      sta  ((( kvmwifi )))  ap ==br0== lan1 -- srv
  10.40.0.10                                 10.40.0.1

A home box does exactly this: its radio and its ethernet ports are one
bridge, one subnet. The Linux bridge is Lennert Buytenhek's, kernel 2.4;
hostapd puts wlan0 in it itself with its option bridge=. The frames of
the station cross the air as 802.11, then the cable as ethernet.

The demo wifi/cnt_bridge.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: trixie.qcow2
Size:  3 kvm, 1 air, 1 lan

THE PACKET TO CATCH
-------------------
  The ping of sta on the cable of srv, where no radio is:

      cloonix cli nemo sniff srv eth0 --dump icmp

  and the same ping on the air:

      cloonix cli nemo cnf kvmwifi sniff=on
      cloonix cli nemo sniff kvmwifi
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

AP_CONF = """interface=wlan0
bridge=br0
driver=nl80211
ssid=cloonix-home
hw_mode=g
channel=11
wpa=2
wpa_passphrase=cloonixdemo
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

STA_CONF = """network={
    ssid="cloonix-home"
    psk="cloonixdemo"
    key_mgmt=WPA-PSK
}
"""


def main():
    need_image("trixie.qcow2")
    story("A home box: its radio and its ethernet are one Linux bridge")
    story("(Lennert Buytenhek, kernel 2.4), hostapd putting wlan0 in it.")
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf sta x=-240 y=0
cloonix cli {NET} cnf kvmwifi x=-120 y=0
cloonix cli {NET} cnf ap x=0 y=0
cloonix cli {NET} cnf lan1 x=120 y=0
cloonix cli {NET} cnf srv x=240 y=0
cloonix cli {NET} cnf ap eth0 angle=90
cloonix cli {NET} cnf srv eth0 angle=270
""")

    step("an access point with a radio and an eth, a station, a server")
    run(f"""
cloonix cli {NET} add kvm ap ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm sta ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm srv ram=1000 cpu=2 eth=1 trixie.qcow2
cloonix cli {NET} plug ap eth0 lan1
cloonix cli {NET} plug srv eth0 lan1
""")
    wait_answer("ap", 180)
    wait_answer("sta", 180)
    wait_answer("srv", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")

    step("act 1: br0 on ap holds eth0; hostapd adds wlan0 to it")
    run(f"""
cloonix cli {NET} ssh ap "ip link add br0 type bridge"
cloonix cli {NET} ssh ap "ip link set dev eth0 master br0"
cloonix cli {NET} ssh ap "ip link set dev eth0 up"
cloonix cli {NET} ssh ap "ip link set dev br0 up"
""")
    put("ap", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap did not come up:\n" + log)
    run(f'cloonix cli {NET} ssh srv "ip addr add 10.40.0.1/24 dev eth0 && ip link set dev eth0 up"')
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
    run(f'cloonix cli {NET} ssh sta "ip addr add 10.40.0.10/24 dev wlan0 && ip link set dev wlan0 up"')

    step("act 2: sta pings srv; the ping counted on the cable of srv")
    pinged = []
    run(f"cloonix cli {NET} cnf srv eth0 sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff srv eth0 --line icmp", 2,
                         during=lambda: pinged.append(run(
                             f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.40.0.1"',
                             check=False)))
    count = sum(1 for line in lines if line.startswith("pkt "))
    out = pinged[0].stdout
    story()
    story("  %d ICMP packets on the cable of srv" % count)
    hold()
    if " 0% packet loss" not in out or count < 8:
        failed("the ping from the air to the cable failed:\n%s%s" % (out, err))
    story("""
One subnet across the air and the cable: the access point is a bridge, the
station and the server see each other as on one lan.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap", "sta", "srv"])
