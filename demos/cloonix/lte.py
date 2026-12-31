#!/usr/bin/env python3
r"""lte - a cell, two phones, a server: the attach, the pings, the capture.

    ./lte.py [net]                 the net defaults to nemo

One lte, one cell, a PDN and two UEs, each on a lan of its own; behind
each UE the machine that uses it as its modem, a server on the PDN::

                          srv 172.17.0.2
                              |
                           lan_pdn
                              |
                              P1
                        [ lte lte1 ]
                          U1    U2
                         /        \
                   lan_ue1        lan_ue2
                      |              |
                     pc1            pc2
                 172.16.0.2     172.16.0.3

An lte is a whole cellular network in one item: the cells, the phones,
the core between them. Every millisecond a cell shares its resource
blocks among its UEs and sends them transport blocks; each UE decodes
them at the SINR of its position and answers with HARQ. Above the radio
the NAS attaches each UE, the core gives it its address and carries its
packets in GTP-U:

  ACT 1  the UEs switch on with the lte and attach in a tenth of a
         second: the events of cnf show, the address of each UE.
  ACT 2  pc1 to srv: up the radio, through the core, down the radio,
         about 20 ms; pc1 to pc2: the packet turns back at the PGW, two
         radio legs each way, about 45 ms.
  ACT 3  nat=off and a route on srv: the server reaches pc2 at the
         address the PDN gave its UE.
  ACT 4  the air captured: every transport block, preamble, PUCCH, S1
         and GTP-U packet, a few hundred records a second.

Image: trixie
Size:  3 containers, 3 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The echo request of pc1 on the lan of the PDN, its source 172.17.0.1,
  the address of the PGW, with nat=on:

    cloonix cli nemo cnf srv eth0 sniff=on
    cloonix cli nemo sniff srv eth0 --dump icmp

  On the air the same echo request rides an uplink transport block, then
  GTP-U to the core: double-click on lte1 once captured, filter icmp.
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
    NET, erase_net, failed, field, guarded, hold, median, need_image,
    pings, run, step, story, wait_answer)
from ltelib import air_count, attached, events


ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2", "pc2": "172.16.0.3"}


def timed(src, dst, low, high, what):
    """Five pings, none lost, their median between low and high ms."""
    loss, rtts = pings(src, dst)
    med = median(rtts)
    if med is None:
        sys.exit("%s to %s, %s: no reply" % (src, dst, what))
    if loss or not low <= med <= high:
        failed("%s to %s, %s: %s%% loss, median %s ms, %d to %d wanted"
               % (src, dst, what, loss, med, low, high))
    story("      %s to %s, %s: median %.0f ms" % (src, dst, what, med))
    story()
    return med

def main():
    step("checking the net and the image")
    need_image("trixie")
    story("""
                srv 172.17.0.2
                  |
               lan_pdn
                  |
              [ lte1 ]
              /      \\
        lan_ue1      lan_ue2
           |            |
          pc1          pc2
      172.16.0.2    172.16.0.3

    A cell, its core and two phones in one item; behind each phone the
    machine that uses it as its modem, a server on the PDN.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-320 y=0
cloonix cli {NET} cnf lan_pdn x=-160 y=0
cloonix cli {NET} cnf lte1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=-90
cloonix cli {NET} cnf lan_ue2 x=160 y=90
cloonix cli {NET} cnf pc1 x=320 y=-90
cloonix cli {NET} cnf pc2 x=320 y=90
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf lte1 pdn1 angle=270
cloonix cli {NET} cnf lte1 ue1 angle=61
cloonix cli {NET} cnf lte1 ue2 angle=119
cloonix cli {NET} cnf pc1 eth0 angle=270
cloonix cli {NET} cnf pc2 eth0 angle=270
""")

    step("three containers, the lte, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} add cnt pc2 eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_pdn
cloonix cli {NET} plug pc1 eth0 lan_ue1
cloonix cli {NET} plug pc2 eth0 lan_ue2
""")
    wait_answer("srv")
    wait_answer("pc1")
    wait_answer("pc2")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} ssh pc2 "ip addr add 172.16.0.3/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc2 "ip route add default via 172.16.0.1"
