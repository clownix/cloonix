#!/usr/bin/env python3
"""cntkvm_home - the home box: a kvm access point, a cnt and a kvm station.

    ./cntkvm_home.py [net]          the net defaults to nemo

A kvm plays the box of a home, a container and a kvm are the stations::

      sta1 (cnt)
           (((  cntwifi  )))  ap (kvm) ==br0== lan1 -- srv (cnt, kea)
      sta2 (kvm)                                       10.43.0.1

The radio of ap and its eth0 are one Linux bridge, hostapd holds WPA2 on
the air, and kea on the cable is the DHCP server. Neither station has an
address at the start: sta1 asks with dhcpcd, sta2 with dhclient, and the
answer comes from the cable through the bridge, over the air. The radio of
the container is made by suid-power, the radio of the kvm by its cloonix
agent: the kvm radios are put on cntwifi, the air of the container.

Image: dhcp_trixie, trixie.qcow2
Size:  2 cnt, 2 kvm, 1 air, 1 lan

THE PACKET TO CATCH
-------------------
  The DHCP of both stations, in clear on the cable of srv:

      cloonix cli nemo sniff srv eth0 --dump udp port 67 or udp port 68

  and on the air the same exchange encrypted, only its length readable:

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
    NET, capture, erase_net, failed, guarded, hold, need_image, put, run,
    step, story, wait_answer, wait_said)
from wifilib import hwsim_on_host, wifi_state

HISTORY = """\
A home box joins three inventions: the bridge of linux, by Lennert Buytenhek
in 1999; an access point, hostapd, by Jouni Malinen since 2002; DHCP, by Ralph
Droms, here with kea.
"""

HOST_MODULES = ("mac80211_hwsim radios=0",)

AP_CONF = """interface=wlan0
bridge=br0
driver=nl80211
ssid=cloonix-home
hw_mode=g
channel=6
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

KEA_CONF = """{
  "Dhcp4": {
    "interfaces-config": { "interfaces": [ "eth0" ] },
    "lease-database": { "type": "memfile", "persist": true,
                        "name": "/var/lib/kea/leases4.csv" },
    "valid-lifetime": 3600,
    "subnet4": [ { "id": 1, "subnet": "10.43.0.0/24",
                   "pools": [ { "pool": "10.43.0.100 - 10.43.0.199" } ] } ]
  }
}
"""

def kea_start():
    run(f'cloonix cli {NET} ssh srv "mkdir -p /etc/kea /var/lib/kea /var/log/kea /run/kea"')
    put("srv", "/etc/kea/kea-dhcp4.conf", KEA_CONF)
    run(f'cloonix cli {NET} ssh srv "kea-dhcp4 -c /etc/kea/kea-dhcp4.conf </dev/null >/var/log/kea/out 2>&1 &"')
    for _ in range(20):
        if run(f'cloonix cli {NET} ssh srv "pgrep -x kea-dhcp4 >/dev/null && echo up"', check=False).stdout.strip():
            return
        time.sleep(0.5)
    sys.exit("kea did not start:\n%s"
             % run(f'cloonix cli {NET} ssh srv "cat /var/log/kea/out"', check=False).stdout)

def inet(out):
    """the address of an ip -o addr line, or an empty string"""
    w = out.split()
    return w[w.index("inet") + 1].split("/")[0] if "inet" in w else ""

def ask_both():
    """sta1 asks by dhcpcd, sta2 by dhclient: the addresses they got"""
    run(f"""
cloonix cli {NET} ssh sta1 "dhcpcd -4 -1 -t 20 wlan0 </dev/null >/tmp/dhcp.log 2>&1"
cloonix cli {NET} ssh sta2 "timeout 30 dhclient -1 wlan0 >/tmp/dhcp.log 2>&1"
""", check=False)
    out1 = run(f'cloonix cli {NET} ssh sta1 "ip -4 -o addr show dev wlan0"', check=False).stdout
    out2 = run(f'cloonix cli {NET} ssh sta2 "ip -4 -o addr show dev wlan0"', check=False).stdout
    return inet(out1), inet(out2)

def main():
    hwsim_on_host()
    need_image("dhcp_trixie")
    need_image("trixie.qcow2")
    story(HISTORY)
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf sta1 x=-240 y=-80
cloonix cli {NET} cnf sta2 x=-240 y=80
cloonix cli {NET} cnf cntwifi x=-120 y=0
cloonix cli {NET} cnf ap x=0 y=0
cloonix cli {NET} cnf lan1 x=120 y=0
cloonix cli {NET} cnf srv x=240 y=0
cloonix cli {NET} cnf ap eth0 angle=90
cloonix cli {NET} cnf srv eth0 angle=270
""")
    step("a kvm access point, a container station, a kvm station, a server")
    run(f"""
