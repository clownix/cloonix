#!/usr/bin/env python3
r"""mmwave - n258 at 26 GHz: a wide channel, short slots, stopped by a wall

    ./mmwave.py [net]          the net defaults to nemo

One nr, one small cell in a street, the path loss of the street canyon of
TR 38.901 (UMi, a mast at 10 m), a data network and one UE 150 m from the
mast; a server on the data network, a laptop behind the UE::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

FR2, the millimetre waves of 5G, are ten times higher than n78: a free
path loses 17 dB more at 26 GHz than at 3.5, and a wall far more; the
cells make up the street with 64 beams, and get channels of hundreds of
MHz and subcarriers 120 kHz apart, slots of 0.125 ms:

  ACT 1  n78, 50 MHz at 30 kHz: the ping and the download of the mid
         band.
  ACT 2  scs=120: the cell moves to n258, 100 MHz, 64 beams, DDDSU of
         0.625 ms: the ping shorter, the download multiplied.
  ACT 3  ue1 indoors: behind glass, indoor=low, n258 loses some 20 dB;
         behind concrete, indoor=high, the link is gone. scs=30, back
         on n78: the same phone indoors served again.

Image: perf_trixie (iperf3)
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The transport blocks of slots of 0.125 ms, numerology 3; double-click
  on nr1 once captured, filter

    nr.mu == 3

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
    median, need_image, pings, run, ssh, step, story, wait_answer)
from ltelib import attached

HISTORY = """\
Jagadish Chandra Bose made waves of a few millimetres in Calcutta in the
1890s. For a century they served radars and links between masts, since rain
and walls stop them. Theodore Rappaport measured them in the streets of New
York in 2012 and wrote that a cellular network would work. Verizon opened one
on 3 April 2019.

Today: they carry the crowds of stadiums and stations; a phone that goes
indoors returns to the mid band.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}
MBITS = re.compile(r"([\d.]+) Mbits/sec")


def rate(offered):
    """The Mbit/s pc1 received of 4 s of UDP of srv at offered Mbit/s,
    more than the air carries."""
    iperf_idle("srv")
    out = ssh("pc1", "iperf3 -c 172.17.0.2 -u -b %dM -l 1400 -t 4 -R -f m"
              % offered, check=False)
    for l in out.splitlines():
        m = MBITS.search(l) if "receiver" in l else None
        if m:
            return float(m.group(1))
    sys.exit("iperf3 of pc1 gave no rate: %s"
             % (out.strip().splitlines() or ["nothing"])[-1])


def measured(what, offered):
    """ue1 registered again, five pings of pc1 to srv, then its download:
    the median round trip, the rate, the line of the cell, that of ue1."""
    time.sleep(3)
    attached("nr1", ("ue1",))
    run(f'cloonix cli {NET} ssh pc1 "ping -c 2 -W 4 172.17.0.2"', check=False)
    loss, rtts = pings("pc1", "srv")
    if not rtts:
        sys.exit("pc1 to srv, %s: no reply" % what)
    if loss:
        failed("pc1 to srv, %s: %s%% loss" % (what, loss))
    down = rate(offered)
    state = item_show("nr1")
    gnb, ue = state["gnb1"], state["ue1"]
    story("      %-16s ping %5.1f ms   down %6.1f Mbit/s   rsrp=%s sinr=%s"
          % (what, median(rtts), down, field(ue, "rsrp"), field(ue, "sinr")))
    story()
    return median(rtts), down, gnb, ue


