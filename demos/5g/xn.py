#!/usr/bin/env python3
r"""xn - a car between two cells of 5G: the handover over Xn, then at 26 GHz

    ./xn.py [net]          the net defaults to nemo

One nr, two cells of n78 500 m apart, a data network and one UE in a
car; a server on the data network, the laptop of the car behind the UE,
pinging the server five times a second::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- car 172.16.0.2

                 gnb1 x=0                    gnb2 x=500
                   |------------- ue1 ------------>|
                               120 km/h

A connected UE measures the cells around; when a neighbour is better by
a3= dB for ttt= ms it reports it, its cell asks that neighbour over Xn,
the interface between the cells of 5G, sends the UE the command, and
forwards over Xn the packets it holds; the target cell asks the AMF to
switch the path of the session to it:

  ACT 1  the car leaves x=100 toward gnb2 at 120 km/h, the air and the
         core captured: one handover, no ping lost, its messages of Xn
         and of NGAP read in the capture, in their order.
  ACT 2  scs=120, both cells on n258 with 64 beams, the street canyon
         of TR 38.901: the car back toward gnb1, the handover between
         two cells of millimetre waves, the car on a beam of gnb1, no
         ping lost.

Image: trixie
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The handover in the capture of nr1: the request and its acknowledge
  of Xn, the status of the sequence numbers, the packets forwarded, the
  path switch; double-click on nr1 once captured, filter

    nrng

    cloonix cli nemo cnf nr1 sniff=on
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the lte and the nr
# part in demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, item_show, need_image,
    num, run, step, story, wait_answer)
from ltelib import Pinger, air_records, attached, events, now_of

HISTORY = """\
In LTE the cells hand a phone over between themselves, by X2, and tell the
core after. 5G kept this and named the link Xn. In 2020 it added an order
given in advance, which the phone carries out when it must.

