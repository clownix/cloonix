#!/usr/bin/env python3
r"""cnt_wpa2 - WPA2 between an access point and two stations, and a second air.

    ./cnt_wpa2.py [net]            the net defaults to nemo

Three machines and no lan at all::

      ap            sta1          sta2
   192.168.5.1   192.168.5.10  192.168.5.11
       |              |             |
       +------- the air ------------+

cloonix gives a container a radio with wlan=N: a fresh mac80211_hwsim radio
of the host kernel, moved into the network namespace of the container as
wlan0. The frames never cross a lan: they cross an air, of which cloonix
is the medium, captured by its name. The demo is a test of the wifi of this
build on this kernel, and says at each step whether it passed: a failure is
a finding about cloonix or the kernel, not a protocol lesson.

  ACT 1  do the radios exist: three containers asked for one radio each, and iw
         asked whether each got it.
  ACT 2  hostapd turns one of them into an access point.
  ACT 3  the other two scan: can they hear it, the proof that the air is
         shared.
  ACT 4  they associate with WPA2, get addresses, ping the access point and
         each other.
  ACT 5  the beacons of the access point counted in the capture of the air.
  ACT 6  sta2 put on a second air, where the access point cannot be heard,
         then back on cntwifi, where it joins again: an air is a lan of wlans,
         plugged and unplugged like any lan.

Image: trixie
Size:  3 containers, no lan at all

THE PACKET TO CATCH
-------------------
  The air itself: every frame goes through cloonix, to the radios of the
  same air only. A radio starts on the air "cntwifi", the amber lan of the
  canvas, captured as "cntwifi 0":

      cloonix cli nemo cnf cntwifi sniff=on
      cloonix cli nemo sniff cntwifi

  In webshark, a double-click on the air cntwifi, the 4-way handshake shows as
  four EAPOL frames, Message 1 of 4 to Message 4 of 4.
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
    NET, capture, erase_net, failed, guarded, need_image, put, run, step,
    story, wait_answer, wait_said)
from wifilib import hwsim_on_host

HOST_MODULES = ("mac80211_hwsim radios=0",)

HOSTAPD_CONF = """\
interface=wlan0
driver=nl80211
ssid=cloonix-wifi
hw_mode=g
channel=1
auth_algs=1
wpa=2
wpa_passphrase=cloonixdemo
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
"""

WPA_CONF = """\
network={
    ssid="cloonix-wifi"
    psk="cloonixdemo"
    key_mgmt=WPA-PSK
}
"""


def main():
    hwsim_on_host()
    step("looking for an image with the wifi tools in it")
    need_image("trixie")
    story("""
        ap            sta1          sta2
     192.168.5.1   192.168.5.10  192.168.5.11
         |              |             |
         +------- the air ------------+

    cloonix gives each container a wifi interface with wlan=1: the
    switch asks the kernel for a mac80211_hwsim radio and moves it into
    the container, where it appears as wlan0.

    There is no lan here. Every act below is judged by what iw, hostapd
    and wpa_supplicant report about themselves, then by the capture of
    the air.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf ap x=-95 y=0
cloonix cli {NET} cnf sta1 x=95 y=-75
cloonix cli {NET} cnf sta2 x=95 y=75
cloonix cli {NET} cnf cntwifi x=0 y=0
cloonix cli {NET} cnf ap eth0 angle=180
cloonix cli {NET} cnf sta1 eth0 angle=180
cloonix cli {NET} cnf sta2 eth0 angle=180
""")

    step("creating the three containers, each asking for one radio")
    run(f"""
cloonix cli {NET} add cnt ap eth=1 trixie wlan=1
cloonix cli {NET} add cnt sta1 eth=1 trixie wlan=1
cloonix cli {NET} add cnt sta2 eth=1 trixie wlan=1
""")

    step("waiting for them to answer")
    wait_answer("ap")
    wait_answer("sta1")
    wait_answer("sta2")

    step("act 1: did the radios arrive?")
    story()
    # A radio arrives down: iw will not scan on it, "Network is down".
    run(f"""
