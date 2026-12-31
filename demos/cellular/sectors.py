#!/usr/bin/env python3
r"""sectors - one mast, three cells: the band used three times over.

    ./sectors.py [net]             the net defaults to nemo

One lte of three cells on one mast at x=0 y=0, one band for all three;
a server on the PDN, the laptop of a phone behind ue1, at 300 m from
the mast toward 30 degrees::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

                 enb2 az=120   y
                       \       |      ue1 x=260 y=150, 30 degrees
                        \      |    .
                         \     |  .
                           mast ------------- x   enb1 az=0
                         /
                        /
                 enb3 az=240

A cell with no az= sends the same power all around. A cell given az=
has the antenna of a sector: the most toward its az, 12 dB less at 70
degrees off, 25 dB less behind, the pattern of TR 36.814. Three sectors
of 120 degrees share one mast and one band, each the interference of the
others only where they point:

  ACT 1  the three cells all around, enb2 and enb3 full of phones: ue1
         gets from them the signal of its own cell twice, its sinr
         under 0 dB, its rate a few Mbit/s.
  ACT 2  enb1 az=0, enb2 az=120, enb3 az=240, still full: enb2 and enb3
         point away from ue1, 18 dB less, its sinr over 10 dB; the same
         band, the same load, the rate several times.
  ACT 3  enb2 and enb3 empty, ue1 drives north at 120 km/h past the
         mast: out of the sector of enb1 into the one of enb2, a
         handover near 65 degrees, no ping lost.

Image: perf_trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The echo requests of pc1 on the lan of the PDN, none missing across
  the handover between the sectors:

    cloonix cli nemo cnf srv eth0 sniff=on
    cloonix cli nemo sniff srv eth0 --dump icmp

  The measurement report of ue1 and the handover from enb1 to enb2, two
  cells of one site, over X2; in the webshark of lte1, filter ltes1:

    cloonix cli nemo cnf lte1 sniff=on
"""
import math
import os
import re
import sys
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
    guarded, hold, iperf_idle, item_show, num, place, run, ssh, step, story,
    tools_present)
from ltelib import Pinger, attached, events, now_of, wait_event

ROOTFS_CHOICES = ("perf_trixie",)

