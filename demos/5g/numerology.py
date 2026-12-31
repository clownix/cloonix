#!/usr/bin/env python3
r"""numerology - a ping at 30 kHz, at 15 kHz, then on 40 MHz: the slot

    ./numerology.py [net]          the net defaults to nemo

One nr, one cell of 20 MHz in the band n7, a data network and one UE; a
server on the data network, a laptop behind the UE::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

LTE has one spacing of its subcarriers, 15 kHz, and one time unit, the
TTI of 1 ms. 5G NR has a family of them, the numerology mu of TS 38.211:
15 kHz times 2 to the mu between the subcarriers, a slot of 14 symbols
lasting 1 ms divided by 2 to the mu. A grant, a transport block, its HARQ
feedback, each takes a slot or a few: at 30 kHz they all go twice as
fast as at 15 kHz, and a ping about a third faster, the lans and the
core keeping their own time. The price is in the width: twice
as wide, a resource block holds twice the spectrum, half as many fit in
a channel:

  ACT 1  scs=30, the default: 51 resource blocks in 20 MHz, slots of
         0.5 ms; pc1 pings srv, about 13 ms.
  ACT 2  scs=15, the numerology of LTE: 106 resource blocks in the same
         20 MHz, slots of 1 ms; the ping about 21 ms.
  ACT 3  scs=30 again on 40 MHz: the 106 resource blocks back, twice as
         wide, and the ping of 30 kHz.

Image: trixie
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The slot of every transport block, in the header of each record of the
  capture of nr1: double-click on nr1 once captured, filter

    nr.mu == 0

  for the blocks of 15 kHz, nr.mu == 1 for those of 30 kHz.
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
    NET, erase_net, failed, field, guarded, hold, item_show, median,
    need_image, pings, run, step, story, wait_answer)
from ltelib import attached

HISTORY = """\
LTE, in 2008, had one spacing of its subcarriers, 15 kHz, and one unit of
time, 1 ms. 5G, in 2018, made the spacing a choice, 15, 30, 60 or 120 kHz, and
its slot is shorter by as much.

Today: the mid band runs at 30 kHz, slots of 0.5 ms; the millimetre waves at
120 kHz, 0.125 ms; the low bands at 15 kHz, as LTE.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}


def settled(scs):
    """The cell on its new spacing, ue1 registered on it again, a first
    ping: the line of the cell."""
    time.sleep(3)
    attached("nr1", ("ue1",))
    run(f'cloonix cli {NET} ssh pc1 "ping -c 1 -W 4 172.17.0.2"', check=False)
    state = item_show("nr1")
    if field(state["nr"], "scs") != str(scs):
        sys.exit("nr1 not at scs=%d: %s" % (scs, state["nr"]))
    return state["gnb1"]


def timed(low, high, what):
    """Five pings of pc1 to srv, none lost, their median between low and
    high ms."""
    loss, rtts = pings("pc1", "srv")
    med = median(rtts)
    if med is None:
        sys.exit("pc1 to srv, %s: no reply" % what)
    if loss or not low <= med <= high:
        failed("pc1 to srv, %s: %s%% loss, median %s ms, %d to %d wanted"
               % (what, loss, med, low, high))
    story("      pc1 to srv, %s: median %.1f ms" % (what, med))
    story()
    return med


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1 172.16.0.2

    One cell, one phone, the spacing of the subcarriers changed under them.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-320 y=0
cloonix cli {NET} cnf lan_dn x=-160 y=0
cloonix cli {NET} cnf nr1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=0
cloonix cli {NET} cnf pc1 x=320 y=0
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf nr1 dn1 angle=270
cloonix cli {NET} cnf nr1 ue1 angle=90
cloonix cli {NET} cnf pc1 eth0 angle=270
""")

    step("two containers, the nr, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_dn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} add nr nr1 gnbs=1 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
""")
    attached("nr1", ("ue1",))

    step("act 1: 30 kHz, slots of half a millisecond")
    gnb = settled(30)
    story()
    story("      gnb1 bw=%s MHz prb=%s at 30 kHz"
          % (field(gnb, "bw"), field(gnb, "prb")))
    story()
    m30 = timed(5, 40, "at 30 kHz")
    if field(gnb, "prb") != "51":
        failed("gnb1 of 20 MHz at 30 kHz: %s resource blocks, 51 wanted"
               % field(gnb, "prb"))
    else:
        story("    Every step of the ping is counted in slots: the scheduling")
        story("    request, the grant, the transport block, its HARQ")
        story("    acknowledgement; a slot is 0.5 ms here.")
        hold()

    step("act 2: 15 kHz, slots of one millisecond, as in LTE")
    run(f"cloonix cli {NET} cnf nr1 scs=15")
    gnb = settled(15)
    story()
    story("      gnb1 bw=%s MHz prb=%s at 15 kHz"
          % (field(gnb, "bw"), field(gnb, "prb")))
    story()
    m15 = timed(10, 80, "at 15 kHz")
    story("    The same steps, each slot of 1 ms: the round trip grows by")
    story("    as much, %.1f ms against %.1f. Twice as many resource blocks" %
          (m15, m30))
    story("    in the 20 MHz, each half as wide: the same spectrum.")
    if field(gnb, "prb") != "106" or m15 <= m30:
        failed("at 15 kHz: %s resource blocks, 106 wanted, a ping of %.1f "
               "ms, longer than the %.1f of 30 kHz wanted"
               % (field(gnb, "prb"), m15, m30))
    hold()

    step("act 3: 30 kHz again, on 40 MHz")
    run(f"""
cloonix cli {NET} cnf nr1 scs=30
cloonix cli {NET} cnf nr1 gnb1 bw=40
""")
    gnb = settled(30)
    story()
    story("      gnb1 bw=%s MHz prb=%s at 30 kHz"
          % (field(gnb, "bw"), field(gnb, "prb")))
    story()
    m = timed(5, 40, "at 30 kHz on 40 MHz")
    if field(gnb, "prb") != "106" or m >= m15:
        failed("at 30 kHz on 40 MHz: %s resource blocks, 106 wanted, a "
               "ping of %.1f ms, shorter than the %.1f of 15 kHz wanted"
               % (field(gnb, "prb"), m, m15))
    else:
        story("    The 106 resource blocks of 15 kHz back, in a channel twice")
        story("    as wide, and the slots of 0.5 ms: the 5G of the mid band.")

    story(f"""
The nr is left in place. Things to try:

  the slots in the capture, then nr.mu == 1 in the webshark of nr1:
cloonix cli {NET} cnf nr1 sniff=on

  a width that does not exist at 15 kHz, refused:
cloonix cli {NET} cnf nr1 scs=15
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "nr1"])
