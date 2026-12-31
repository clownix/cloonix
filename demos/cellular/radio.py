#!/usr/bin/env python3
r"""radio - one phone moved around its cell: its rsrp, sinr, cqi and rate.

    ./radio.py [net]               the net defaults to nemo

One lte, two cells 500 m apart, a PDN and one UE; a server on the PDN,
a laptop behind the UE::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

                 enb1 x=0                    enb2 x=500
                   |-------------------------------|
                      ue1 at 100, 1000, 2000 m of enb1

The cell picks for each transport block the modulation and coding the
CQI of the UE allows; the CQI follows the SINR, the signal of the cell
against the noise and the cells around. iperf3 sends a UDP flow from srv
to pc1 faster than the air carries: what pc1 receives is the rate of the
radio at that place.

  ACT 1  enb2 off, ue1 at 100, 1000 then 2000 m of enb1: the rsrp falls
         from -60 to -109 dBm, the cqi stays at 15 while the sinr is over
         22.7 dB, then falls to 11; the rate from 35 to 21 Mbit/s.
  ACT 2  fading=eva70 at 1000 m, a car at 70 Hz of doppler: the cqi
         moves from report to report, HARQ sends again what the fades
         took, the rate falls to about half.
  ACT 3  enb2 on at 300 m of ue1, then full with load=100: the sinr
         falls from 20 to 7 dB, the rate from 29 to 9 Mbit/s.
  ACT 4  enb1 at bw=20, 100 resource blocks, the rate twice; tm=3, two
         layers, twice again.

Image: perf_trixie (iperf3)
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The UDP flow of iperf3 on the wire of pc1, its gaps the datagrams the
  air did not carry:

    cloonix cli nemo cnf pc1 eth0 sniff=on
    cloonix cli nemo sniff pc1 eth0 --count

  On the air, each transport block with its MCS and its HARQ
  transmissions, in the webshark of lte1 with the filter lte.ntx > 1:

    cloonix cli nemo cnf lte1 sniff=on
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, hold, iperf_idle, item_show, num, place, run, ssh, step, story,
    tools_present)
from ltelib import attached

ROOTFS_CHOICES = ("perf_trixie",)

HISTORY = """\
Douglas H. Ring of Bell Labs described in 1947 a network of small cells, each
frequency used again a few cells away. In 2002 the phone began to report the
quality of its channel, and the base station to choose the coding of each
transmission. LTE, of 2008, shares blocks of 180 kHz every millisecond; its
first networks opened in Stockholm and Oslo in December 2009.

Today: the rate of a phone follows its place, the load of the cells around and
its movement.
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

def rate(offer):
    """Mbit/s pc1 receives of a UDP flow of offer Mbit/s from srv."""
    iperf_idle(SRV)
    out = ssh(PC1, "iperf3 -c %s -u -b %dM -l 1400 -t 4 -R -f m"
              % (ADDR[SRV], offer), check=False)
    for line in out.splitlines():
        m = MBITS.search(line) if "receiver" in line else None
        if m:
            return float(m.group(1))
    sys.exit("iperf3 of pc1 gave no rate: %s"
             % (out.strip().splitlines() or ["nothing"])[-1])

def radio(what, offer=50):
    """The line of ue1 in show, then the rate it receives."""
    time.sleep(2)
    ue = item_show(LTE)["ue1"]
    mbps = rate(offer)
    story("      %-22s rsrp=%-7s sinr=%-5s cqi=%-3s %5.1f Mbit/s"
          % (what, field(ue, "rsrp"), field(ue, "sinr"), field(ue, "cqi"),
             mbps))
    return num(ue, "sinr"), num(ue, "cqi"), mbps

