#!/usr/bin/env python3
"""cntkvm_roaming - one network, a cnt access point and a kvm access point.

    ./cntkvm_roaming.py [net]       the net defaults to nemo

One SSID, one passphrase, an access point per cell, not of the same kind::

      ap1 (cnt)  (((  cell1  )))            (((  cell2  )))  ap2 (kvm)
            \\                    sta (kvm)                  /
             ===================== lan1 ===================
                                   srv (cnt) 10.46.0.1

Both access points bridge their cell to lan1. sta, a kvm, pings srv without
a stop while it is moved from cell1 to cell2: it loses ap1, finds ap2 on
the same SSID and key, keeps its address, and the ping goes on after a gap
the demo measures. The station neither knows nor cares what runs the
access point: roaming is an event of layer 2, IP does not see it.

Image: trixie, trixie.qcow2
Size:  2 cnt, 2 kvm, 2 airs, 1 lan

THE PACKET TO CATCH
-------------------
  sta arriving in cell2, Authentication then Association to ap2:

      cloonix cli nemo cnf cell2 sniff=on
      cloonix cli nemo sniff cell2

  the move itself:

      cloonix cli nemo plug sta wlan0 cell2
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the wifi part in
# demos/lib/wifilib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_host_modules, need_image,
    put, run, step, story, wait_answer, wait_said)
from wifilib import hwsim_on_host, wifi_state

HISTORY = """\
Roaming came with the first wifi, in 1997: a station keeps its network when it
changes its access point. 802.11r made it fast for voice in 2008. Here it is
done the plain way: lose one access point, find the next with the same name
and key.
"""

HOST_MODULES = ("mac80211_hwsim radios=0", "bridge")

AP_CONF = """interface=wlan0
bridge=br0
driver=nl80211
ssid=cloonix-campus
hw_mode=g
channel=1
wpa=2
wpa_passphrase=cloonixdemo
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

STA_CONF = """network={
    ssid="cloonix-campus"
    psk="cloonixdemo"
    key_mgmt=WPA-PSK
}
"""

def main():
    hwsim_on_host()
    need_image("trixie")
    need_image("trixie.qcow2")
    story(HISTORY)
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf ap1 x=-150 y=-100
cloonix cli {NET} cnf cell1 x=-270 y=-100
cloonix cli {NET} cnf ap2 x=150 y=-100
cloonix cli {NET} cnf cell2 x=270 y=-100
cloonix cli {NET} cnf sta x=0 y=-200
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf srv x=0 y=100
cloonix cli {NET} cnf ap1 eth0 angle=135
cloonix cli {NET} cnf ap2 eth0 angle=225
cloonix cli {NET} cnf srv eth0 angle=0
""")
    step("a container access point, a kvm access point, a kvm station")
    run(f"""
cloonix cli {NET} add kvm ap2 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm sta ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add cnt ap1 eth=1 trixie wlan=1
cloonix cli {NET} add cnt srv eth=1 trixie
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
    need_host_modules("ap1", HOST_MODULES)
    step("act 1: each access point on a cell of its own, sta on cell1")
    run(f"""
cloonix cli {NET} plug ap1 wlan0 cell1
cloonix cli {NET} plug ap2 wlan0 cell2
cloonix cli {NET} plug sta wlan0 cell1
cloonix cli {NET} ssh ap1 "ip link add br0 type bridge"
cloonix cli {NET} ssh ap1 "ip link set dev eth0 master br0"
cloonix cli {NET} ssh ap1 "ip link set dev eth0 up"
cloonix cli {NET} ssh ap1 "ip link set dev br0 up"
""")
    put("ap1", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap1 "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap1 "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        sys.exit("hostapd of ap1 did not come up:\n" + log)
    run(f"""
cloonix cli {NET} ssh ap2 "ip link add br0 type bridge"
cloonix cli {NET} ssh ap2 "ip link set dev eth0 master br0"
cloonix cli {NET} ssh ap2 "ip link set dev eth0 up"
cloonix cli {NET} ssh ap2 "ip link set dev br0 up"
""")
    put("ap2", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap2 "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap2 "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap2 did not come up:\n" + log)
    run(f'cloonix cli {NET} ssh srv "ip addr add 10.46.0.1/24 dev eth0 && ip link set dev eth0 up"')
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
    run(f'cloonix cli {NET} ssh sta "ip addr add 10.46.0.10/24 dev wlan0 && ip link set dev wlan0 up"')
    m1 = run(f'cloonix cli {NET} ssh ap1 "cat /sys/class/net/wlan0/address"').stdout.strip()
    m2 = run(f'cloonix cli {NET} ssh ap2 "cat /sys/class/net/wlan0/address"').stdout.strip()
    ping = run(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.46.0.1"', check=False)
    ok = " 0% packet loss" in ping.stdout
    link = run(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"', check=False).stdout
    on_ap1 = ("Connected to " + m1) in link
    story()
    story("  sta joined the container ap1: %s, ping of srv %s"
          % ("yes" if on_ap1 else "NO", "OK" if ok else "FAILS"))
    story()
    hold()
    if not (on_ap1 and ok):
        wifi_state(("ap1", "sta"))
        failed("sta is not on ap1 in cell1, or srv is not reached")
    step("act 2: a ping of 40 s, five a second; sta moved to cell2 meanwhile")
    run(f'cloonix cli {NET} ssh sta "ping -i 0.2 -w 40 10.46.0.1 >/tmp/roam.log 2>&1 &"')
    time.sleep(5)
    run(f"""
cloonix cli {NET} ssh sta ": > /tmp/wpa_wlan0.log"
cloonix cli {NET} plug sta wlan0 cell2
""")
    on_ap2, _ = wait_said(f'cloonix cli {NET} ssh sta "iw dev wlan0 link"',
                          "Connected to " + m2, 30, every=1)
    wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
              "CTRL-EVENT-CONNECTED", 30)
    time.sleep(40)
    out = run(f'cloonix cli {NET} ssh sta "tail -n 3 /tmp/roam.log"', check=False).stdout
    sent = got = 0
    for ln in out.splitlines():
        if "packets transmitted" in ln:
            f = ln.replace(",", "").split()
            sent, got = int(f[0]), int(f[3])
    story()
    story("  sta joined the kvm ap2: %s, same address 10.46.0.10"
          % ("yes" if on_ap2 else "NO"))
    story("  %d pings sent, %d answered: a gap of about %.1f s"
          % (sent, got, (sent - got) * 0.2))
    story()
    hold()
    if not on_ap2 or not sent or got < sent // 2:
        wifi_state(("ap2", "sta"))
        failed("sta did not roam to ap2, or lost srv:\n%s" % out)
    story("""
The ping went on across the change: the station kept its address, both
cells being one lan behind their bridges, and whether an access point is a
container or a kvm is nothing a station can see.""")
    story("the network is left up. Send sta back to cell1 and watch:")
    story(f"cloonix cli {NET} plug sta wlan0 cell1")

guarded(main, ["ap2", "sta", "ap1", "srv"])
