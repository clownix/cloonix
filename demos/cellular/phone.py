#!/usr/bin/env python3
r"""phone - one phone, two radios: the wifi of its home, then the cell.

    ./phone.py [net]               the net defaults to nemo

A phone with a radio of wifi and the modem of ue1 of an lte, a home
access point that routes to the server, the server on the lan of the
PDN. The phone walks out of its home; ue1 goes with it on the map
(ue1 at=phone)::

                     wifi 192.168.7.0/24
     phone ((( cntwifi ))) home 172.17.0.3 ---+
       |                                      |
       +--- lan_ue1 --- U1 [ lte1 ] P1 --- lan_pdn --- srv 172.17.0.2
    172.16.0.2                      172.17.0.1

          home x=0             walk, 18 km/h
       phone x=5  ------------------------------------>
                      the wifi lost near 130 m

Multipath TCP is one connection over several paths, each a TCP subflow
of its own address: the phone opens it on its wifi and adds a subflow
from its cell, data going on the faster; a path that dies leaves the
others carrying it:

  ACT 1  at home: one MPTCP transfer, two subflows, the wifi carrying
         the bytes.
  ACT 2  the phone walks away at 18 km/h: the wifi fades and is lost,
         the cell takes the transfer; it never stops.
  ACT 3  back home, plain TCP on the wifi, the same walk: the
         connection is bound to the address of the wifi, it dies with
         it.

Image: perf_trixie
Size:  3 containers, 2 lans, 1 air, 1 lte

THE PACKET TO CATCH
-------------------
  The two subflows of the transfer, one from each address of the phone,
  then the one of the cell alone:

    cloonix cli nemo ssh phone "ss -tn state established dport = :5201"

  The MP_CAPABLE of the first subflow and the MP_JOIN of the second on
  the lan of the PDN; in the webshark of srv eth0, filter mptcp:

    cloonix cli nemo cnf srv eth0 sniff=on
"""
import os
import re
import sys
import threading
import time

# What every demo shares is in demos/lib/demolib.py, the wifi part in
# demos/lib/wifilib.py, the lte part in demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, cable_all, check_net, choose_rootfs, cli, create, erase_net,
    failed, guarded, hold, in_parallel, place, run, ssh, step, story,
    tools_present, wait_answer)
from demolib import address as eth_address
from ltelib import attached
from wifilib import (
    address, create_radio_cnt, hostapd, hwsim_on_host, joins, ping_until,
    station, wait_joined, wait_link, wifi_state)

ROOTFS_CHOICES = ("perf_trixie",)
HOST_MODULES = ("mac80211_hwsim radios=0",)

HISTORY = """\
Olivier Bonaventure and his team at Louvain wrote Multipath TCP for linux from
2009; it is RFC 6824 in 2013, RFC 8684 in 2020, and in the linux kernel since
5.6. The iPhone carried Siri over it in 2013, on its wifi and its cell at
once.

Today: a connection of Multipath TCP goes on when the phone leaves its wifi; a
plain TCP is bound to its first address and dies with it.
"""

SRV, HOME, PHONE = "srv", "home", "phone"
ALL = (SRV, HOME, PHONE)
LTE = "lte1"
AIR = "cntwifi"
LAN_PDN, LAN_1 = "lan_pdn", "lan_ue1"
WIRING = {
    SRV: [(0, LAN_PDN, "172.17.0.2/24")],
    HOME: [(0, LAN_PDN, "172.17.0.3/24")],
    PHONE: [(0, LAN_1, "172.16.0.2/24")],
}
GATEWAY = {}
RADIOS = {HOME: 1, PHONE: 1}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1))
SRV_IP = "172.17.0.2"

LAYOUT = {
    SRV: (-320, -60),
    LAN_PDN: (-160, -60),
    LTE: (0, -60),
    LAN_1: (160, -60),
    PHONE: (320, -60),
    HOME: (-160, 100),
    AIR: (160, 100),
}

ETHS = {
    (SRV, "eth0"): 90,
    (HOME, "eth0"): 0,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 90,
    (PHONE, "eth0"): 270,
}

AP_CONF = """interface=wlan0
driver=nl80211
ssid=cloonix-home
hw_mode=g
channel=1
ieee80211n=1
"""

STA_CONF = """network={
    ssid="cloonix-home"
    key_mgmt=NONE
}
"""

