#!/usr/bin/env python3
"""cntkvm_enterprise - WPA2-Enterprise, a login per user: the roles of 802.1X.

    ./cntkvm_enterprise.py [net]    the net defaults to nemo

The wifi of a company or a university: no shared passphrase, a login::

      alice (cnt)                                      radius (cnt)
      bob (kvm)    (((  cntwifi  )))  ap (kvm) -- lan1 -- 10.44.0.2
      mallory (cnt)                  10.44.0.1

Each station runs wpa_supplicant, the supplicant. The access point, hostapd
in a kvm, is the authenticator: it knows no password, it relays EAP from
the air into RADIUS on the cable. freeradius in a container is the
authentication server. alice and bob log in with PEAP and MSCHAPv2, then
ping each other; mallory gives a wrong password and never gets a key.

Image: radius_trixie, trixie.qcow2
Size:  3 cnt, 2 kvm, 1 air, 1 lan

THE PACKET TO CATCH
-------------------
  The questions of the access point and the answers of the server:

      cloonix cli nemo sniff radius eth0 --dump udp port 1812

  and on the air the EAP of each station, then its 4-way handshake:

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
    show, step, story, wait_answer, wait_said)
from wifilib import hwsim_on_host, wifi_state

HISTORY = """\
802.1X, of 2001, puts a guard at the door of a network: it passes the words of
a user to a RADIUS server and opens or not. 802.11i made it the enterprise
mode of WPA2 in 2004. PEAP, of 2002, wraps the password in TLS.
"""

HOST_MODULES = ("mac80211_hwsim radios=0",)
ALICE, BOB, MAL = "alice", "bob", "mallory"
PASSWORD = {ALICE: "alicepass", BOB: "bobpass", MAL: "guessed"}

AP_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-corp
hw_mode=g
channel=6
ieee8021x=1
wpa=2
wpa_key_mgmt=WPA-EAP
rsn_pairwise=CCMP
own_ip_addr=10.44.0.1
nas_identifier=ap
auth_server_addr=10.44.0.2
auth_server_port=1812
auth_server_shared_secret=clownixRadiusSecret
"""

CLIENT_SNIP = """client ap {
    ipaddr = 10.44.0.1
    secret = clownixRadiusSecret
}
"""

USERS_SNIP = """alice Cleartext-Password := "alicepass"
bob Cleartext-Password := "bobpass"
mallory Cleartext-Password := "mallorypass"
"""

def sta_conf(node):
    return """network={
    ssid="cloonix-corp"
    key_mgmt=WPA-EAP
    eap=PEAP
    identity="%s"
    password="%s"
    phase2="auth=MSCHAPV2"
}
""" % (node, PASSWORD[node])

def radius_start():
    d = run(f'cloonix cli {NET} ssh radius "ls -d /etc/freeradius/*/ 2>/dev/null | head -n1"', check=False).stdout.strip().rstrip("/") or "/etc/freeradius/3.0"
    put("radius", "/tmp/client.snip", CLIENT_SNIP)
    put("radius", "/tmp/users.snip", USERS_SNIP)
    run(f'cloonix cli {NET} ssh radius "cat /tmp/client.snip >> {d}/clients.conf"')
    auth = "%s/mods-config/files/authorize" % d
    run(f'cloonix cli {NET} ssh radius "if [ -f {auth} ]; then cat /tmp/users.snip >> {auth}; else cat /tmp/users.snip >> {d}/users; fi"', check=False)
    # the image files belong to root inside: freeradius stays root
    run(f'''cloonix cli {NET} ssh radius "sed -i -E '/^[[:space:]]*(user|group) = freerad/d' {d}/radiusd.conf"''')
    run(f'cloonix cli {NET} ssh radius "freeradius"', check=False)
    for _ in range(20):
        if run(f'cloonix cli {NET} ssh radius "ss -lun 2>/dev/null | grep -q :1812 && echo up"', check=False).stdout.strip():
            return
        time.sleep(1)
    sys.exit("freeradius did not start:\n%s"
             % run(f'cloonix cli {NET} ssh radius "freeradius -XC 2>&1 | tail -n 20"', check=False).stdout)

def authorized(line):
    """EAP succeeded and the keys are in place, in the log of
    wpa_supplicant line reads: True, False on an EAP failure or after 40 s"""
    show(line)
    end = time.time() + 40
    while time.time() < end:
        log = run(line, check=False, quiet=True).stdout
        if "CTRL-EVENT-CONNECTED" in log:
            return True
        if "CTRL-EVENT-EAP-FAILURE" in log:
            return False
        time.sleep(2)
    return False

def login_all():
    put("alice", "/etc/wpa_wlan0.conf", sta_conf("alice"))
    put("bob", "/etc/wpa_wlan0.conf", sta_conf("bob"))
    put("mallory", "/etc/wpa_wlan0.conf", sta_conf("mallory"))
    run(f"""
cloonix cli {NET} ssh alice "ip link set dev wlan0 up"
cloonix cli {NET} ssh alice "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
cloonix cli {NET} ssh bob "ip link set dev wlan0 up"
cloonix cli {NET} ssh bob "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
cloonix cli {NET} ssh mallory "ip link set dev wlan0 up"
cloonix cli {NET} ssh mallory "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf -f /tmp/wpa_wlan0.log"
""")
    return {
        "alice": authorized(f'cloonix cli {NET} ssh alice "cat /tmp/wpa_wlan0.log"'),
        "bob": authorized(f'cloonix cli {NET} ssh bob "cat /tmp/wpa_wlan0.log"'),
        "mallory": authorized(f'cloonix cli {NET} ssh mallory "cat /tmp/wpa_wlan0.log"')}