cloonix cli {NET} add kvm ap ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm sta2 ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add cnt sta1 eth=1 dhcp_trixie wlan=1
cloonix cli {NET} add cnt srv eth=1 dhcp_trixie
cloonix cli {NET} plug ap eth0 lan1
cloonix cli {NET} plug srv eth0 lan1
""")
    wait_answer("ap", 180)
    wait_answer("sta1", 180)
    wait_answer("sta2", 180)
    wait_answer("srv", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta1 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta1 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh sta2 "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("sta2 has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    step("the kvm radios put on cntwifi, the air of the container")
    run(f"""
cloonix cli {NET} plug {'ap'} wlan0 cntwifi
cloonix cli {NET} plug {'sta2'} wlan0 cntwifi
""")
    step("act 1: ap bridges its radio to the cable, kea serves the cable")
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
    run(f'cloonix cli {NET} ssh srv "ip addr add 10.43.0.1/24 dev eth0 && ip link set dev eth0 up"')
    kea_start()
    step("act 2: both stations join the access point, with no address yet")
    put("sta1", "/etc/wpa_wlan0.conf", STA_CONF)
    run(f"""
cloonix cli {NET} ssh sta1 "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta1 "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(f'cloonix cli {NET} ssh sta1 "cat /tmp/wpa_wlan0.log"',
                            "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        sys.exit("sta1 did not join:\n" + log)
    put("sta2", "/etc/wpa_wlan0.conf", STA_CONF)
    run(f"""
cloonix cli {NET} ssh sta2 "ip link set dev wlan0 up"
cloonix cli {NET} ssh sta2 "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    # associated is not joined: CTRL-EVENT-CONNECTED, the keys in place
    joined, log = wait_said(f'cloonix cli {NET} ssh sta2 "cat /tmp/wpa_wlan0.log"',
                            "CTRL-EVENT-CONNECTED", 40)
    if not joined:
        failed("sta2 did not join:\n" + log)
    step("act 3: both ask an address, the DHCP counted on the cable of srv")
    asked = []
    run(f"cloonix cli {NET} cnf srv eth0 sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff srv eth0 --line udp port 67 or udp port 68",
                         2, during=lambda: asked.append(ask_both()))
    if not any(line.startswith("# waiting") for line in lines):
        failed("the cable of srv could not be sniffed: " + err)
    count = sum(1 for line in lines if line.startswith("pkt "))
    a1, a2 = asked[0]
    story()
    story("  sta1, a container, by dhcpcd: %s" % (a1 or "NO ADDRESS"))
    story("  sta2, a kvm, by dhclient:     %s" % (a2 or "NO ADDRESS"))
    story("  %d DHCP packets on the cable of srv" % count)
    story()
    hold()
    if not a1 or not a2:
        wifi_state(("ap", "sta1", "sta2"), air_name="cntwifi")
        sys.exit("a station got no address over the air")
    step("act 4: sta1 pings sta2 across the air, sta2 pings srv across the bridge")
    ping1 = run(f'cloonix cli {NET} ssh sta1 "ping -c 5 -W 2 {a2}"', check=False)
    ping2 = run(f'cloonix cli {NET} ssh sta2 "ping -c 5 -W 2 10.43.0.1"', check=False)
    ok1 = " 0% packet loss" in ping1.stdout
    ok2 = " 0% packet loss" in ping2.stdout
    story()
    story("  sta1 (cnt) -> sta2 (kvm), one air:       %s"
          % ("OK" if ok1 else "FAILS"))
    story("  sta2 (kvm) -> srv, air then cable:       %s"
          % ("OK" if ok2 else "FAILS"))
    story()
    hold()
    if not (ok1 and ok2):
        wifi_state(("ap", "sta1", "sta2"), air_name="cntwifi")
        failed("the pings of the home network failed")
    story("""
The broadcast of DHCP crossed the air encrypted, the bridge, then the cable
in clear: WPA2 protects the air, not the lan behind the box. A container and
a kvm are two stations like any others, the box does not know the
difference.""")
    story("the network is left up. The lease file of kea:")
    story(f'cloonix cli {NET} ssh srv "cat /var/lib/kea/leases4.csv"')

guarded(main, ["ap", "sta2", "sta1", "srv"])
