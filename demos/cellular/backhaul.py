#!/usr/bin/env python3
r"""backhaul - a village of two cells whose core is behind a satellite.

    ./backhaul.py [net]            the net defaults to nemo

One lte, two cells 500 m apart, a PDN and one UE; a server on the PDN,
a laptop behind the UE::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

The cells of a village with no fibre reach their core, the MME and the
gateways, through a geostationary satellite: 280 ms each way. s1_ms= is
that delay on every message of S1, cells to core, and of X2, cell to
cell, the packets of the users in their GTP-U tunnels included:

  ACT 1  ue1 switched off and on, with 2 ms of backhaul then 280: its
         attach, from its RRC connection to the attach accept, six
         crossings of the hop, seconds longer.
  ACT 2  five pings of pc1: the radio, then the hop twice, 600 ms.
  ACT 3  ue1 idle, srv pings it: the paging goes up the hop, the service
         request and the setup of its bearer cross it, the packet
         waits for all of them; the first reply in two or three seconds.
  ACT 4  the car leaves toward enb2 at 120 km/h: the request and the
         acknowledge of X2 cross the hop before the command, the path
         switch after; the handover done further on, no ping lost.

Image: trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The messages of S1 and X2 in the capture of lte1, 280 ms after their
  cause on the air: double-click on lte1 once captured, filter

    ltes1

    cloonix cli nemo cnf lte1 sniff=on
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
    need_image, num, pings, run, step, story, wait_answer)
from ltelib import Pinger, attached, events, now_of, wait_event

HISTORY = """\
Where no fibre goes, a cell reaches its core by satellite. GSM did it with a
carrier for each cell. In LTE an attach, a paging and a handover each cross
this link several times. Digicel took a medium orbit for Papua New Guinea in
2014, 150 ms in place of 600.

Today: the cells of islands, ships and remote villages work this way, their
timers set for the delay.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}


def attach_time():
    """ue1 switched off, then on: the seconds from its RRC connection to
    its attach."""
    after = now_of("lte1")
    run(f"cloonix cli {NET} cnf lte1 ue1 power=off")
    if wait_event("lte1", "detach", "ue1", after, 15) is None:
        sys.exit("ue1 never detached:\n%s" % item_show("lte1").get("ue1"))
    after = now_of("lte1")
    run(f"cloonix cli {NET} cnf lte1 ue1 power=on")
    done = wait_event("lte1", "attach", "ue1", after, 20)
    got = events("lte1", after)
    conn = [e[0] for e in got if e[1] == "connected" and e[2] == "ue1"]
    if done is None or not conn:
        sys.exit("ue1 never attached again:\n%s" % item_show("lte1").get("ue1"))
    return done[0] - conn[0]


