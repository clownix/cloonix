#!/usr/bin/env python3
r"""nsa - 5G beside LTE: EN-DC, the phone on an eNB and an en-gNB at once

    ./nsa.py [net]          the net defaults to nemo

One lte, one eNB of band 7 and beside it an en-gNB of n78, 20 MHz at
15 kHz, on the same mast; a PDN and one UE 100 m away; a server on the
PDN, a laptop behind the UE::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2
                                         enb1 + gnb1

The first 5G, non-standalone (option 3a): the phone attaches to LTE,
the core stays the EPC; the eNB asks it to measure the NR cell, event
B1, adds the en-gNB over X2 as its secondary node, and the core moves
the default bearer to the en-gNB; the phone then carries its data on a
second radio, NR, while LTE keeps its signalling:

  ACT 1  endc=off: the phone on LTE alone, its ping and its download.
  ACT 2  endc=on: the B1 report, the SgNB addition over X2, the
         E-RAB moved by the core, read in the capture of the air, in
         their order; the download now through the en-gNB.
  ACT 3  gnb1 turned down to 0 dBm and the phone 300 m off: its NR leg
         fails, the eNB releases the en-gNB, the bearer comes back to
         LTE with few pings lost; gnb1 at full power, the phone at
         100 m: added again.

Image: perf_trixie (iperf3)
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The addition in the capture of lte1: the SgNBAdditionRequest of X2,
  the reconfiguration carrying the secondary cell group, the E-RAB
  modification; double-click on lte1 once captured, filter

    lterrc.reconf.scg == 1 || ltes1

    cloonix cli nemo cnf lte1 sniff=on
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
    median, need_image, num, pings, run, ssh, step, story, wait_answer)
from ltelib import Pinger, air_records, attached, events, now_of, wait_event

HISTORY = """\
5G came in two steps. In December 2017, its cells beside those of LTE, the
phone on both at once and the core that of LTE: EN-DC. In June 2018, 5G alone.
The first networks open to phones, in Korea and the United States in April
2019, were of the first kind.

Today: most 5G phones of the world still reach it through an LTE cell; the 5G
sign goes away when the second radio is lost, and the call goes on.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}
MBITS = re.compile(r"([\d.]+) Mbits/sec")

# the messages of X2 and of the core for EN-DC, kind 5 of a record, by
# its first byte
MSG = {22: "SgNBAdditionRequest", 23: "SgNBAdditionRequestAcknowledge",
       24: "SgNBReconfigurationComplete", 25: "SgNBReleaseRequest",
       26: "SgNBReleaseRequired", 27: "E-RABModificationIndication",
       28: "E-RABModificationConfirm"}


def station(b):
    """A cell byte of a record: enb<k>, gnb<k> as 0x80 | k, 0 the core."""
    if not b:
        return "the MME"
    return "gnb%d" % (b & 0x7f) if b & 0x80 else "enb%d" % b


def endc_messages(records):
    """The messages of EN-DC in the records of the air of lte1: (ms after
    the first, from, to, name); a record of the core carries its cell, the
    confirm of the MME is to it."""
    got = []
    for r in records:
        if len(r) > 32 and r[0] == 0x4C and r[2] == 5 and r[32] in MSG:
            ms = int.from_bytes(r[28:32], "big")
            a, b = station(r[4]), station(int.from_bytes(r[24:28], "big"))
            if r[32] == 28:
                a, b = b, a
            got.append((ms, a, b, MSG[r[32]]))
    t0 = got[0][0] if got else 0
    return [(ms - t0, a, b, n) for ms, a, b, n in got]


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


