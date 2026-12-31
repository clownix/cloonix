#!/usr/bin/env python3
r"""beams - the SSB beams of a cell: a phone at the edge, a car passing by

    ./beams.py [net]          the net defaults to nemo

One nr, two cells of n78 500 m apart, the second busy with the phones of
other users, a data network and one UE at the edge of the first cell; a
server on the data network, a laptop behind the UE::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

         gnb1 x=0              ue1 x=220 y=30             gnb2 x=500 load=80

A cell of one beam sends all round, the same power every way. A cell of
beams sweeps its SSB, the block of its synchronisation, in turn on each
of its beams, TS 38.213 4.1; the UE reports the best one, and the cell
sends to it on that beam only: on 8 beams up to 9 dB more where the
phone is, the interference of the busy neighbour unchanged:

  ACT 1  beams=1 on both cells: ue1 at the edge, gnb2 sending to others
         80% of the time; a SINR of about 5 dB, a few Mbit/s down.
  ACT 2  beams=8 on both cells, the most n78 has: ue1 on its best beam,
         the SINR about 8 dB higher, the download multiplied.
  ACT 3  ue1 in a car passing gnb1 at 108 km/h, 150 m from it: its beam
         follows it, a switch reported every few seconds, no ping lost.

Image: perf_trixie (iperf3)
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The beam reports of ue1 on its PUCCH, and the beam of each transport
  block; double-click on nr1 once captured, filter

    nr.pucch == 4 || nr.beam

    cloonix cli nemo cnf nr1 sniff=on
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
    need_image, num, run, ssh, step, story, wait_answer)
from ltelib import Pinger, attached

HISTORY = """\
Karl Ferdinand Braun sent waves one way with three antennas in 1905. Thomas
Marzetta of Bell Labs showed in 2010 that a mast of many antennas can serve
many phones at once, each on its beam. In 5G even the signals that find the
cell are sent on beams, and the phone tells the strongest.

Today: the masts at 3.5 GHz have 32 or 64 transmitters; a phone at the edge of
a cell gains the most.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}
MBITS = re.compile(r"([\d.]+) Mbits/sec")


def rate():
    """The Mbit/s pc1 received of 4 s of UDP of srv, faster than the
    air."""
    iperf_idle("srv")
    out = ssh("pc1", "iperf3 -c 172.17.0.2 -u -b 80M -l 1400 -t 4 -R -f m",
              check=False)
    for l in out.splitlines():
        m = MBITS.search(l) if "receiver" in l else None
        if m:
            return float(m.group(1))
    sys.exit("iperf3 of pc1 gave no rate: %s"
             % (out.strip().splitlines() or ["nothing"])[-1])


def measured(what):
    """The line of ue1, then the download of pc1."""
    time.sleep(3)
    attached("nr1", ("ue1",))
    run(f'cloonix cli {NET} ssh pc1 "ping -c 2 -W 4 172.17.0.2"', check=False)
    ue = item_show("nr1")["ue1"]
    down = rate()
    story()
    story("      %-8s cell=%s rsrp=%s sinr=%s beam=%s   down %5.1f Mbit/s"
          % (what, field(ue, "cell"), field(ue, "rsrp"), field(ue, "sinr"),
             field(ue, "beam"), down))
    story()
    if field(ue, "cell") != "1":
        failed("ue1 not on gnb1 at the edge: %s" % ue)
    return num(ue, "sinr"), down, ue


def main():
    step("checking the net and the image")
    need_image("perf_trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1 172.16.0.2

    Two cells, a phone at the edge of the first, beside the busy second;
    the first cell sends all round, then on beams.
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
cloonix cli {NET} add nr nr1 gnbs=2 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
cloonix cli {NET} cnf nr1 gnb1 band=n78
cloonix cli {NET} cnf nr1 gnb2 band=n78 load=80
cloonix cli {NET} cnf nr1 ue1 x=220 y=30
""")

    step("act 1: one beam, the cell sending all round")
    s1, d1, _ue = measured("beams=1")
    story("    ue1 hears gnb1 at 220 m, and gnb2, busy with other phones,")
    story("    at 280 m: its SINR is the signal of gnb1 over the noise and")
    story("    that interference.")
    hold()

    step("act 2: eight beams, the phone on its best")
    run(f"""
cloonix cli {NET} cnf nr1 gnb1 beams=8
cloonix cli {NET} cnf nr1 gnb2 beams=8
""")
    s2, d2, ue = measured("beams=8")
    story("    gnb1 sweeps its SSB on 8 beams of 45 degrees; ue1 reports beam")
    story("    %s, and its data come on it: the SINR from %.1f to %.1f dB,"
          % (field(ue, "beam"), s1, s2))
    story("    the download from %.1f to %.1f Mbit/s. The beams of gnb2 point"
          % (d1, d2))
    story("    to its own phones: its interference stays what it was.")
    if field(ue, "beam") == "?" or s2 < s1 + 4 or d2 < 1.8 * d1:
        failed("beams=8: beam=%s, a SINR of %.1f dB against %.1f, 4 dB "
               "more wanted, %.1f Mbit/s against %.1f, 1.8 times wanted"
               % (field(ue, "beam"), s2, s1, d2, d1))
    hold()

    step("act 3: a car passing gnb1, its beam following it")
    run(f"cloonix cli {NET} cnf nr1 ue1 x=-300 y=150 speed=108 heading=0")
    pinger = Pinger("pc1", ADDR["srv"], 75)
    lost = pinger.lost()
    run(f"cloonix cli {NET} cnf nr1 ue1 speed=0")
    ue = item_show("nr1")["ue1"]
    story()
    story("      ue1 x=%s beam=%s beam_switches=%s, %d pings of 75 lost"
          % (field(ue, "x"), field(ue, "beam"), field(ue, "beam_switches"),
             lost))
    story()
    story("    From x=-300 to about x=150, 150 m off the mast: its direction")
    story("    seen from gnb1 turns by a hundred degrees, the car crosses")
    story("    beams; every 20 ms it measures them, and the cell moves its")
    story("    data to the beam it reports, with no new connection.")
    if lost or num(ue, "beam_switches") < 2:
        failed("the car past gnb1: %d pings lost, none wanted, %s beam "
               "switches, 2 at least wanted" % (lost,
                                                field(ue, "beam_switches")))

    story(f"""
The nr is left in place. Things to try:

  the beam reports on the PUCCH and the beam of each block, then
  nr.pucch == 4 || nr.beam in the webshark of nr1:
cloonix cli {NET} cnf nr1 sniff=on

  4 beams, the most below 3 GHz, refused on n78 above 8:
cloonix cli {NET} cnf nr1 gnb1 beams=4
cloonix cli {NET} cnf nr1 gnb1 beams=16

  a sector of 120 degrees, its 8 beams three times narrower:
cloonix cli {NET} cnf nr1 gnb1 az=0
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "nr1"])
