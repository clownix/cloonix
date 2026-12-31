#!/usr/bin/env python3
r"""bearer - a voice flow beside a download: a bearer of its own, QCI 1.

    ./bearer.py [net]              the net defaults to nemo

One cell, a PDN and one UE; a server on the PDN, the laptop of the
phone behind the UE. The laptop calls: 50 packets of 160 bytes a second
from its UDP port 12000 to port 15000 of the server, which sends each
back, the round trip of each measured. Beside it, a download of 60
Mbit/s, more than the cell carries::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2
     echo of udp 15000                               the call from udp 12000
     iperf3 -s                                       the download, -R

A bearer is one path of the packets of a phone, with one quality: its
QCI. The default bearer of the attach, QCI 9, carries everything in one
queue of the cell. pdn bearer=1:udp:10000-20000 makes the core open a
dedicated bearer at the attach, QCI 1, conversational voice, its
traffic flow template the UDP ports 10000 to 20000: its own queue in
the cell, served first, in RLC UM, nothing sent again:

  ACT 1  the call alone, then beside the download: on the default
         bearer it waits behind the queue of the download, 150 ms
         more, or is lost with it.
  ACT 2  pdn1 bearer=1:udp:10000-20000, ue1 switched off and on: the
         dedicated bearer at the attach; the same call beside the same
         download keeps the round trip of the call alone.

Image: perf_trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The packets of the call on the lan of the PDN, from the address of the
  PGW once the NAT took them:

    cloonix cli nemo cnf srv eth0 sniff=on
    cloonix cli nemo sniff srv eth0 --dump udp port 15000

  The E-RAB setup and its activate dedicated EPS bearer context request,
  the QCI and the TFT, then the call on LCID 4; in the webshark of lte1,
  filter nas-eps.nas_msg_esm_type == 0xc5 || mac-lte.dlsch.lcid == 4:

    cloonix cli nemo cnf lte1 sniff=on
"""
import os
import re
import sys
import threading
import time

# What every demo shares is in demos/lib/demolib.py, the lte part in
# demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, hold, item_show, num, place, put, run, ssh, step, story,
    tools_present)
from ltelib import attached, events, now_of, wait_event

ROOTFS_CHOICES = ("perf_trixie",)

HISTORY = """\
A cell shares one air between all the packets. LTE gave each kind of traffic a
bearer and a class, the QCI: 1 for the voice, 100 ms of delay at most, 9 for
the rest. MetroPCS opened the first commercial voice over LTE in August 2012,
in Dallas.

Today: the voice of a 4G phone has a bearer of its own, opened when the call
starts; the web and the downloads stay on the common one.
"""

SRV, PC1 = "srv", "pc1"
ALL = (SRV, PC1)
LTE = "lte1"
LAN_PDN, LAN_1 = "lan_pdn", "lan_ue1"
WIRING = {
    SRV: [(0, LAN_PDN, "172.17.0.2/24")],
    PC1: [(0, LAN_1, "172.16.0.2/24")],
}
GATEWAY = {PC1: "172.16.0.1"}
ADDR = {SRV: "172.17.0.2", PC1: "172.16.0.2"}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1))
BEARER = "1:udp:10000-20000"
CALL = 250
MBITS = re.compile(r"([\d.]+) Mbits/sec")

LAYOUT = {
    SRV: (-320, 0),
    LAN_PDN: (-160, 0),
    LTE: (0, 0),
    LAN_1: (160, 0),
    PC1: (320, 0),
}

ETHS = {
    (SRV, "eth0"): 90,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 90,
    (PC1, "eth0"): 270,
}

# srv: each datagram to its udp port 15000 sent back to who sent it
ECHO_PY = """import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((str(), 15000))
while True:
    d, a = s.recvfrom(2048)
    s.sendto(d, a)
"""

# pc1: n datagrams of 160 bytes, one each 20 ms, from its udp port 12000;
# sent, came back, the median and the most of their round trips in ms
CALL_PY = """import socket
import sys
import time
dst = (sys.argv[1], 15000)
n = int(sys.argv[2])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((str(), 12000))
s.setblocking(False)
sent = dict()
rtt = dict()
t0 = time.time()
k = 0
while time.time() < t0 + n * 0.02 + 1.5:
    now = time.time()
    if k < n and now >= t0 + k * 0.02:
        sent[k] = now
        s.sendto(k.to_bytes(4, sys.byteorder) + bytes(156), dst)
        k += 1
    try:
        d = s.recv(2048)
        j = int.from_bytes(d[:4], sys.byteorder)
        if j in sent and j not in rtt:
            rtt[j] = (time.time() - sent[j]) * 1000
    except BlockingIOError:
        time.sleep(0.0005)
v = sorted(rtt.values())
if v:
    print(n, len(v), round(v[len(v) // 2], 1), round(v[-1], 1))
else:
    print(n, 0, 0, 0)
"""

class Download(threading.Thread):
    """iperf3 of srv to pc1, 60 Mbit/s of UDP, in the background: what pc1
    received in Mbit/s once joined."""

    def __init__(self, secs):
        threading.Thread.__init__(self, daemon=True)
        self.secs, self.out = secs, ""
        self.start()

    def run(self):
        self.out = ssh(PC1, "iperf3 -c %s -u -b 60M -l 1400 -t %d -R -f m"
                       % (ADDR[SRV], self.secs), check=False)

    def mbps(self):
        self.join()
        for line in self.out.splitlines():
            m = MBITS.search(line) if "receiver" in line else None
            if m:
                return float(m.group(1))
        return 0.0