cloonix cli {NET} ssh ap "iw dev wlan0 info"
cloonix cli {NET} ssh sta1 "iw dev wlan0 info"
cloonix cli {NET} ssh sta2 "iw dev wlan0 info"
cloonix cli {NET} ssh ap "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta2 "ip link set dev wlan0 up"
""")
    story("  all three have a wlan0 and all three are up. What the radio")
    story("  says it can do:")
    r = run(f'cloonix cli {NET} ssh ap "iw phy | head -n 12"')
    for line in r.stdout.rstrip().split("\n"):
        story("      " + line)
    story()

    step("act 2: hostapd turns one of them into an access point")
    story()
    put("ap", "/etc/hostapd.conf", HOSTAPD_CONF)
    # In the background of the shell, not -B: its complaints land in a file.
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    ok, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 15)
    for line in log.rstrip().split("\n")[-8:]:
        story("      " + line)
    story()
    if not ok:
        failed("\nhostapd did not come up, its log is above in the history")
    run(f'cloonix cli {NET} ssh ap "ip addr add 192.168.5.1/24 dev wlan0"')
    story("  what the interface looks like now:")
    r = run(f'cloonix cli {NET} ssh ap "iw dev wlan0 info"')
    for line in r.stdout.rstrip().split("\n"):
        story("      " + line)
    story()
    story("    type AP is the thing to look for. The same radio was type")
    story("    managed a moment ago -- a station -- and hostapd changed it.")
    story()

    step("act 3: can the stations hear it?")
    story()
    heard1, scan1 = wait_said(
        f'cloonix cli {NET} ssh sta1 "iw dev wlan0 scan | head -n 40"',
        "cloonix-wifi", 12)
    heard2, scan2 = wait_said(
        f'cloonix cli {NET} ssh sta2 "iw dev wlan0 scan | head -n 40"',
        "cloonix-wifi", 12)
    story("  sta1 scanning:")
    for line in scan1.rstrip().split("\n")[:8]:
        story("      " + line.strip())
    story("  sta2 scanning:")
    for line in scan2.rstrip().split("\n")[:8]:
        story("      " + line.strip())
    story()
    if not (heard1 and heard2):
        failed("\nthe stations could not hear the access point: the radios "
           "exist, the air between them does not")

    step("act 4: associate, address, and talk")
    story()
    put("sta1", "/etc/wpa_supplicant.conf", WPA_CONF)
    put("sta2", "/etc/wpa_supplicant.conf", WPA_CONF)
    run(f"""
cloonix cli {NET} ssh sta1 "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_supplicant.conf -f /tmp/wpa.log </dev/null"
cloonix cli {NET} ssh sta2 "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_supplicant.conf -f /tmp/wpa.log </dev/null"
""")
    # associated is not joined: the keys come after, with the 4-way handshake,
    # and CTRL-EVENT-CONNECTED says they are in place
    joined1, _ = wait_said(f'cloonix cli {NET} ssh sta1 "cat /tmp/wpa.log"',
                           "CTRL-EVENT-CONNECTED", 30)
    joined2, _ = wait_said(f'cloonix cli {NET} ssh sta2 "cat /tmp/wpa.log"',
                           "CTRL-EVENT-CONNECTED", 30)
    if not (joined1 and joined2):
        failed(f"\nassociation failed, what sta1 says:\ncloonix cli {NET} ssh sta1 "
           "\"cat /tmp/wpa.log\"")
    run(f"""
