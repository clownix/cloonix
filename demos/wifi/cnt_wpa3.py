#!/usr/bin/env python3
"""cnt_wpa3 - WPA3-Personal: SAE, then only encrypted data on the air.

    ./cnt_wpa3.py [net]             the net defaults to nemo

The network of cnt_open.py, with a password::

      ap  ((( cntwifi )))  sta
  192.168.8.1         192.168.8.10

WPA2 (2004) derives the key of a station from the password in a way that a
captured handshake lets anyone test offline. WPA3 (Wi-Fi Alliance, 2018)
replaces that with SAE, Dan Harkins' Dragonfly exchange: a password guess
costs one exchange with the access point. SAE is two authentication
frames each way, commit and confirm, before the 4-way EAPOL handshake of
WPA2; management frames are protected (802.11w).

Image: trixie
Size:  2 containers, 1 air

THE PACKET TO CATCH
-------------------
  The SAE commit and confirm, algorithm 3 of the authentication frames:

      cloonix cli nemo cnf cntwifi sniff=on
      cloonix cli nemo sniff cntwifi

  In webshark, double-click the air cntwifi: Authentication, then EAPOL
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
from wifilib import count_eapol, count_icmp, count_protected, count_sae, frames_of, hwsim_on_host, wifi_state

HOST_MODULES = ("mac80211_hwsim radios=0",)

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
    hwsim_on_host()
    need_image("trixie")
    story("WPA3, Wi-Fi Alliance 2018: SAE, the Dragonfly exchange of Dan")
    story("Harkins, makes a password guess cost one exchange with the AP.")
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf ap x=-150 y=0
cloonix cli {NET} cnf cntwifi x=0 y=0
cloonix cli {NET} cnf sta x=150 y=0
""")

    step("an access point and a station, one radio each")
    run(f"""
cloonix cli {NET} add cnt ap eth=1 trixie wlan=1
cloonix cli {NET} add cnt sta eth=1 trixie wlan=1
""")
    wait_answer("ap")
    wait_answer("sta")

    step("act 1: hostapd with SAE on ap")
    put("ap", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap did not come up:\n" + log)

    step("act 2: the air captured while sta joins: SAE, then the 4-way handshake")
    run(f"cloonix cli {NET} cnf cntwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff cntwifi --line", 3,
                         during=sta_joins)
    frames = frames_of(lines, err, "cntwifi")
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
    lines, err = capture(f"cloonix cli {NET} sniff cntwifi --line", 3,
                         during=lambda: pinged.append(run(
                             f'cloonix cli {NET} ssh sta "ping -c 5 -W 2 192.168.8.1"',
                             check=False)))
    frames = frames_of(lines, err, "cntwifi")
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
The same ping as in cnt_open.py, and the air shows only its length: the
payload is CCMP ciphertext, the key never crossed the air.""")
    story("the network is left up. Erase it, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["ap", "sta"])
