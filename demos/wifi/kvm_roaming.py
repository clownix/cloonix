#!/usr/bin/env python3
"""kvm_roaming - one network, two access points, a station moving between them.

    ./kvm_roaming.py [net]          the net defaults to nemo

Two access points with the same name and key, each on an air of its own,
both bridged to one lan where the server is::

     cell1 )))  ap1 ==+
                      +-- lan1 -- srv 10.41.0.1
     cell2 )))  ap2 ==+
      sta 10.41.0.10  starts in cell1, is moved to cell2

An office covers its floors with many access points under one SSID: a
station keeps its address and goes to whichever it hears. Here the move is
cloonix putting its radio on the other air: ap1 goes silent for it, it
finds ap2, joins again with the same key, and reaches the server with the
same address.

The demo wifi/cnt_roaming.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: trixie.qcow2
Size:  4 kvm, 2 airs, 1 lan

THE PACKET TO CATCH
-------------------
  The join of sta on the air cell2, after its move:

      cloonix cli nemo cnf cell2 sniff=on
      cloonix cli nemo sniff cell2
      cloonix cli nemo plug sta wlan0 cell2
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
    NET, erase_net, failed, guarded, hold, need_image, put, run, step,
    story, wait_answer, wait_said)

AP_CONF = """interface=wlan0
bridge=br0
driver=nl80211
ssid=cloonix-office
hw_mode=g
channel=1
wpa=2
wpa_passphrase=cloonixdemo
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

STA_CONF = """network={
    ssid="cloonix-office"
    psk="cloonixdemo"
    key_mgmt=WPA-PSK
}
"""


def main():
    need_image("trixie.qcow2")
    story("Many access points, one SSID: a station keeps its address and")
    story("joins whichever it hears.")
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf cell1 x=-120 y=-100
cloonix cli {NET} cnf ap1 x=0 y=-100
cloonix cli {NET} cnf cell2 x=-120 y=100
cloonix cli {NET} cnf ap2 x=0 y=100
cloonix cli {NET} cnf sta x=-240 y=0
cloonix cli {NET} cnf lan1 x=120 y=0
cloonix cli {NET} cnf srv x=240 y=0
cloonix cli {NET} cnf ap1 eth0 angle=135
cloonix cli {NET} cnf ap2 eth0 angle=45
cloonix cli {NET} cnf srv eth0 angle=270
""")

    step("two access points, a station, a server")
    run(f"""
cloonix cli {NET} add kvm ap1 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm ap2 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm sta ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm srv ram=1000 cpu=2 eth=1 trixie.qcow2
cloonix cli {NET} plug ap1 eth0 lan1
cloonix cli {NET} plug ap2 eth0 lan1
cloonix cli {NET} plug srv eth0 lan1
""")
    wait_answer("ap1", 180)
    wait_answer("ap2", 180)
    wait_answer("sta", 180)
    wait_answer("srv", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap1 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh ap2 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap2 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")

    step("act 1: each access point on an air of its own, sta on cell1")
    run(f"""
cloonix cli {NET} plug ap1 wlan0 cell1
cloonix cli {NET} plug ap2 wlan0 cell2
cloonix cli {NET} plug sta wlan0 cell1
cloonix cli {NET} ssh ap1 "ip link add br0 type bridge"
cloonix cli {NET} ssh ap1 "ip link set dev eth0 master br0"
cloonix cli {NET} ssh ap1 "ip link set dev eth0 up"
cloonix cli {NET} ssh ap1 "ip link set dev br0 up"
cloonix cli {NET} ssh ap2 "ip link add br0 type bridge"
cloonix cli {NET} ssh ap2 "ip link set dev eth0 master br0"
cloonix cli {NET} ssh ap2 "ip link set dev eth0 up"
cloonix cli {NET} ssh ap2 "ip link set dev br0 up"
""")
    put("ap1", "/etc/hostapd.conf", AP_CONF)
    put("ap2", "/etc/hostapd.conf", AP_CONF)
    run(f"""
cloonix cli {NET} ssh ap1 "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"
cloonix cli {NET} ssh ap2 "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"
""")
    up1, log1 = wait_said(f'cloonix cli {NET} ssh ap1 "cat /tmp/hostapd.log"',
                          "AP-ENABLED", 20)
    up2, log2 = wait_said(f'cloonix cli {NET} ssh ap2 "cat /tmp/hostapd.log"',
                          "AP-ENABLED", 20)
    if not (up1 and up2):
        failed("hostapd did not come up:\n%s\n%s" % (log1, log2))
    run(f'cloonix cli {NET} ssh srv "ip addr add 10.41.0.1/24 dev eth0 && ip link set dev eth0 up"')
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
    run(f'cloonix cli {NET} ssh sta "ip addr add 10.41.0.10/24 dev wlan0 && ip link set dev wlan0 up"')
    m1 = run(f'cloonix cli {NET} ssh ap1 "cat /sys/class/net/wlan0/address"').stdout.strip()
    m2 = run(f'cloonix cli {NET} ssh ap2 "cat /sys/class/net/wlan0/address"').stdout.strip()
    ping = run(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.41.0.1"', check=False)
    link = run(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"', check=False)
    on_ap1 = ("Connected to " + m1) in link.stdout
    ok = " 0% packet loss" in ping.stdout
    story()
    story("  sta joined %s, ping of srv %s"
          % ("ap1" if on_ap1 else "not ap1", "OK" if ok else "FAILS"))
    hold()
    if not (on_ap1 and ok):
        failed("sta is not on ap1 in cell1, or srv is not reached")

    step("act 2: sta moved to cell2: ap1 is gone for it, it finds ap2")
    run(f"""
cloonix cli {NET} ssh sta ": > /tmp/wpa_wlan0.log"
cloonix cli {NET} plug sta wlan0 cell2
""")
    on_ap2, _ = wait_said(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"',
                          "Connected to " + m2, 60)
    wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
              "CTRL-EVENT-CONNECTED", 30)
    ping = run(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.41.0.1"', check=False)
    ok = " 0% packet loss" in ping.stdout
    story()
    story("  sta joined %s, same address, ping of srv %s"
          % ("ap2" if on_ap2 else "not ap2", "OK" if ok else "FAILS"))
    hold()
    if not (on_ap2 and ok):
        failed("sta did not roam to ap2, or lost srv")
    story("""
The station changed access point and kept its address: both cells are one
lan behind their bridges.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap1", "ap2", "sta", "srv"])