HISTORY = """\
A cell with one antenna all around hears its neighbours from every side. Three
antennas of 120 degrees on one mast make three cells, each hearing only what
is in front, as Bell Labs set out for the first cellular network, opened in
Chicago in 1983. LTE uses one band in all three.

Today: a site of 4G or 5G is three sectors, or six; a phone that walks round
the mast goes from one to the next.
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

def rate():
    """Mbit/s pc1 receives of a UDP flow of 50 Mbit/s from srv."""
    iperf_idle(SRV)
    out = ssh(PC1, "iperf3 -c %s -u -b 50M -l 1400 -t 4 -R -f m"
              % ADDR[SRV], check=False)
    for line in out.splitlines():
        m = MBITS.search(line) if "receiver" in line else None
        if m:
            return float(m.group(1))
    sys.exit("iperf3 of pc1 gave no rate: %s"
             % (out.strip().splitlines() or ["nothing"])[-1])

def radio(what):
    """The line of ue1 in show, then the rate it receives: (sinr, rate)."""
    time.sleep(2)
    ue = item_show(LTE)["ue1"]
    mbps = rate()
    story("      %-26s cell=%s rsrp=%-7s sinr=%-5s cqi=%-3s %5.1f Mbit/s"
          % (what, field(ue, "cell"), field(ue, "rsrp"), field(ue, "sinr"),
             field(ue, "cqi"), mbps))
    if field(ue, "cell") != "1":
        failed("%s: ue1 on cell %s, enb1 wanted:\n%s"
               % (what, field(ue, "cell"), ue))
    return num(ue, "sinr"), mbps

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- pc1 172.16.0.2

         enb1 enb2 enb3 on one mast, ue1 at 300 m toward 30 degrees

    Three cells of one band on one mast: all around, then in sectors.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the lte, their lans")
    build(rootfs)
    tools_present(SRV, "iperf3")
    tools_present(PC1, "iperf3")
    r = run("cloonix cli %s add lte %s enbs=3 pdns=1 ues=1" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    attached(LTE, ("ue1",))
    ssh(SRV, "iperf3 -s -D")

    step("act 1: three cells all around one mast, enb2 and enb3 full")
    run("cloonix cli %s cnf %s enb2 x=0 y=0 load=100" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s enb3 x=0 y=0 load=100" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s ue1 x=259.81 y=150" % (NET, LTE), check=False)
    story()
    omni = radio("all around")
    if not (omni[0] < 0 and omni[1] < 10):
        failed("act 1: sinr %.1f dB, %.1f Mbit/s: under 0 dB and 10 "
               "Mbit/s wanted" % omni)
    else:
        story()
        story("    At one place, the three cells reach ue1 at one power: enb2")
        story("    and enb3, sending on every resource block, are twice the")
        story("    signal of enb1 in interference, 3 dB over it.")

    step("act 2: three sectors, az=0, 120 and 240")
    for k, az in ((1, 0), (2, 120), (3, 240)):
        run("cloonix cli %s cnf %s enb%d az=%d" % (NET, LTE, k, az), check=False)
    story()
    sect = radio("in sectors")
    if not (sect[0] > omni[0] + 12 and sect[1] > 3 * omni[1]):
        failed("act 2: sinr %.1f dB, %.1f Mbit/s in sectors, %.1f dB, "
               "%.1f Mbit/s all around: 12 dB more and 3 times the rate "
               "wanted" % (sect + omni))
    else:
        story()
        story("    ue1 is 30 degrees off enb1, 2 dB down; 90 degrees off enb2,")
        story("    20 dB down; behind enb3, 25 dB down. The interference falls")
        story("    18 dB, the same band carries the rate of a cell alone.")
        hold()

    step("act 3: ue1 drives north past the mast, enb2 and enb3 empty")
    run("cloonix cli %s cnf %s enb2 load=0" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s enb3 load=0" % (NET, LTE), check=False)
    rlf = num(item_show(LTE)["ue1"], "rlf")
    after = now_of(LTE)
    pinger = Pinger(PC1, ADDR[SRV], 100)
    run("cloonix cli %s cnf %s ue1 speed=120 heading=90" % (NET, LTE), check=False)
    ev = wait_event(LTE, "handover", "ue1", after, 30)
    ue = item_show(LTE)["ue1"]
    run("cloonix cli %s cnf %s ue1 speed=0" % (NET, LTE), check=False)
    lost = pinger.lost()
    angle = math.degrees(math.atan2(num(ue, "y"), num(ue, "x")))
    story()
    events(LTE, after)
    story("      ue1 at x=%s y=%s, %.0f degrees from the mast, on cell %s, "
          "%d of %d pings lost" % (field(ue, "x"), field(ue, "y"), angle,
                                   field(ue, "cell"), lost, pinger.count))
    story()
    story("    Near 65 degrees ue1 is 55 degrees off enb2 and 65 off enb1:")
    story("    enb2 3 dB above enb1 for 480 ms, event A3, the report, the")
    story("    handover over X2 between two cells of one mast.")
    if ev is None or field(ue, "cell") != "2":
        failed("act 3: no handover of ue1 to enb2 in 30 s:\n%s" % ue)
    if not (55 <= angle <= 80 and lost <= 1 and num(ue, "rlf") == rlf):
        failed("act 3: the handover at %.0f degrees, %d pings lost, rlf "
               "%s then %s: 55 to 80 degrees, 1 lost at most and no radio "
               "link failure wanted" % (angle, lost, rlf, field(ue, "rlf")))

    story("""
The lte is left in place, three sectors on one mast. Things to try:

  ue1 back south, into the sector of enb1 again:
cloonix cli %s cnf %s ue1 speed=120 heading=270

  enb1 all around again, its signal and its interference the same in
  every direction:
cloonix cli %s cnf %s enb1 az=off

  the X2 messages of the handovers, in the webshark of lte1 with the
  filter ltes1:
cloonix cli %s cnf %s sniff=on
""" % (NET, LTE, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