Today: a phone in a train changes its cell every few tens of seconds; between
cells with no Xn the core passes the messages.
"""

ADDR = {"srv": "172.17.0.2", "car": "172.16.0.2"}

# the messages of the core in a record of kind 5, by its first byte
NG = {10: "PathSwitchRequest", 11: "PathSwitchRequestAcknowledge",
      12: "HandoverRequest", 13: "HandoverRequestAcknowledge",
      14: "SNStatusTransfer", 15: "UEContextRelease", 16: "Data forwarding"}


def drive(heading, count):
    """ue1 at 120 km/h toward heading while the car pings srv count
    times, five a second: the pings lost."""
    run(f"cloonix cli {NET} cnf nr1 ue1 speed=120 heading={heading}")
    pinger = Pinger("car", ADDR["srv"], count)
    lost = pinger.lost()
    run(f"cloonix cli {NET} cnf nr1 ue1 speed=0")
    return lost


def handover_messages(records):
    """The messages of Xn and of the path switch in the records of the
    air of nr1: (ms after the first, the cell of the record, its peer,
    the name), the forwarded packets counted on one line."""
    got, fwd = [], 0
    for r in records:
        if len(r) > 32 and r[0] == 0x4E and r[2] == 5 and r[32] in NG:
            ms = int.from_bytes(r[28:32], "big") / (1 << ((r[3] >> 4) & 7))
            if r[32] == 16:
                fwd += 1
                if fwd > 1:
                    continue
            got.append((ms, r[4], int.from_bytes(r[24:28], "big"),
                        NG[r[32]]))
    t0 = got[0][0] if got else 0
    return [(ms - t0, c, p, n) for ms, c, p, n in got], fwd


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- car 172.16.0.2

    Two cells, a car driving from one to the other and back.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-320 y=0
cloonix cli {NET} cnf lan_dn x=-160 y=0
cloonix cli {NET} cnf nr1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=0
cloonix cli {NET} cnf car x=320 y=0
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf nr1 dn1 angle=270
cloonix cli {NET} cnf nr1 ue1 angle=90
cloonix cli {NET} cnf car eth0 angle=270
""")

    step("two containers, the nr, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt car eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_dn
cloonix cli {NET} plug car eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("car")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh car "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh car "ip route add default via 172.16.0.1"
cloonix cli {NET} add nr nr1 gnbs=2 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
cloonix cli {NET} cnf nr1 gnb1 band=n78
cloonix cli {NET} cnf nr1 gnb2 band=n78
cloonix cli {NET} cnf nr1 ue1 x=100 y=0
""")
    time.sleep(3)
    attached("nr1", ("ue1",))

    step("act 1: toward gnb2 at 120 km/h, the handover over Xn")
    run(f"cloonix cli {NET} cnf nr1 sniff=on")
    after = now_of("nr1")
    lost = []
    records = air_records("nr1", lambda: lost.append(drive(0, 50)), 1)
    run(f"cloonix cli {NET} cnf nr1 sniff=off")
    state = item_show("nr1")
    ue = state["ue1"]
    story()
    events("nr1", after)
    story()
    msgs, fwd = handover_messages(records)
    for ms, c, p, name in msgs:
        who = "gnb%d to gnb%d" % (c, p) if p else "gnb%d and the AMF" % c
        extra = ", %d packets" % fwd if name == "Data forwarding" else ""
        story("      %7.1f ms  %-28s %s%s" % (ms, name, who, extra))
    story()
    story("      ue1 cell=%s ho=%s x=%s, gnb2 ho_in=%s, %d pings of 50 lost"
          % (field(ue, "cell"), field(ue, "ho"), field(ue, "x"),
             field(state["gnb2"], "ho_in"), lost[0]))
    story()
    story("    gnb1 asks gnb2 for ue1 over Xn, gnb2 accepts and gives it a")
    story("    preamble of its own; gnb1 sends ue1 the command, then the")
    story("    counts of its PDCP and the packets it still held; ue1 is on")
    story("    gnb2 in one random access, and gnb2 asks the AMF to move the")
    story("    tunnel of its session: the path switch.")
    names = [n for _ms, _c, _p, n in msgs]
    want = ["HandoverRequest", "HandoverRequestAcknowledge",
            "SNStatusTransfer", "PathSwitchRequest",
            "PathSwitchRequestAcknowledge", "UEContextRelease"]
    if field(ue, "cell") != "2" or lost[0] or \
       [n for n in names if n in want] != want:
        failed("toward gnb2: cell=%s, 2 wanted, %d pings lost, none "
               "wanted, the messages %s, %s wanted"
               % (field(ue, "cell"), lost[0], names, want))
    hold()

    step("act 2: n258 at 120 kHz, the car back toward gnb1")
    ho = num(ue, "ho")
    run(f"""
cloonix cli {NET} cnf nr1 pathloss=umi
cloonix cli {NET} cnf nr1 scs=120
""")
    time.sleep(3)
    attached("nr1", ("ue1",))
    state = item_show("nr1")
    story()
    story("      gnb1 band=%s beams=%s, gnb2 band=%s beams=%s"
          % (field(state["gnb1"], "band"), field(state["gnb1"], "beams"),
             field(state["gnb2"], "band"), field(state["gnb2"], "beams")))
    lost = drive(180, 50)
    ue = item_show("nr1")["ue1"]
    story("      ue1 cell=%s ho=%s x=%s beam=%s, %d pings of 50 lost"
          % (field(ue, "cell"), field(ue, "ho"), field(ue, "x"),
             field(ue, "beam"), lost))
    story()
    story("    The same steps between two cells of 26 GHz: ue1 measures the")
    story("    best beam of each, and on gnb1 takes the beam it reported.")
    if field(ue, "cell") != "1" or num(ue, "ho") <= ho or lost or \
       field(ue, "beam") == "?":
        failed("back toward gnb1 on n258: cell=%s ho=%s beam=%s, cell 1, "
               "a handover more and a beam wanted, %d pings lost, none "
               "wanted" % (field(ue, "cell"), field(ue, "ho"),
                           field(ue, "beam"), lost))

    story(f"""
The nr is left in place on n258. Things to try:

  the handover in the webshark of nr1, filter nrng:
cloonix cli {NET} cnf nr1 sniff=on
cloonix cli {NET} cnf nr1 ue1 speed=120 heading=0

  a handover later, a3=6 and a time to trigger of 1280 ms:
cloonix cli {NET} cnf nr1 a3=6 ttt=1280

  the events of ue1, each handover:
cloonix cli {NET} cnf nr1 show events
""")

if __name__ == "__main__":
    guarded(main, ["srv", "car", "nr1"])