def main():
    step("checking the net and the image")
    need_image("perf_trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1: enb1 + gnb1 ] --- lan_ue1 --- pc1 172.16.0.2

    One mast, an LTE cell and a 5G cell; one phone on both at once.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-320 y=0
cloonix cli {NET} cnf lan_pdn x=-160 y=0
cloonix cli {NET} cnf lte1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=0
cloonix cli {NET} cnf pc1 x=320 y=0
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf lte1 pdn1 angle=270
cloonix cli {NET} cnf lte1 ue1 angle=90
cloonix cli {NET} cnf pc1 eth0 angle=270
""")

    step("two containers, the lte and its en-gnb, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 perf_trixie
cloonix cli {NET} add cnt pc1 eth=1 perf_trixie
cloonix cli {NET} plug srv eth0 lan_pdn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} ssh srv "iperf3 -s -D"
cloonix cli {NET} add lte lte1 enbs=1 gnbs=1 pdns=1 ues=1
cloonix cli {NET} cnf lte1 endc=off
cloonix cli {NET} plug lte1 pdn1 lan_pdn
cloonix cli {NET} plug lte1 ue1 lan_ue1
cloonix cli {NET} cnf lte1 ue1 x=100 y=0
""")
    time.sleep(3)
    attached("lte1", ("ue1",))

    step("act 1: endc=off, the phone on LTE alone")
    run(f'cloonix cli {NET} ssh pc1 "ping -c 2 -W 4 172.17.0.2"', check=False)
    loss, rtts = pings("pc1", "srv")
    down_lte = rate(150)
    state = item_show("lte1")
    ue = state["ue1"]
    if field(ue, "endc") != "off" or not rtts or loss:
        failed("lte alone: endc=%s, off wanted, %s%% of the pings lost"
               % (field(ue, "endc"), loss))
    else:
        story("      enb1 band 7, 10 MHz: ping %.1f ms, down %.1f Mbit/s, "
              "rsrp=%s sinr=%s" % (median(rtts), down_lte,
                                   field(ue, "rsrp"), field(ue, "sinr")))
        story()
        story("    The phone attached to LTE alone: its data on the radio of")
        story("    enb1, the 5G cell beside it unused.")
    hold()

    step("act 2: endc=on, the B1 report, the SgNB addition over X2")
    run(f"cloonix cli {NET} cnf lte1 sniff=on")
    after = now_of("lte1")
    records = air_records(
        "lte1", lambda: run(f"cloonix cli {NET} cnf lte1 endc=on b1=-110"), 3)
    run(f"cloonix cli {NET} cnf lte1 sniff=off")
    added = wait_event("lte1", "scg_add", "ue1", after, 10)
    msgs = endc_messages(records)
    names = [n for _ms, _a, _b, n in msgs]
    want = ["SgNBAdditionRequest", "SgNBAdditionRequestAcknowledge",
            "SgNBReconfigurationComplete", "E-RABModificationIndication",
            "E-RABModificationConfirm"]
    nr_air = sum(1 for r in records if len(r) > 32 and r[0] == 0x4E)
    down_nr = rate(150)
    state = item_show("lte1")
    ue = state["ue1"]
    if not added or field(ue, "endc") != "up" or field(ue, "gnb") != "1" or \
       [n for n in names if n in want] != want or not nr_air:
        failed("endc=on: the event %s, endc=%s gnb=%s, up and 1 wanted, "
               "the messages %s, %s wanted, %d records of the NR air"
               % (added, field(ue, "endc"), field(ue, "gnb"), names, want,
                  nr_air))
    elif down_nr < 1.3 * down_lte:
        failed("the download through gnb1 %.1f Mbit/s, more than 1.3 times "
               "the %.1f of enb1 wanted" % (down_nr, down_lte))
    else:
        story()
        events("lte1", after)
        story()
        for ms, a, b, name in msgs:
            story("      %7.1f ms  %-32s %s to %s" % (ms, name, a, b))
        story()
        story("      ue1 endc=%s gnb=%s nr_rsrp=%s nr_sinr=%s, %d records of "
              "the NR air" % (field(ue, "endc"), field(ue, "gnb"),
                              field(ue, "nr_rsrp"), field(ue, "nr_sinr"),
                              nr_air))
        story("      down %.1f Mbit/s through gnb1, %.1f on enb1 alone"
              % (down_nr, down_lte))
        story()
        story("    ue1 reports gnb1 above -110 dBm, event B1; enb1 asks gnb1")
        story("    over X2 to be its secondary node, sends ue1 the cell group")
        story("    of gnb1 in an RRC reconfiguration, ue1 joins gnb1 with a")
        story("    random access of its NR radio, and the MME moves the")
        story("    tunnel of the default bearer to gnb1: the download on")
        story("    20 MHz of n78, the signalling still on LTE.")
    hold()

    step("act 3: the NR leg lost, the bearer back on LTE, added again")
    after = now_of("lte1")
    pinger = Pinger("pc1", ADDR["srv"], 50)
    time.sleep(1)
    run(f"""
cloonix cli {NET} cnf lte1 gnb1 tx=0 gain=0
cloonix cli {NET} cnf lte1 ue1 x=300 y=0
""")
    lost = pinger.lost()
    released = wait_event("lte1", "scg_release", "ue1", after, 10)
    ue = item_show("lte1")["ue1"]
    endc_lost, cell = field(ue, "endc"), field(ue, "cell")
    after = now_of("lte1")
    run(f"""
cloonix cli {NET} cnf lte1 gnb1 tx=46 gain=15
cloonix cli {NET} cnf lte1 ue1 x=100 y=0
""")
    again = wait_event("lte1", "scg_add", "ue1", after, 15)
    ue = item_show("lte1")["ue1"]
    if not released or endc_lost != "off" or cell != "1" or lost > 10:
        failed("the leg lost: the event %s, endc=%s cell=%s, off and 1 "
               "wanted, %d pings of 50 lost, 10 at most wanted"
               % (released, endc_lost, cell, lost))
    elif not again or field(ue, "endc") != "up" or num(ue, "scg_add") < 2:
        failed("back at 100 m: the event %s, endc=%s scg_add=%s, up and 2 "
               "wanted" % (again, field(ue, "endc"), field(ue, "scg_add")))
    else:
        story()
        story("      at 300 m: endc=%s on cell %s, %d pings of 50 lost, the "
              "release of cause %d" % (endc_lost, cell, lost, released[4]))
        story("      at 100 m: ue1 endc=%s gnb=%s scg_add=%s scg_lost=%s"
              % (field(ue, "endc"), field(ue, "gnb"), field(ue, "scg_add"),
                 field(ue, "scg_lost")))
        story()
        if released[4]:
            story("    The NR leg of ue1 fails first, its cause %d: 1 the sinr"
                  % released[4])
            story("    of gnb1 under -8 dB for a second, 4 its rlc gave up;")
            story("    ue1 tells enb1 by an SCGFailureInformationNR, enb1")
            story("    releases gnb1, which forwards what it held.")
        else:
            story("    gnb1 sees ue1 first: no acknowledge of its blocks,")
            story("    it asks enb1 for the release, SgNBReleaseRequired, and")
            story("    enb1 tells ue1 in a reconfiguration.")
        story("    The MME moves the bearer back: the 5G icon gone, the")
        story("    phone still on LTE. Back near the mast, B1 again, gnb1")
        story("    added again.")

    story(f"""
The lte is left in place, EN-DC on. Things to try:

  the addition in the webshark of lte1, filter lterrc.reconf.scg == 1:
cloonix cli {NET} cnf lte1 sniff=on
cloonix cli {NET} cnf lte1 endc=off
cloonix cli {NET} cnf lte1 endc=on

  a stricter threshold of B1, then no addition at 100 m:
cloonix cli {NET} cnf lte1 endc=off
cloonix cli {NET} cnf lte1 endc=on b1=-60

  the state of ue1, its NR leg on the same line:
cloonix cli {NET} cnf lte1 show
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "lte1"])