def idle_now():
    """ue1 released: asked every second, 15 s at most."""
    for _ in range(15):
        if " idle registered " in item_show("lte1").get("ue1", ""):
            return
        time.sleep(1)
    sys.exit("ue1 never went idle:\n%s" % item_show("lte1").get("ue1"))


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- pc1 172.16.0.2

                        core ~~~ satellite ~~~ enb1, enb2

    Two cells of a village, their core 280 ms away over a satellite.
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

    step("two containers, the lte, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_pdn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} add lte lte1 enbs=2 pdns=1 ues=1
cloonix cli {NET} plug lte1 pdn1 lan_pdn
cloonix cli {NET} plug lte1 ue1 lan_ue1
""")
    attached("lte1", ("ue1",))
    run(f"""
cloonix cli {NET} cnf lte1 ue1 x=100 y=0
cloonix cli {NET} ssh pc1 "ping -c 2 -W 2 172.17.0.2"
""", check=False)

    step("act 1: the attach, 2 ms of backhaul, then 280")
    near = attach_time()
    run(f"cloonix cli {NET} cnf lte1 s1_ms=280")
    far = attach_time()
    story()
    story("      the attach of ue1: %.2f s with s1_ms=2, %.2f s with "
          "s1_ms=280" % (near, far))
    story()
    story("    The attach request goes up in the RRC connection; then the")
    story("    authentication, the security mode and the attach accept each")
    story("    come down and their answers go up: six crossings of the hop")
    story("    on top of the radio.")
    if far - near < 1.4 or far > 4.5:
        failed("the attach: %.2f s, then %.2f s; 1.4 s more and 4.5 s at "
               "most wanted" % (near, far))
    hold()

    step("act 2: five pings through the hop")
    loss, rtts = pings("pc1", "srv")
    story("    The radio, about 20 ms, then the tunnel of GTP-U up to the")
    story("    gateway and back: two crossings of 280 ms.")
    if loss or not rtts or not 560 <= median(rtts) <= 800:
        sys.exit("pc1 to srv: %s%% loss, %s ms; 560 to 800 ms wanted"
                 % (loss, rtts))
    hold()

    step("act 3: ue1 idle, srv pings it")
    run(f"""
cloonix cli {NET} cnf lte1 inactivity=5000
cloonix cli {NET} cnf lte1 pdn1 nat=off
cloonix cli {NET} ssh srv "ip route add 172.16.0.0/24 via 172.17.0.1"
""")
    idle_now()
    after = now_of("lte1")
    loss, rtts = pings("srv", "pc1")
    got = events("lte1", after)
    if loss or len(rtts) < 5 or not 1500 <= rtts[0] <= 4000 or \
       median(rtts[2:]) > 800 or not any(e[1] == "paging" for e in got):
        failed("srv to pc1 from idle: %s%% loss, %s ms; the first 1500 to "
               "4000 after a paging, the last ones under 800 wanted"
               % (loss, rtts))
    else:
        story()
        story("    The packet waits at the SGW; the MME pages ue1 down the hop;")
        story("    ue1 answers at its paging occasion, up to 1.28 s later, its")
        story("    service request crosses up, the setup of its bearer down,")
        story("    the answer up, and only then the packet goes down: six")
        story("    crossings and the paging cycle before the first reply.")
    run(f"cloonix cli {NET} cnf lte1 inactivity=0")
    hold()

    step("act 4: the car toward enb2 at 120 km/h")
    run(f'cloonix cli {NET} ssh pc1 "ping -c 2 -W 2 172.17.0.2"', check=False)
    after = now_of("lte1")
    pinger = Pinger("pc1", ADDR["srv"], 100)
    run(f"cloonix cli {NET} cnf lte1 ue1 speed=120 heading=0")
    ev = wait_event("lte1", "handover", "ue1", after, 20)
    ue = item_show("lte1")["ue1"]
    run(f"cloonix cli {NET} cnf lte1 ue1 speed=0")
    lost = pinger.lost()
    story()
    events("lte1", after)
    story("      ue1 at x=%s on cell %s, %d of %d pings lost"
          % (field(ue, "x"), field(ue, "cell"), lost, pinger.count))
    story()
    story("    The report of A3 at about 290 m, as with a cell of fibre; then")
    story("    the request of X2 and its acknowledge, 560 ms, before the")
    story("    command: 19 m more at 120 km/h. After it the path switch")
    story("    crosses twice: the packets of srv still go to enb1 and")
    story("    reach enb2 over X2, late, not lost.")
    if ev is None or field(ue, "cell") != "2" or \
       not 240 <= num(ue, "x") <= 420 or lost > 2:
        failed("the handover: %s, ue1 at x=%s on cell %s, %d lost; on "
               "enb2 between 240 and 420 m, 2 lost at most wanted"
               % ("done" if ev else "none", field(ue, "x"),
                  field(ue, "cell"), lost))

    story(f"""
The lte is left in place, s1_ms=280. Things to try:

  a medium orbit, 75 ms each way, then a low one:
cloonix cli {NET} cnf lte1 s1_ms=75
cloonix cli {NET} cnf lte1 s1_ms=20

  the messages of S1 and X2, late on the air, in the webshark of lte1:
cloonix cli {NET} cnf lte1 sniff=on

  the events of the UE, the attach, the paging, the handover:
cloonix cli {NET} cnf lte1 show events
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "lte1"])
