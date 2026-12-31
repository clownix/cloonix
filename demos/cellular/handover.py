#!/usr/bin/env python3
r"""handover - a car between two cells: a handover, a late one, none.

    ./handover.py [net]            the net defaults to nemo

One lte, two cells 500 m apart, a PDN and one UE in a car; a server on
the PDN, the laptop of the car behind the UE, pinging the server five
times a second::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- car 172.16.0.2

                 enb1 x=0                    enb2 x=500
                   |------------- ue1 ------------>|
                               120 km/h

A connected UE measures the RSRP of every cell every 40 ms. When a
neighbour is a3= dB better than its cell for ttt= ms, event A3, it sends
a measurement report; its cell asks the neighbour over X2, sends it the
handover command and forwards the packets it holds; the UE takes the
new cell with a dedicated preamble, the core switches its tunnel:

  ACT 1  the car leaves x=100 toward enb2 at 120 km/h, a3=3 ttt=480: the
         handover at about 290 m, where enb2 is 3 dB better, no ping
         lost.
  ACT 2  back toward enb1 with a3=6 ttt=1280: the handover at about
         150 m, the sinr of the old cell near 0 dB when it comes, no
         ping lost.
  ACT 3  toward enb2 again with ho=off: the sinr of enb1 under -8 dB
         near 430 m, the radio link fails, the UE connects to enb2 from
         idle, pings lost for a second and more.

Image: trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The echo requests of the car on the lan of the PDN, a gap in their
  sequence when the radio link fails, none across a handover:

    cloonix cli nemo cnf srv eth0 sniff=on
    cloonix cli nemo sniff srv eth0 --dump icmp

  The handover on the air and on X2: the measurement report, the
  request and its acknowledge, the command, the preamble of the car on
  enb2, the path switch; in the webshark of lte1, filter ltes1:

    cloonix cli nemo cnf lte1 sniff=on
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
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, item_show, num, place, run, ssh, step, story)
from ltelib import Pinger, attached, events, now_of, wait_event

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
The network of cells of 1947 already passed a call from cell to cell as the
car moved. In GSM a controller decided. LTE has none: the cell decides, on the
report of the phone, and speaks to the next cell over X2.

Today: the offset and the time of this report are the first settings an
operator tunes along a motorway. A handover stops the packets for some tens of
milliseconds, a lost link for a second and more.
"""

SRV, CAR = "srv", "car"
ALL = (SRV, CAR)
LTE = "lte1"
LAN_PDN, LAN_1 = "lan_pdn", "lan_ue1"
WIRING = {
    SRV: [(0, LAN_PDN, "172.17.0.2/24")],
    CAR: [(0, LAN_1, "172.16.0.2/24")],
}
GATEWAY = {CAR: "172.16.0.1"}
ADDR = {SRV: "172.17.0.2", CAR: "172.16.0.2"}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1))

LAYOUT = {
    SRV: (-320, 0),
    LAN_PDN: (-160, 0),
    LTE: (0, 0),
    LAN_1: (160, 0),
    CAR: (320, 0),
}

ETHS = {
    (SRV, "eth0"): 90,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 90,
    (CAR, "eth0"): 270,
}

def drive(heading, kind, cell, timeout):
    """The car at 120 km/h, pinging, until the event of that kind on that
    cell: the event, the line of ue1 then, the pings lost."""
    after = now_of(LTE)
    pinger = Pinger(CAR, ADDR[SRV], int(timeout * 5))
    run("cloonix cli %s cnf %s ue1 speed=120 heading=%d" % (NET, LTE, heading), check=False)
    ev = wait_event(LTE, kind, "ue1", after, timeout)
    ue = item_show(LTE)["ue1"]
    run("cloonix cli %s cnf %s ue1 speed=0" % (NET, LTE), check=False)
    lost = pinger.lost()
    story()
    events(LTE, after)
    story("      ue1 at x=%s on cell %s, %d of %d pings lost"
          % (field(ue, "x"), field(ue, "cell"), lost, pinger.count))
    story()
    if ev is None or field(ue, "cell") != cell:
        failed("no %s of ue1 on enb%s in %d s:\n%s"
               % (kind, cell, timeout, ue))
    return num(ue, "x"), lost

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- car 172.16.0.2

          enb1 x=0                    enb2 x=500
            |------------- ue1 ------------>|

    A car between two cells, its laptop pinging a server.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the lte, their lans")
    build(rootfs)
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
    run("cloonix cli %s cnf %s ue1 x=100 y=0" % (NET, LTE), check=False)
    ssh(CAR, "ping -c 2 -W 2 %s" % ADDR[SRV], check=False)

    step("act 1: toward enb2, a3=3 ttt=480")
    x, lost = drive(0, "handover", "2", 20)
    if not (230 <= x <= 360 and lost <= 1):
        failed("act 1: the handover at x=%.0f with %d lost, 230 to 360 m "
               "and 1 lost at most wanted" % (x, lost))
    else:
        story("    enb2 3 dB better than enb1 for 480 ms: the report, X2, the")
        story("    command, the preamble on enb2, the path switch. The packets")
        story("    enb1 held went to enb2 over X2.")

    step("act 2: back toward enb1, a3=6 ttt=1280")
    run("cloonix cli %s cnf %s a3=6 ttt=1280" % (NET, LTE), check=False)
    x, lost = drive(180, "handover", "1", 20)
    if not (100 <= x <= 200 and lost <= 1):
        failed("act 2: the handover at x=%.0f with %d lost, 100 to 200 m "
               "and 1 lost at most wanted" % (x, lost))
    else:
        story("    6 dB for 1.28 s: the report comes some 60 m later than with")
        story("    a3=3 ttt=480, the sinr of enb2 near 0 dB when the command")
        story("    leaves; it still gets through, in QPSK.")

    step("act 3: toward enb2, ho=off")
    run("cloonix cli %s cnf %s ho=off" % (NET, LTE), check=False)
    x, lost = drive(0, "service", "2", 25)
    if lost < 3:
        failed("act 3: %d pings lost across a radio link failure, 3 at "
               "least wanted" % lost)
    else:
        story("    No report is acted on: the sinr of enb1 falls under -8 dB,")
        story("    for 200 ms then 1 s, the radio link fails; the UE camps on")
        story("    enb2, connects, and its service request takes the packets")
        story("    up again.")

    story("""
The lte is left in place, ho=off. Things to try:

  the handovers on again, the car going round on a path of a file
  car.txt, "0 0 50", "30 1000 50", "60 0 50", "loop" one a line:
cloonix cli %s cnf %s ho=on a3=3 ttt=480
cloonix cli %s cnf %s ue1 path=car.txt

  the events of the UE, each handover with its cells:
cloonix cli %s cnf %s show events

  the X2 messages and the path switch in the webshark of lte1:
cloonix cli %s cnf %s sniff=on
""" % (NET, LTE, NET, LTE, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