# the phone: a route per address for the subflows, the wifi first
PHONE_ROUTES = (
    "ip rule add from 192.168.7.10 table 101",
    "ip route add default via 192.168.7.1 dev wlan0 table 101",
    "ip rule add from 172.16.0.2 table 102",
    "ip route add default via 172.16.0.1 dev eth0 table 102",
    "ip route add default via 192.168.7.1 dev wlan0 metric 100",
    "ip route add default via 172.16.0.1 dev eth0 metric 200",
    "ip mptcp limits set subflow 2 add_addr_accepted 2",
    "ip mptcp endpoint add 172.16.0.2 dev eth0 subflow",
)
SRV_SETUP = (
    "ip route add 192.168.7.0/24 via 172.17.0.3",
    "ip mptcp limits set subflow 2 add_addr_accepted 2",
    "mptcpize run iperf3 -s -D",
)


class Transfer(threading.Thread):
    """iperf3 from the phone to srv, 4 Mb/s for secs, in the background:
    MPTCP through mptcpize, or plain TCP that ends 5 s after its last
    progress; an MPTCP socket refuses the TCP_USER_TIMEOUT of that end."""

    def __init__(self, secs, mptcp):
        threading.Thread.__init__(self, daemon=True)
        self.cmd = ("%siperf3 -c %s -t %d -b 4M -i 2 -f m%s 2>&1"
                    % ("mptcpize run " if mptcp else "", SRV_IP, secs,
                       "" if mptcp else " --snd-timeout 5000"))
        self.out = ""
        self.start()

    def run(self):
        # the server opens its port again after each test: who comes just
        # before is cut at once, and calls again
        for _ in range(3):
            t0 = time.time()
            self.out = ssh(PHONE, self.cmd, check=False)
            if "error" not in self.out or time.time() - t0 > 2:
                break
            time.sleep(0.5)

    def rates(self):
        """the Mb/s of each 2 s and the Mb/s received at the end, None when
        the transfer did not end"""
        self.join()
        got = [float(m) for m in re.findall(
            r"\]\s+[\d.]+-[\d.]+\s+sec\s+[\d.]+ \w?Bytes\s+([\d.]+) Mbits/sec"
            r"(?!.*(?:sender|receiver))", self.out)]
        end = re.search(r"([\d.]+) Mbits/sec\s+receiver", self.out)
        return got, float(end.group(1)) if end else None


def counters():
    """the bytes the phone sent on its wifi and on its cell"""
    out = ssh(PHONE, "cat /sys/class/net/wlan0/statistics/tx_bytes "
                     "/sys/class/net/eth0/statistics/tx_bytes", check=False)
    vals = [int(v) for v in out.split() if v.isdigit()]
    return vals if len(vals) == 2 else [0, 0]


def walk(secs, mptcp):
    """The phone walking away while it sends, a line each 2 s: the place,
    the wifi, the Mb/s of each radio; the samples (wifi, cell Mb/s)."""
    t0 = time.time()
    xfer = Transfer(secs, mptcp)
    time.sleep(2)
    cli("cnf", PHONE, "map", "speed=18", "heading=0")
    story("      s      x   wifi            wifi Mb/s   cell Mb/s")
    last, lt, samples = counters(), time.time(), []
    while xfer.is_alive() and time.time() - t0 < secs + 15:
        time.sleep(2)
        now, nt = counters(), time.time()
        mbps = [(now[i] - last[i]) * 8 / 1e6 / (nt - lt) for i in (0, 1)]
        sig = re.search(r"signal: (-?\d+) dBm", ssh(
            PHONE, "iw dev wlan0 link", check=False))
        story("    %3.0f  %5.0f   %-14s  %9.1f   %9.1f"
              % (nt - t0, 5 + 5 * max(0, nt - t0 - 2),
                 ("%s dBm" % sig.group(1)) if sig else "not connected",
                 mbps[0], mbps[1]))
        samples.append((mbps[0], mbps[1], sig is not None))
        last, lt = now, nt
    cli("cnf", PHONE, "map", "speed=0")
    return xfer, samples


def home_again():
    before = joins(PHONE)
    cli("cnf", PHONE, "map", "x=5", "y=0", "speed=0")
    if not wait_joined(PHONE, before, 60) and not wait_link(PHONE, True, 30):
        wifi_state((HOME, PHONE), air_name=AIR)
        sys.exit("home again, the phone does not join its wifi")
    ping_until(PHONE, "192.168.7.1", (HOME, PHONE), AIR)


def main():
    hwsim_on_host()
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     phone ((( wifi ))) home --- lan_pdn --- srv
       +--- lan_ue1 --- [ lte1 ] ---+

    A phone walking out of its home, sending to a server.
