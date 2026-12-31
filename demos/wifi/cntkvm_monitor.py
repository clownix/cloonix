#!/usr/bin/env python3
"""cntkvm_monitor - what a listener on the air sees: open, then WPA2.

    ./cntkvm_monitor.py [net]       the net defaults to nemo

Two containers run a network, a kvm listens with its radio in monitor mode::

      ap (cnt)  (((  cntwifi  )))  sta (cnt)
      10.47.0.1        |          10.47.0.10
                  spy (kvm), mon0

The capture of cloonix, sniff cntwifi, is the view of the medium: every
frame. spy is the view of an eavesdropper: a radio of its own, in monitor
mode, tcpdump inside its guest. The network is open first, then WPA2. On
the open network spy reads the ping itself; on WPA2 it still sees the
beacons, the 4-way handshake, the addresses and the length and timing of
every data frame, and not one byte of IP.

Image: trixie, trixie.qcow2
Size:  2 cnt, 1 kvm, 1 air

THE PACKET TO CATCH
-------------------
  From inside spy, the view of the listener:

      cloonix cli nemo ssh spy "tcpdump -n -i mon0 -c 20"

  and the view of the medium, for comparison:

      cloonix cli nemo cnf cntwifi sniff=on
      cloonix cli nemo sniff cntwifi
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
    NET, erase_net, failed, guarded, hold, need_image, put, run, step,
    story, wait_answer, wait_said)
from wifilib import hwsim_on_host, wifi_state

HISTORY = """\
A radio hears every frame of its channel; monitor mode stops it from throwing
away those of others. WEP was broken in 2001 by such listening. WPA2 hides
what is said, and no encryption hides who talks, when, and how much.
"""

HOST_MODULES = ("mac80211_hwsim radios=0",)
CHANNEL = 6

OPEN_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-cafe
hw_mode=g
channel=%d
""" % CHANNEL

WPA_CONF = OPEN_CONF + """wpa=2
wpa_passphrase=cloonixdemo
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

OPEN_STA = """network={
    ssid="cloonix-cafe"
    key_mgmt=NONE
}
"""

WPA_STA = """network={
    ssid="cloonix-cafe"
    psk="cloonixdemo"
    key_mgmt=WPA-PSK
}
"""

def monitor():
    """mon0 beside wlan0 on the phy of spy, on the channel of the network."""
    phy = run(f'cloonix cli {NET} ssh spy "cat /sys/class/net/wlan0/phy80211/name"').stdout.strip()
    run(f'cloonix cli {NET} ssh spy "iw phy {phy} interface add mon0 type monitor"')
    run(f"""
cloonix cli {NET} ssh spy "ip link set dev mon0 up"
cloonix cli {NET} ssh spy "iw dev mon0 set freq 2437"
""")

def listen(during):
    """What tcpdump on mon0 decodes while during() runs, 6 s, one line a
    frame."""
    run(f'cloonix cli {NET} ssh spy "rm -f /tmp/mon.pcap; timeout 10 tcpdump -n -i mon0 -w /tmp/mon.pcap >/dev/null 2>&1 &"')
    time.sleep(2)
    during()
    time.sleep(6)
    return run(f'cloonix cli {NET} ssh spy "tcpdump -n -r /tmp/mon.pcap 2>/dev/null"', check=False).stdout.splitlines()

def seen(lines):
    return {"frames": len(lines),
            "beacons": sum(1 for ln in lines if "Beacon" in ln),
            "icmp": sum(1 for ln in lines if "ICMP echo" in ln),
            "eapol": sum(1 for ln in lines if "EAPOL" in ln)}

def network(conf, sta_conf):
    run(f'cloonix cli {NET} ssh ap "pkill hostapd; true"', check=False)
    run(f'cloonix cli {NET} ssh sta "pkill wpa_supplicant; true"', check=False)
    time.sleep(1)
    put("ap", "/etc/hostapd.conf", conf)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        sys.exit("hostapd of ap did not come up:\n" + log)
    put("sta", "/etc/wpa_wlan0.conf", sta_conf)
    run(f"""
cloonix cli {NET} ssh sta "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
                            "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        sys.exit("sta did not join:\n" + log)

def main():
    hwsim_on_host()
    need_image("trixie")
    need_image("trixie.qcow2")
    story(HISTORY)
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf ap x=-150 y=0
cloonix cli {NET} cnf cntwifi x=0 y=0
cloonix cli {NET} cnf sta x=150 y=0
cloonix cli {NET} cnf spy x=0 y=120
""")
    step("an access point and a station in containers, a kvm listening")
    run(f"""
cloonix cli {NET} add cnt ap eth=1 trixie wlan=1
cloonix cli {NET} add cnt sta eth=1 trixie wlan=1
cloonix cli {NET} add kvm spy ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
""")
    wait_answer("ap", 180)
    wait_answer("sta", 180)
    wait_answer("spy", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh spy "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("spy has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    step("the radio of spy put on cntwifi, then in monitor mode")
    run(f'cloonix cli {NET} plug spy wlan0 cntwifi')
    monitor()
    step("act 1: an open network, spy listens to a ping")
    network(OPEN_CONF, OPEN_STA)
    run(f"""
cloonix cli {NET} ssh ap "ip addr add 10.47.0.1/24 dev wlan0 && ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "ip addr add 10.47.0.10/24 dev wlan0 && ip link set dev wlan0 up"
""")
    s1 = seen(listen(lambda: run(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.47.0.1"', check=False)))
    story()
    story("  open: %d frames heard by spy, %d beacons, %d ICMP echo read"
          % (s1["frames"], s1["beacons"], s1["icmp"]))
    story()
    hold()
    if not s1["beacons"]:
        wifi_state(("ap", "sta"), air_name="cntwifi")
        failed("spy hears nothing: the monitor radio of the guest gets "
               "no frame")
    if not s1["icmp"]:
        failed("spy hears the air but not the ping of the open network")
    step("act 2: the same network with WPA2, spy listens again")
    network(WPA_CONF, WPA_STA)
    s2 = seen(listen(lambda: run(f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 10.47.0.1"', check=False)))
    story()
    story("  WPA2: %d frames heard, %d beacons, %d EAPOL, %d ICMP echo read"
          % (s2["frames"], s2["beacons"], s2["eapol"], s2["icmp"]))
    story()
    hold()
    if s2["icmp"]:
        failed("spy read the ping through WPA2")
    story("""
The same ping, twice: in clear to anyone in range on the open network,
unreadable under WPA2. What stays visible is the traffic itself: who
talks to whom, when, how much. The 4-way handshake spy recorded is also
what an offline guess of a weak passphrase starts from: WPA2 is as strong
as its passphrase.""")
    story("the network is left up, WPA2. Listen yourself:")
    story(f'cloonix cli {NET} ssh spy "tcpdump -n -i mon0 -c 20"')

guarded(main, ["ap", "sta", "spy"])