cloonix cli {NET} add lte lte1 enbs=1 pdns=1 ues=2
cloonix cli {NET} plug lte1 pdn1 lan_pdn
cloonix cli {NET} plug lte1 ue1 lan_ue1
cloonix cli {NET} plug lte1 ue2 lan_ue2
""")
    story("    pdn1, ue1 and ue2 are the attachments of the lte: one lan each.")

    step("act 1: the UEs switch on and attach")
    state = attached("lte1", ("ue1", "ue2"))
    story()
    got = events("lte1")
    story()
    story("      %s cell=%s ip=%s rsrp=%s cqi=%s" % ("ue1", field(state["ue1"], "cell"), field(state["ue1"], "ip"), field(state["ue1"], "rsrp"), field(state["ue1"], "cqi")))
    story("      %s cell=%s ip=%s rsrp=%s cqi=%s" % ("ue2", field(state["ue2"], "cell"), field(state["ue2"], "ip"), field(state["ue2"], "rsrp"), field(state["ue2"], "cqi")))
    story()
    story("    Each UE sent a preamble, got its RRC connection, then the NAS:")
    story("    the attach request, the authentication of its SIM, the")
    story("    security mode, the attach accept with its address. The PDN")
    story("    gives ue1 172.16.0.2, ue2 172.16.0.3: pc1 and pc2 take them.")
    if len([e for e in got if e[1] == "attach"]) < 2:
        failed('two attach events wanted in the events of lte1')
    if field(state["ue1"], "ip") != ADDR["pc1"]:
        failed("%s got %s, %s wanted" % ("ue1", field(state["ue1"], "ip"), ADDR["pc1"]))
    if field(state["ue2"], "ip") != ADDR["pc2"]:
        failed("%s got %s, %s wanted" % ("ue2", field(state["ue2"], "ip"), ADDR["pc2"]))

    step("act 2: pc1 to srv, then pc1 to pc2")
    run(f'cloonix cli {NET} ssh pc1 "ping -c 1 -W 4 172.17.0.2"', check=False)
    run(f'cloonix cli {NET} ssh pc2 "ping -c 1 -W 4 172.17.0.2"', check=False)
    timed("pc1", "srv", 8, 80, "through the core")
    story("    The echo request waits for a grant of the cell, rides an")
    story("    uplink transport block, GTP-U to the PGW; the reply waits")
    story("    for the scheduler of the downlink: a few TTI each way.")
    timed("pc1", "pc2", 16, 160, "turning at the PGW")
    story("    Two UEs of one PDN reach each other through the PGW: four")
    story("    radio legs for a round trip, twice the time.")

    step("act 3: nat=off, the server reaches pc2")
    run(f'cloonix cli {NET} cnf lte1 pdn1 nat=off', check=False)
    run(f'cloonix cli {NET} ssh srv "ip route add 172.16.0.0/24 via 172.17.0.1"')
    timed("srv", "pc2", 8, 1500, "nat=off")
    story("    With nat=on a server reaches a UE only on a binding the UE")
    story("    opened; with nat=off and a route the pool of the PDN is a")
    story("    network the server reaches.")
    hold()

    step("act 4: the air captured")
    run(f'cloonix cli {NET} cnf lte1 sniff=on', check=False)
    nb = air_count("lte1", 4)
    story()
    story("      %s records of the air in 4 s" % nb)
    story()
    story("    The system information every 20 ms, the CQI of each UE every")
    story("    40 ms, every transport block at its receiver: the webshark")
    story("    of lte1 on the canvas shows them, the IP put back.")
    if not nb or nb < 200:
        failed("the capture of %s gave %s records in 4 s, 200 wanted"
               % ("lte1", nb))

    story(f"""
The lte is left in place, captured. Things to try:

  the state of every part, the events of the UEs:
cloonix cli {NET} cnf lte1 show
cloonix cli {NET} cnf lte1 show events

  ue1 taken 1500 m from its cell, its cqi and its rate falling:
cloonix cli {NET} cnf lte1 ue1 x=1500 y=0

  ue2 switched off, detached, then on again:
cloonix cli {NET} cnf lte1 ue2 power=off
cloonix cli {NET} cnf lte1 ue2 power=on

  the air read at the client:
cloonix cli {NET} sniff lte1 --count
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "pc2", "lte1"])
