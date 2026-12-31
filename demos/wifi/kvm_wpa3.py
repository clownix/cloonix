#!/usr/bin/env python3
"""kvm_wpa3 - WPA3-Personal: SAE, then only encrypted data on the air.

    ./kvm_wpa3.py [net]             the net defaults to nemo

The network of kvm_open.py, with a password::

      ap  ((( kvmwifi )))  sta
  192.168.8.1         192.168.8.10

WPA2 (2004) derives the key of a station from the password in a way that a
captured handshake lets anyone test offline. WPA3 (Wi-Fi Alliance, 2018)
replaces that with SAE, Dan Harkins' Dragonfly exchange: a password guess
costs one exchange with the access point. SAE is two authentication
frames each way, commit and confirm, before the 4-way EAPOL handshake of
WPA2; management frames are protected (802.11w).

The demo wifi/cnt_wpa3.py played by kvm: the cloonix agent of each guest
makes its radios in the guest kernel, and they start on the air kvmwifi.

Image: trixie.qcow2
Size:  2 kvm, 1 air

THE PACKET TO CATCH
-------------------
  The SAE commit and confirm, algorithm 3 of the authentication frames:

      cloonix cli nemo cnf kvmwifi sniff=on
      cloonix cli nemo sniff kvmwifi

  In webshark, double-click the air kvmwifi: Authentication, then EAPOL
  Message 1 of 4 to Message 4 of 4, then QoS Data (encrypted).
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
from wifilib import (
    count_eapol, count_icmp, count_protected, count_sae, frames_of, wifi_state)

AP_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-wpa3
hw_mode=g
channel=6
wpa=2
wpa_key_mgmt=SAE
rsn_pairwise=CCMP
ieee80211w=2
sae_password=cloonixdemo
sae_pwe=2
"""

STA_CONF = """sae_pwe=2
network={
    ssid="cloonix-wpa3"
    key_mgmt=SAE
    sae_password="cloonixdemo"
    ieee80211w=2
}
"""


def sta_joins():
    put("sta", "/etc/wpa_wlan0.conf", STA_CONF)
    run(f"""
cloonix cli {NET} ssh sta "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(
        f'cloonix cli {NET} ssh sta "cat /tmp/wpa_wlan0.log"',
        "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        sys.exit("sta did not join:\n" + log)


def main():
    need_image("trixie.qcow2")
    story("WPA3, Wi-Fi Alliance 2018: SAE, the Dragonfly exchange of Dan")
    story("Harkins, makes a password guess cost one exchange with the AP.")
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

    step("act 1: hostapd with SAE on ap")
    put("ap", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap did not come up:\n" + log)

    step("act 2: the air captured while sta joins: SAE, then the 4-way handshake")
    run(f"cloonix cli {NET} cnf kvmwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff kvmwifi --line", 3,
                         during=sta_joins)
    frames = frames_of(lines, err, "kvmwifi")
    sae, eapol = count_sae(frames), count_eapol(frames)
    story()
    story("  %d SAE authentication frames, %d EAPOL frames" % (sae, eapol))
    hold()
    if sae < 4 or eapol < 4:
        failed("the join did not show SAE and the 4-way handshake")
    run(f"""
cloonix cli {NET} ssh ap "ip addr add 192.168.8.1/24 dev wlan0 && ip link set dev wlan0 up"
cloonix cli {NET} ssh sta "ip addr add 192.168.8.10/24 dev wlan0 && ip link set dev wlan0 up"
""")

    step("act 3: the air captured while sta pings: nothing readable")
    pinged = []
    lines, err = capture(f"cloonix cli {NET} sniff kvmwifi --line", 3,
                         during=lambda: pinged.append(run(
                             f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 192.168.8.1"',
                             check=False)))
    frames = frames_of(lines, err, "kvmwifi")
    story()
    story("  %d encrypted data frames, %d ICMP readable"
          % (count_protected(frames), count_icmp(frames)))
    hold()
    if " 0% packet loss" not in pinged[0].stdout:
        wifi_state(["ap", "sta"])
        failed("the ping failed:\n" + pinged[0].stdout)
    if count_icmp(frames) or count_protected(frames) < 8:
        failed("the ping was readable on the air, or not on it at all")
    story("""
The same ping as in kvm_open.py, and the air shows only its length: the
payload is CCMP ciphertext, the key never crossed the air.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap", "sta"])