""")
    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("the server, the home, the phone, the lte, their lans")
    in_parallel(lambda n: create_radio_cnt(n, rootfs) if n in RADIOS
                else create(n, rootfs), list(ALL), "add cnt")
    for n in ALL:
        wait_answer(n)
    tools_present(PHONE, "iw", "wpa_supplicant", "iperf3", "mptcpize")
    tools_present(HOME, "hostapd")
    tools_present(SRV, "iperf3", "mptcpize")
    r = run("cloonix cli %s add lte %s enbs=1 pdns=1 ues=1" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    cable_all()
    in_parallel(eth_address, list(ALL), "address")
    attached(LTE, ("ue1",))

    step("the map: the home at 0 0, the phone 5 m from it, the cell 500 m")
    cli("cnf", HOME, "map", "x=0", "y=0")
    cli("cnf", PHONE, "map", "x=5", "y=0")
    run("cloonix cli %s cnf %s enb1 x=300 y=400" % (NET, LTE), check=False)
    r = run("cloonix cli %s cnf %s ue1 at=%s" % (NET, LTE, PHONE), check=False)
    if r.returncode:
        sys.exit("ue1 at=%s refused: %s" % (PHONE, (r.stdout + r.stderr)
                                            .strip()))
    hostapd(HOME, AP_CONF)
    address(HOME, "wlan0", "192.168.7.1/24")
    ssh(HOME, "sysctl -w net.ipv4.ip_forward=1")
    station(PHONE, STA_CONF)
    address(PHONE, "wlan0", "192.168.7.10/24")
    for cmd in PHONE_ROUTES:
        ssh(PHONE, cmd)
    for cmd in SRV_SETUP:
        ssh(SRV, cmd)
    ping_until(PHONE, SRV_IP, (HOME, PHONE), AIR)

    step("act 1: at home, one MPTCP transfer on the wifi and the cell")
    before = counters()
    xfer = Transfer(10, True)
    time.sleep(4)
    subs = ssh(PHONE, "ss -tn state established dport = :5201", check=False)
    for line in subs.splitlines():
        story("    " + line)
    got, end = xfer.rates()
    after = counters()
    story("      sent on the wifi %.1f MB, on the cell %.1f MB, received "
          "%s Mb/s" % ((after[0] - before[0]) / 1e6,
                       (after[1] - before[1]) / 1e6, end))
    hold()
    local = set(re.findall(r"(\d+\.\d+\.\d+\.\d+)(?:%%\S+)?:\d+\s+%s:5201"
                           % SRV_IP, subs))
    if end is None or local != {"192.168.7.10", "172.16.0.2"}:
        sys.exit("act 1: subflows from %s, the transfer %s; one from each "
                 "address of the phone and its end wanted:\n%s"
                 % (sorted(local), end, xfer.out))

    step("act 2: the phone walks away at 18 km/h, MPTCP")
    xfer, samples = walk(50, True)
    got, end = xfer.rates()
    lost = [s for s in samples if not s[2]]
    stalled = sum(1 for g in got if g < 0.5)
    story("      the transfer: %d intervals of 2 s, %d of them under "
          "0.5 Mb/s, %s Mb/s received" % (len(got), stalled, end))
    hold()
    carried = sum(1 for s in lost if s[1] >= 2)
    if end is None or carried < 3:
        sys.exit("act 2: the cell at 2 Mb/s and more in %d samples of %d "
                 "without the wifi, the transfer %s; the cell carrying it "
                 "once the wifi is lost wanted:\n%s"
                 % (carried, len(lost), end, xfer.out))

    step("act 3: back home, plain TCP on the wifi, the same walk")
    home_again()
    xfer, samples = walk(40, False)
    got, end = xfer.rates()
    zero = sum(1 for g in got if g < 0.5)
    story("      the transfer: %d intervals of 2 s, %d of them under "
          "0.5 Mb/s, %s" % (len(got), zero, "%s Mb/s received" % end
                            if end is not None else "ended in an error"))
    hold()
    cell = max(s[1] for s in samples) if samples else 0
    if cell > 0.5 or (end is not None and zero < 3):
        failed("act 3: the cell carried %.1f Mb/s, %d intervals stopped; "
               "the connection dead with the wifi wanted:\n%s"
               % (cell, zero, xfer.out))
    cli("cnf", PHONE, "map", "x=5", "y=0")

    story("""
The phone is back at home, its wifi joining again. Things to try:

  the cell as a backup only, as a phone does: no byte on it while the
  wifi lasts:
cloonix cli %s ssh %s "ip mptcp endpoint flush"
cloonix cli %s ssh %s "ip mptcp endpoint add 172.16.0.2 dev eth0 subflow backup"

  the place of the phone given to its programs as a GPS, NMEA on udp:
cloonix cli %s cnf %s map gps=on
cloonix cli %s ssh %s "tcpdump -i lo -A -n -c 2 udp port 10110"

  the map in the browser: the Map button of the canvas.
""" % (NET, PHONE, NET, PHONE, NET, PHONE, NET, PHONE))


if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