def main():
    hwsim_on_host()
    need_image("radius_trixie")
    need_image("trixie.qcow2")
    story(HISTORY)
    story()
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf alice x=-260 y=-100
cloonix cli {NET} cnf bob x=-260 y=0
cloonix cli {NET} cnf mallory x=-260 y=100
cloonix cli {NET} cnf cntwifi x=-130 y=0
cloonix cli {NET} cnf ap x=0 y=0
cloonix cli {NET} cnf lan1 x=130 y=0
cloonix cli {NET} cnf radius x=260 y=0
cloonix cli {NET} cnf ap eth0 angle=90
cloonix cli {NET} cnf radius eth0 angle=270
""")
    step("a kvm authenticator, a RADIUS server, three stations")
    run(f"""
cloonix cli {NET} add kvm ap ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add kvm bob ram=1000 cpu=2 eth=1 trixie.qcow2 wlan=1
cloonix cli {NET} add cnt alice eth=1 radius_trixie wlan=1
cloonix cli {NET} add cnt mallory eth=1 radius_trixie wlan=1
cloonix cli {NET} add cnt radius eth=1 radius_trixie
cloonix cli {NET} plug ap eth0 lan1
cloonix cli {NET} plug radius eth0 lan1
""")
    wait_answer("ap", 180)
    wait_answer("radius", 180)
    wait_answer("alice", 180)
    wait_answer("bob", 180)
    wait_answer("mallory", 180)
    # the agent of a kvm makes its radios a few seconds after it answers
    got, _ = wait_said(f'cloonix cli {NET} ssh ap "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("ap has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh alice "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("alice has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh bob "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("bob has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    got, _ = wait_said(f'cloonix cli {NET} ssh mallory "test -d /sys/class/net/wlan0 && echo radio"', "radio", 60)
    if not got:
        sys.exit("mallory has no wlan0 after 60 s: its agent did not make the radios, the reason is in the syslog of the host")
    step("the kvm radios put on cntwifi, the air of the containers")
    run(f"""
cloonix cli {NET} plug ap wlan0 cntwifi
cloonix cli {NET} plug bob wlan0 cntwifi
""")
    step("act 1: freeradius knows ap and three users; hostapd asks it")
    run(f"""
cloonix cli {NET} ssh ap "ip addr add 10.44.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh radius "ip addr add 10.44.0.2/24 dev eth0 && ip link set dev eth0 up"
""")
    radius_start()
    put("ap", "/etc/hostapd.conf", AP_CONF)
    run(f'cloonix cli {NET} ssh ap "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &"')
    up, log = wait_said(f'cloonix cli {NET} ssh ap "cat /tmp/hostapd.log"',
                        "AP-ENABLED", 20)
    if not up:
        failed("hostapd of ap did not come up:\n" + log)
    step("act 2: alice, bob and mallory log in, RADIUS counted on the cable")
    logged = []
    run(f"cloonix cli {NET} cnf radius eth0 sniff=on")
    lines, err = capture(f"cloonix cli {NET} sniff radius eth0 --line udp port 1812",
                         2, during=lambda: logged.append(login_all()))
    if not any(line.startswith("# waiting") for line in lines):
        failed("the cable of radius could not be sniffed: " + err)
    count = sum(1 for line in lines if line.startswith("pkt "))
    res = logged[0]
    story()
    story("  alice (cnt), right password:   %s"
          % ("in" if res["alice"] else "REFUSED"))
    story("  bob (kvm), right password:     %s"
          % ("in" if res["bob"] else "REFUSED"))
    story("  mallory (cnt), wrong password: %s"
          % ("IN" if res["mallory"] else "refused"))
    story("  %d RADIUS packets between ap and the server" % count)
    story()
    hold()
    if not res["alice"] or not res["bob"] or res["mallory"]:
        wifi_state(("ap", "alice", "bob", "mallory"), air_name="cntwifi")
        failed("the logins did not end as they should")
    step("act 3: alice and bob, both let in, ping each other")
    run(f"""
cloonix cli {NET} ssh alice "ip addr add 10.44.1.11/24 dev wlan0 && ip link set dev wlan0 up"
cloonix cli {NET} ssh bob "ip addr add 10.44.1.12/24 dev wlan0 && ip link set dev wlan0 up"
""")
    ok, out = wait_said(f'cloonix cli {NET} ssh alice "ping -c 5 -W 2 10.44.1.12"',
                        " 0% packet loss", 30)
    link = run(f'cloonix cli {NET} ssh mallory "iw dev wlan0 link"', check=False).stdout
    story()
    story("  alice (cnt) -> bob (kvm): %s" % ("OK" if ok else "FAILS"))
    story("  mallory: %s" % (link.splitlines() or ["?"])[0])
    story()
    hold()
    if not ok:
        wifi_state(("ap", "alice", "bob"), air_name="cntwifi")
        failed("alice does not reach bob:\n%s" % out)
    story("""
The access point never saw a password: it carried EAP from the air to the
cable and obeyed Access-Accept and Access-Reject. The passwords crossed the
air inside TLS, PEAP; the stations here accept any server certificate, a
real network gives them its CA with ca_cert= in the supplicant.""")
    story("the network is left up. The server, in the foreground:")
    story(f'cloonix cli {NET} ssh radius "pkill freeradius; freeradius -X"')

guarded(main, ["ap", "bob", "alice", "mallory", "radius"])