def back_on(cell):
    """ue1 connected again after its cell restarted: 20 s at most."""
    for _ in range(20):
        out = ssh(PC1, "ping -c 1 -W 1 %s" % ADDR[SRV], check=False)
        if " 0% packet loss" in out:
            return
    sys.exit("ue1 never came back on %s:\n%s"
             % (cell, item_show(LTE).get("ue1", "no line of ue1")))

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- pc1 172.16.0.2

          enb1 x=0                    enb2 x=500

    One phone and its laptop, moved around a cell; iperf3 measures what
    the air carries at each place.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the lte, their lans")
    build(rootfs)
    tools_present(SRV, "iperf3")
    tools_present(PC1, "iperf3")
    r = run("cloonix cli %s add lte %s enbs=2 pdns=1 ues=1" % (NET, LTE), check=False)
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

    step("act 1: enb2 off, ue1 at 100, 1000 and 2000 m of enb1")
    run("cloonix cli %s cnf %s enb2 power=off" % (NET, LTE), check=False)
    story()
    got = {}
    for x in (100, 1000, 2000):
        run("cloonix cli %s cnf %s ue1 x=%d y=0" % (NET, LTE, x), check=False)
        got[x] = radio("%d m" % x)
    if not (got[100][2] > 25 and got[2000][1] < got[100][1] and
            got[2000][2] < 0.8 * got[100][2]):
        failed("act 1: 100 m %s, 2000 m %s: a rate over 25 Mbit/s at "
               "100 m, a lower cqi and rate at 2000 m wanted"
               % (got[100], got[2000]))
    else:
        story()
        story("    The rsrp falls by 37.6 dB a decade of distance, the urban")
        story("    path loss; one cell alone, the sinr is the signal against the")
        story("    noise. Over 22.7 dB the cqi is 15, 64QAM at its top rate:")
        story("    100 and 1000 m give the same rate. At 2000 m the cqi is 11.")

    step("act 2: fading=eva70 at 1000 m")
    run("cloonix cli %s cnf %s ue1 x=1000 fading=eva70" % (NET, LTE), check=False)
    story()
    faded = radio("1000 m, eva70")
    if faded[2] > 0.85 * got[1000][2]:
        failed("act 2: %.1f Mbit/s faded, %.1f without: a lower rate "
               "wanted" % (faded[2], got[1000][2]))
    else:
        story()
        story("    The sinr of show is the one without fading; the cqi the UE")
        story("    reports follows the fades of its 70 Hz of doppler, the")
        story("    transport blocks sent in a fade are lost and sent again.")
        hold()

    step("act 3: a neighbour cell, then a full one")
    run("cloonix cli %s cnf %s ue1 x=200 fading=off" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s enb2 power=on" % (NET, LTE), check=False)
    story()
    calm = radio("200 m, enb2 empty")
    run("cloonix cli %s cnf %s enb2 load=100" % (NET, LTE), check=False)
    full = radio("200 m, enb2 load=100")
    if not (full[0] < calm[0] - 8 and full[2] < 0.6 * calm[2]):
        failed("act 3: %s empty, %s full: a lower sinr and rate wanted"
               % (calm, full))
    else:
        story()
        story("    enb2 sends on the frequency of enb1: empty it sends its")
        story("    reference signals, 5 % of its power; full of the phones of")
        story("    load=100 it sends on every resource block, 13 dB more")
        story("    interference at ue1.")

    step("act 4: 20 MHz, then two layers")
    run("cloonix cli %s cnf %s enb2 load=0 power=off" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s ue1 x=100" % (NET, LTE), check=False)
    run("cloonix cli %s cnf %s enb1 bw=20" % (NET, LTE), check=False)
    back_on("enb1")
    story()
    wide = radio("100 m, bw=20", 100)
    run("cloonix cli %s cnf %s enb1 tm=3" % (NET, LTE), check=False)
    back_on("enb1")
    mimo = radio("100 m, bw=20 tm=3", 200)
    if not (wide[2] > 1.6 * got[100][2] and mimo[2] > 1.6 * wide[2]):
        failed("act 4: %.1f, %.1f then %.1f Mbit/s: twice each time "
               "wanted" % (got[100][2], wide[2], mimo[2]))
    else:
        story()
        story("    A new bw or tm restarts the cell: ue1 finds it lost, connects")
        story("    again. 100 resource blocks instead of 50, the rate twice; two")
        story("    layers over 10 dB of sinr, twice again.")

    story("""
The lte is left in place, enb1 at 20 MHz and two layers. Things to try:

  ue1 driving away from enb1 at 60 km/h, its cqi falling in show:
cloonix cli %s cnf %s ue1 speed=60 heading=0
cloonix cli %s cnf %s show

  the rural path loss, the cell reaching further:
cloonix cli %s cnf %s pathloss=rural

  the transport blocks of the air and their harq transmissions, in the
  webshark of lte1 with the filter lte.ntx > 1:
cloonix cli %s cnf %s sniff=on
""" % (NET, LTE, NET, LTE, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
