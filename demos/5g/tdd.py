#!/usr/bin/env python3
r"""tdd - n78, one channel for both ways in turn: DDDSU, DDDDDDDSUU, DSUUU

    ./tdd.py [net]          the net defaults to nemo

One nr, one cell of 20 MHz moved to the band n78, a data network and one
UE; a server on the data network, a laptop behind the UE::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

The bands n1, n3, n7 and n28 are of FDD: two channels, one down, one up,
each busy all the time. n78, 3.3 to 3.8 GHz, the band of the 5G of the
cities, is of TDD: one channel, the two ways in turn, slot by slot. The
cell gives its pattern in its SIB1, TS 38.331: D slots of downlink, a
special slot S, 10 symbols down, a gap for the turn, 2 up, then the U
slots of uplink, over and over. Each way gets the share of its slots,
and a transmission waits for a slot of its way: the period of the
pattern is in the ping. iperf3 sends UDP faster than the air carries,
down then up, and measures what passes:

  ACT 1  band=n78, tdd=DDDSU by default: a period of 2.5 ms, nearly
         four fifths of the time down, one slot in five up.
  ACT 2  tdd=DDDDDDDSUU: a period of 5 ms, the same shares, the ping
         longer, a U slot coming less often.
  ACT 3  tdd=DSUUU: three U slots in five, the upload multiplied, the
         download about halved.

Image: perf_trixie (iperf3)
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The pattern in the SIB1 of the cell, in the capture of nr1: double-click
  on nr1 once captured, filter

    nrrrc.tdd.slots

  and read the D, S and U of its period in the tree of a SIB1.
"""
import os
import re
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
    NET, erase_net, failed, field, guarded, hold, iperf_idle, item_show,
    median, need_image, pings, run, ssh, step, story, wait_answer)
from ltelib import attached

HISTORY = """\
A channel carries one way at a time, or a second one is needed. The first
networks took two. China Mobile ran its 3G on one from 2009, and LTE wrote
seven fixed patterns for it. 5G lets the operator choose, slot by slot; its
first networks opened in South Korea on 3 April 2019, at 3.5 GHz, this way.

Today: all the networks of a region keep one pattern at the same instant, so
that no mast sends while its neighbour listens.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}
MBITS = re.compile(r"([\d.]+) Mbits/sec")


def settled(pat):
    """gnb1 restarted on its pattern, ue1 registered on it again, a first
    ping: the line of the cell."""
    time.sleep(3)
    attached("nr1", ("ue1",))
    run(f'cloonix cli {NET} ssh pc1 "ping -c 1 -W 4 172.17.0.2"', check=False)
    gnb = item_show("nr1")["gnb1"]
    if field(gnb, "band") != "n78" or field(gnb, "tdd") != pat:
        sys.exit("gnb1 not on n78 with tdd=%s: %s" % (pat, gnb))
    return gnb


def rate(line):
    """The Mbit/s the receiver of an iperf3 of pc1 got."""
    iperf_idle("srv")
    out = ssh("pc1", line, check=False)
    for l in out.splitlines():
        m = MBITS.search(l) if "receiver" in l else None
        if m:
            return float(m.group(1))
    sys.exit("iperf3 of pc1 gave no rate: %s"
             % (out.strip().splitlines() or ["nothing"])[-1])


def measured(pat):
    """The median of five pings of pc1 to srv, then 4 s of UDP down and 4 s
    of UDP up, faster than the air: what pc1 and srv received."""
    loss, rtts = pings("pc1", "srv")
    if not rtts:
        sys.exit("pc1 to srv on %s: no reply" % pat)
    if loss:
        failed("pc1 to srv on %s: %s%% loss" % (pat, loss))
    down = rate("iperf3 -c 172.17.0.2 -u -b 150M -l 1400 -t 4 -R -f m")
    up = rate("iperf3 -c 172.17.0.2 -u -b 40M -l 1400 -t 4 -f m")
    story("      %-11s ping %5.1f ms   down %5.1f Mbit/s   up %5.1f Mbit/s"
          % (pat, median(rtts), down, up))
    story()
    return median(rtts), down, up


def main():
    step("checking the net and the image")
    need_image("perf_trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1 172.16.0.2

    One cell on n78, one phone; the slots of the channel shared between
    the two ways, three patterns in turn.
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
cloonix cli {NET} add cnt srv eth=1 perf_trixie
cloonix cli {NET} add cnt pc1 eth=1 perf_trixie
cloonix cli {NET} plug srv eth0 lan_dn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} ssh srv "iperf3 -s -D"
cloonix cli {NET} add nr nr1 gnbs=1 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
""")
    attached("nr1", ("ue1",))

    step("act 1: band n78, DDDSU, a period of 2.5 ms")
    run(f"cloonix cli {NET} cnf nr1 gnb1 band=n78")
    gnb = settled("DDDSU")
    story()
    story("      gnb1 band=%s arfcn=%s tdd=%s"
          % (field(gnb, "band"), field(gnb, "arfcn"), field(gnb, "tdd")))
    story()
    p1, d1, u1 = measured("DDDSU")
    story("    Three slots down, the special one mostly down, one slot up:")
    story("    the download takes nearly four fifths of the time.")
    hold()

    step("act 2: DDDDDDDSUU, a period of 5 ms")
    run(f"cloonix cli {NET} cnf nr1 gnb1 tdd=DDDDDDDSUU")
    settled("DDDDDDDSUU")
    p2, d2, u2 = measured("DDDDDDDSUU")
    story("    The same shares: %.1f Mbit/s down and %.1f up, against %.1f"
          % (d2, u2, d1))
    story("    and %.1f. The ping %.1f ms against %.1f: a packet up waits for"
          % (u1, p2, p1))
    story("    a U slot, twice as far apart.")
    if not 0.7 * d1 < d2 < 1.4 * d1:
        failed("DDDDDDDSUU: %.1f Mbit/s down, about the %.1f of DDDSU "
               "wanted" % (d2, d1))
    hold()

    step("act 3: DSUUU, three slots up in five")
    run(f"cloonix cli {NET} cnf nr1 gnb1 tdd=DSUUU")
    settled("DSUUU")
    p3, d3, u3 = measured("DSUUU")
    story("    The time goes where the slots go: %.1f Mbit/s up against %.1f,"
          % (u3, u1))
    story("    %.1f down against %.1f; the ping %.1f ms, the period of act 1."
          % (d3, d1, p3))
    if u3 < 1.5 * u1 or d3 > 0.75 * d1:
        failed("DSUUU: %.1f Mbit/s up, more than 1.5 times the %.1f of "
               "DDDSU wanted; %.1f down, under 0.75 times its %.1f wanted"
               % (u3, u1, d3, d1))

    story(f"""
The nr is left in place. Things to try:

  the pattern in the SIB1, then nrrrc.tdd.slots in the webshark of nr1:
cloonix cli {NET} cnf nr1 sniff=on

  a period of 3 ms, which TS 38.213 has not, refused:
cloonix cli {NET} cnf nr1 gnb1 tdd=DDDSUU

  back to fdd, the pattern kept for n78:
cloonix cli {NET} cnf nr1 gnb1 band=n7
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "nr1"])