cloonix cli {NET} ssh sta1 "ip addr add 192.168.5.10/24 dev wlan0"
cloonix cli {NET} ssh sta2 "ip addr add 192.168.5.11/24 dev wlan0"
""")
    r = run(f'cloonix cli {NET} ssh sta1 "iw dev wlan0 link"')
    story("  sta1:")
    for line in r.stdout.rstrip().split("\n")[:8]:
        story("      " + line.strip())
    story()
    story("  what the access point thinks is connected to it:")
    r = run(f'cloonix cli {NET} ssh ap "iw dev wlan0 station dump | '
        'grep -E \'Station|signal:|authorized:\'"')
    for line in r.stdout.rstrip().split("\n"):
        story("      " + line.strip())
    story()

    ping1 = run(f'cloonix cli {NET} ssh sta1 "ping -c 5 -W 2 192.168.5.1"',
                check=False)
    ping2 = run(f'cloonix cli {NET} ssh sta2 "ping -c 5 -W 2 192.168.5.1"',
                check=False)
    ping3 = run(f'cloonix cli {NET} ssh sta1 "ping -c 5 -W 2 192.168.5.11"',
                check=False)
    ok1 = " 0% packet loss" in ping1.stdout
    ok2 = " 0% packet loss" in ping2.stdout
    ok3 = " 0% packet loss" in ping3.stdout
    story("  sta1 ping the access point: %s" % ("OK" if ok1 else "FAIL"))
    story("  sta2 ping the access point: %s" % ("OK" if ok2 else "FAIL"))
    story("  sta1 ping sta2, which goes through the access point: %s"
          % ("OK" if ok3 else "FAIL"))
    story()
    if not (ok1 and ok2 and ok3):
        failed("\nthe wifi came up but traffic did not pass")

    step("act 5: the air, captured by cloonix")
    story()
    run(f"cloonix cli {NET} cnf cntwifi sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff cntwifi --line", 6)
    if not any(line.startswith("hdr ") for line in lines):
        failed("\nthe air cntwifi is not captured: %s"
               % (err.strip().split("\n")[-1] if err.strip() else "no answer"))
    # pkt <n> <sec>.<usec> <caplen>/<len> <hex>: a radiotap header, its length
    # in its bytes 2 and 3, then the 802.11 frame, 0x80 the first byte of a beacon
    frames = [line.split()[4] for line in lines if line.startswith("pkt ")]
    beacons = 0
    for frame in frames:
        b = bytes.fromhex(frame)
        if len(b) < 4:
            continue
        radiotap_len = b[2] | (b[3] << 8)
        if len(b) > radiotap_len and b[radiotap_len] == 0x80:
            beacons += 1
    story("  %d frames in 6 s, %d of them beacons of cloonix-wifi"
          % (len(frames), beacons))
    story()
    if beacons == 0:
        failed("\nthe air is captured but no beacon of the access point is "
           "in it")

    step("act 6: a second air, then back")
    story()
    run(f"""
cloonix cli {NET} cnf air2 x=190 y=75
cloonix cli {NET} plug sta2 wlan0 air2
""")
    lost, _ = wait_said(f'cloonix cli {NET} ssh sta2 "iw dev wlan0 link"',
                        "Not connected", 30)
    r = run(f'cloonix cli {NET} ssh sta2 "ping -c 2 -W 2 192.168.5.1"',
            check=False)
    reached = " 0% packet loss" in r.stdout
    story("  sta2 on air2: %s, ping of the access point %s"
          % ("disconnected" if lost else "STILL CONNECTED",
             "PASSES" if reached else "fails, as it must"))
    if not lost or reached:
        failed("\nsta2 still reaches the access point from another air")
    run(f"""
cloonix cli {NET} ssh sta2 ": > /tmp/wpa.log"
cloonix cli {NET} plug sta2 wlan0 cntwifi
""")
    back, _ = wait_said(f'cloonix cli {NET} ssh sta2 "cat /tmp/wpa.log"',
                        "CTRL-EVENT-CONNECTED", 60)
    r = run(f'cloonix cli {NET} ssh sta2 "ping -c 5 -W 2 192.168.5.1"',
            check=False)
    reached = " 0% packet loss" in r.stdout
    story("  sta2 back on cntwifi: %s, ping of the access point %s"
          % ("joined again" if back else "NOT JOINED",
             "OK" if reached else "FAILS"))
    story()
    if not (back and reached):
        failed("\nsta2 did not join the access point again on cntwifi")

    story(f"""
IT WORKS. Three containers, three simulated radios, WPA2 between them, and
traffic passing over the air with no lan involved.

the network is left up. Things to try:

  watch the access point's view of its clients change as you take one away:
cloonix cli {NET} ssh ap "iw dev wlan0 station dump"
cloonix cli {NET} ssh sta1 "pkill wpa_supplicant"

  see the signal and the negotiated rate, which hwsim invents but reports
  the way a real driver would:
cloonix cli {NET} ssh sta1 "iw dev wlan0 link"

  and watch the air: every frame between the radios, the handshake too:
cloonix cli {NET} cnf cntwifi sniff=on
cloonix cli {NET} sniff cntwifi
  or double-click the air cntwifi on the canvas for webshark.
""")


guarded(main, ["ap", "sta1", "sta2"])