def call(what):
    """The call of pc1, CALL datagrams: (lost in percent, median ms, most
    ms), its line in the Comments panel."""
    out = ssh(PC1, "python3 /root/call.py %s %d" % (ADDR[SRV], CALL),
              check=False)
    w = out.split()
    if len(w) != 4:
        sys.exit("the call of pc1 said nothing to read: %s"
                 % (out.strip() or "no output"))
    n, got, med, most = int(w[0]), int(w[1]), float(w[2]), float(w[3])
    lost = 100.0 * (n - got) / n
    story("      %-28s %3d of %d back, %4.1f %% lost, round trip %6.1f ms, "
          "%6.1f at most" % (what, got, n, lost, med, most))
    return lost, med, most

def beside_download(what):
    """The call 3 s into a download of 12 s: the call, and the rate the
    download got."""
    down = Download(12)
    time.sleep(3)
    got = call(what)
    story("      %-28s %.1f Mbit/s received of 60" % ("the download",
                                                      down.mbps()))
    return got

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- pc1 172.16.0.2

    A call of 50 packets a second, beside a download faster than the
    cell: on the default bearer, then on a dedicated bearer of QCI 1.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the lte, their lans")
    build(rootfs)
    tools_present(SRV, "iperf3", "python3")
    tools_present(PC1, "iperf3", "python3")
    r = run("cloonix cli %s add lte %s enbs=1 pdns=1 ues=1" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    attached(LTE, ("ue1",))
    put(SRV, "/root/echo.py", ECHO_PY)
    put(PC1, "/root/call.py", CALL_PY)
    ssh(SRV, "python3 /root/echo.py </dev/null >/tmp/echo.log 2>&1 &")
    ssh(SRV, "iperf3 -s -D")
    time.sleep(1)

    step("act 1: the call alone, then beside the download")
    story()
    alone = call("the call alone")
    crowd = beside_download("beside the download")
    if alone[0] > 2 or alone[1] <= 0:
        failed("act 1: the call alone %s, 2 %% lost at most wanted"
               % (alone,))
    else:
        story()
        story("    One bearer, one queue in the cell: the packets of the call")
        story("    wait behind 512 of the download, the queue full drops what")
        story("    comes, theirs as the others.")
    if not (crowd[0] >= 10 or crowd[1] >= alone[1] + 80):
        failed("act 1: the call beside the download %s, alone %s: 10 %% "
               "lost or 80 ms more wanted" % (crowd, alone))

    step("act 2: a dedicated bearer of QCI 1 at the attach")
    run("cloonix cli %s cnf %s pdn1 bearer=%s" % (NET, LTE, BEARER), check=False)
    after = now_of(LTE)
    run("cloonix cli %s cnf %s ue1 power=off" % (NET, LTE), check=False)
    if wait_event(LTE, "detach", "ue1", after, 10) is None:
        failed("ue1 never detached:\n%s" % item_show(LTE).get("ue1"))
    run("cloonix cli %s cnf %s ue1 power=on" % (NET, LTE), check=False)
    attached(LTE, ("ue1",))
    ue = ""
    for _ in range(15):
        ue = item_show(LTE).get("ue1", "")
        if field(ue, "bearer") == "qci1":
            break
        time.sleep(1)
    else:
        failed("ue1 attached with no dedicated bearer of qci 1:\n%s" % ue)
    story()
    events(LTE, after)
    before = (num(ue, "b_tx"), num(ue, "b_rx"))
    dedic = beside_download("on its bearer of QCI 1")
    ue = item_show(LTE)["ue1"]
    story("      ue1 bearer=%s, %d packets up and %d down on it, %s too "
          "late" % (field(ue, "bearer"), num(ue, "b_tx") - before[0],
                    num(ue, "b_rx") - before[1], field(ue, "b_late")))
    story()
    story("    The call has a queue of its own, served first each")
    story("    millisecond; the download keeps the rest of the cell.")
    if not (dedic[0] <= 2 and dedic[1] <= alone[1] + 40):
        failed("act 2: the call on its bearer %s, alone %s: 2 %% lost at "
               "most and 40 ms more at most wanted" % (dedic, alone))
    if num(ue, "b_rx") - before[1] < 0.9 * CALL * (100 - dedic[0]) / 100:
        failed("act 2: %d packets down on the dedicated bearer, the call "
               "had %d come back:\n%s" % (num(ue, "b_rx") - before[1],
                                          CALL * (100 - dedic[0]) / 100,
                                          ue))
    hold()

    story("""
The lte is left in place, the dedicated bearer of ue1 up. Things to try:

  the call again, from pc1, 250 packets:
cloonix cli %s ssh pc1 "python3 /root/call.py 172.17.0.2 250"

  the counters of the bearer, packets up, down, and dropped too late
  for the 100 ms of QCI 1:
cloonix cli %s cnf %s show

  the E-RAB setup and the call on LCID 4, in the webshark of lte1 with
  the filter nas-eps.nas_msg_esm_type == 0xc5 || mac-lte.dlsch.lcid == 4:
cloonix cli %s cnf %s sniff=on
""" % (NET, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