def main():
    step("checking the net and the image")
    need_image("perf_trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1 172.16.0.2

    One small cell in a street, one phone 150 m away; the cell moved from
    the mid band to the millimetre waves.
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
cloonix cli {NET} cnf nr1 pathloss=umi
cloonix cli {NET} cnf nr1 gnb1 band=n78 bw=50
cloonix cli {NET} cnf nr1 ue1 x=150 y=0
""")

    step("act 1: n78, 50 MHz at 30 kHz")
    p1, d1, gnb, _ue = measured("n78 50 MHz", 200)
    story("    The mid band: %s resource blocks of 360 kHz, slots of 0.5 ms,"
          % field(gnb, "prb"))
    story("    DDDSU every 2.5 ms.")
    hold()

    step("act 2: scs=120, the cell on n258")
    run(f"cloonix cli {NET} cnf nr1 scs=120")
    p2, d2, gnb, ue = measured("n258 100 MHz", 700)
    story("      gnb1 band=%s arfcn=%s bw=%s prb=%s beams=%s tdd=%s"
          % (field(gnb, "band"), field(gnb, "arfcn"), field(gnb, "bw"),
             field(gnb, "prb"), field(gnb, "beams"), field(gnb, "tdd")))
    story()
    story("    %s resource blocks of 1.44 MHz: twice the width, and slots of"
          % field(gnb, "prb"))
    story("    0.125 ms. The 17 dB more of the street at 26 GHz are paid by")
    story("    64 beams, ue1 on beam %s: the download %.1f Mbit/s against"
          % (field(ue, "beam"), d2))
    story("    %.1f, the ping %.1f ms against %.1f." % (d1, p2, p1))
    if field(gnb, "band") != "n258" or field(gnb, "beams") != "64" or \
       p2 >= p1 or d2 < 1.5 * d1:
        failed("scs=120: gnb1 band=%s beams=%s, n258 and 64 wanted; a "
               "ping of %.1f ms, under the %.1f of n78 wanted; %.1f Mbit/s, "
               "1.5 times the %.1f of n78 wanted"
               % (field(gnb, "band"), field(gnb, "beams"), p2, p1, d2, d1))
    hold()

    step("act 3: the phone indoors, behind glass, then behind concrete")
    run(f"cloonix cli {NET} cnf nr1 ue1 indoor=low")
    _p, d3, _gnb, ue = measured("n258 indoor=low", 700)
    story("    Behind glass the waves of 26 GHz lose some 20 dB: rsrp=%s,"
          % field(ue, "rsrp"))
    story("    the download %.1f Mbit/s against %.1f outdoors." % (d3, d2))
    if d3 >= 0.9 * d2:
        failed("indoor=low on n258: %.1f Mbit/s, under 0.9 times the %.1f "
               "of the street wanted" % (d3, d2))
    run(f"cloonix cli {NET} cnf nr1 ue1 indoor=high")
    time.sleep(5)
    loss, _rtts = pings("pc1", "srv", count=3)
    ue = item_show("nr1")["ue1"]
    story("      ue1 %s rsrp=%s" % (ue.split()[2], field(ue, "rsrp")))
    story()
    story("    Behind concrete and coated glass, TR 38.901 counts some 40 dB")
    story("    at 26 GHz: ue1 cannot hold the cell, nothing passes.")
    if loss != 100:
        failed("indoor=high on n258: %d%% of pings lost, all wanted" % loss)
    run(f"cloonix cli {NET} cnf nr1 scs=30")
    _p, d4, gnb, _ue = measured("n78 indoor=high", 200)
    story("    scs=30 takes the cell back to %s at %s MHz: the same wall costs"
          % (field(gnb, "band"), field(gnb, "bw")))
    story("    some 30 dB at 3.5 GHz, and %.1f Mbit/s still pass." % d4)
    if field(gnb, "band") != "n78" or d4 <= 0:
        failed("scs=30: gnb1 band=%s, n78 wanted, %.1f Mbit/s"
               % (field(gnb, "band"), d4))

    story(f"""
The nr is left in place, ue1 indoors on n78. Things to try:

  the slots of 0.125 ms in the capture, then nr.mu == 3 in the webshark
  of nr1:
cloonix cli {NET} cnf nr1 sniff=on
cloonix cli {NET} cnf nr1 ue1 indoor=off
cloonix cli {NET} cnf nr1 scs=120

  200 MHz, 132 resource blocks of 1.44 MHz:
cloonix cli {NET} cnf nr1 gnb1 bw=200

  a band of FR1 refused while the nr is in FR2:
cloonix cli {NET} cnf nr1 gnb1 band=n78
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "nr1"])
