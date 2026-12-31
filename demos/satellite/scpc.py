#!/usr/bin/env python3
r"""scpc - a news truck on a carrier of its own beside a home on dama.

    ./scpc.py [net]                the net defaults to nemo

One sat, a gateway and two terminals; the studio behind the gateway, a
news truck behind st1, a home behind st2; one subnet::

                          studio 10.0.0.1
                               |
                             lan_gw
                               |
                               G1
                          [ sat sat1 ]
                          T1        T2
                          |          |
                       lan_st1    lan_st2
                          |          |
                       truck      home
                     10.0.0.11  10.0.0.12

On dama the terminals of a spot share the slots of its return band: a
terminal asks for its slots in its SAC, once a second, the gateway grants
them in its TTP. A truck of news gathering cannot wait for that: on
access=scpc it gets a carrier of its own, scpc_bw kHz taken from the
return band, a BBFrame every 5 ms, whatever it sends:

  ACT 1  the truck on dama with nothing reserved, cra=0: a ping every 4 s
         waits for the request of its terminal and the grant of the
         gateway, one to two seconds.
  ACT 2  access=scpc scpc_bw=2000: the truck logs on again, on its own
         carrier; the same pings in 520 ms, the crossings and nothing
         else.
  ACT 3  the slots of the dama of gw1, fewer by the 2 MHz of the truck;
         the home still pings on what is left.

Image: trixie
Size:  3 containers, 3 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The SCPC BBFrames of the truck in the capture of the satellite:
  double-click on sat1 once captured, filter

    sat.kind == 4

    cloonix cli nemo cnf sat1 sniff=on
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the sat part in
# demos/lib/satlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, item_show, median,
    need_image, num, pings, run, step, story, wait_answer)
from satlib import logged_on

HISTORY = """\
For small stations COMSAT designed SPADE in the early 1970s: each call took a
carrier of its own, single channel per carrier, SCPC. The trucks of television
news send their pictures this way.

Today: SCPC carries what must never wait, a truck at an event, the trunk of a
cellular site; the homes share slots, at a lower price.
"""

ADDR = {"studio": "10.0.0.1", "truck": "10.0.0.11", "home": "10.0.0.12"}


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     studio 10.0.0.1 --- [ sat1 ] --- truck 10.0.0.11
                                 \\--- home 10.0.0.12

    A truck of news gathering and a home behind one satellite: slots
    on demand, then a carrier of its own for the truck.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf studio x=-320 y=0
cloonix cli {NET} cnf lan_gw x=-160 y=0
cloonix cli {NET} cnf sat1 x=0 y=0
cloonix cli {NET} cnf lan_st1 x=160 y=-80
cloonix cli {NET} cnf lan_st2 x=160 y=80
cloonix cli {NET} cnf truck x=320 y=-80
cloonix cli {NET} cnf home x=320 y=80
cloonix cli {NET} cnf studio eth0 angle=90
cloonix cli {NET} cnf sat1 gw1 angle=270
cloonix cli {NET} cnf sat1 st1 angle=60
cloonix cli {NET} cnf sat1 st2 angle=120
cloonix cli {NET} cnf truck eth0 angle=270
cloonix cli {NET} cnf home eth0 angle=270
""")

    step("three containers, the sat, their lans")
    run(f"""
cloonix cli {NET} add cnt studio eth=1 trixie
cloonix cli {NET} add cnt truck eth=1 trixie
cloonix cli {NET} add cnt home eth=1 trixie
cloonix cli {NET} plug studio eth0 lan_gw
cloonix cli {NET} plug truck eth0 lan_st1
cloonix cli {NET} plug home eth0 lan_st2
""")
    for node in ("studio", "truck", "home"):
        wait_answer(node)
    run(f"""
cloonix cli {NET} ssh studio "ip addr add 10.0.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh truck "ip addr add 10.0.0.11/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh home "ip addr add 10.0.0.12/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} add sat sat1 gateways=1 terminals=2
cloonix cli {NET} plug sat1 gw1 lan_gw
cloonix cli {NET} plug sat1 st1 lan_st1
cloonix cli {NET} plug sat1 st2 lan_st2
""")
    logged_on("sat1", ("st1", "st2"))
    run(f"""
cloonix cli {NET} ssh truck "ping -c 1 -W 4 10.0.0.1"
cloonix cli {NET} ssh home "ping -c 1 -W 4 10.0.0.1"
""", check=False)
    slots = num(item_show("sat1")["gw1"], "slots")

    step("act 1: the truck on dama, nothing reserved")
    run(f"cloonix cli {NET} cnf sat1 st1 cra=0 rbdc=20000")
    time.sleep(3)
    loss, rtts = pings("truck", "studio", 5, 4)
    if loss or len(rtts) != 5 or not 800 <= median(rtts) <= 2600:
        failed("the truck on dama: %s%% loss, %s ms; a median of 800 to "
               "2600 wanted" % (loss, rtts))
    else:
        story("    A ping after 4 s of silence finds the terminal without slots:")
        story("    its request rides the next SAC, up to a second later, the")
        story("    grant comes back in a TTP a round trip after, then the ping")
        story("    goes up.")
        hold()

    step("act 2: the truck on a carrier of its own")
    run(f"cloonix cli {NET} cnf sat1 st1 access=scpc scpc_bw=2000")
    time.sleep(1)
    st1 = logged_on("sat1", ("st1",))["st1"]
    run(f'cloonix cli {NET} ssh truck "ping -c 1 -W 4 10.0.0.1"', check=False)
    loss, rtts = pings("truck", "studio", 5, 4)
    story("      st1 access=%s scpc_modcod=%s"
          % (field(st1, "access"), field(st1, "scpc_modcod")))
    story()
    story("    Nothing to ask: a BBFrame leaves the truck every 5 ms, full")
    story("    or not. Four crossings of 125 ms and the frames, every ping")
    story("    alike.")
    if loss or len(rtts) != 5 or max(rtts) > 700 or min(rtts) < 480:
        failed("the truck on scpc: %s%% loss, %s ms; 480 to 700 each "
               "wanted" % (loss, rtts))
    hold()

    step("act 3: the return band shared by what is left")
    now = num(item_show("sat1")["gw1"], "slots")
    story("      gw1 slots=%d of dama a superframe, %d before the truck"
          % (now, slots))
    loss, rtts = pings("home", "studio", 5, 1)
    if now >= slots or loss or not rtts or median(rtts) > 800:
        failed("slots=%d, %d before; the home %s%% loss, %s ms: fewer "
               "slots and a home under 800 ms wanted"
               % (now, slots, loss, rtts))
    else:
        story("    The 2 MHz of the truck are out of the band the gateway shares")
        story("    in slots; the home keeps its cra on the rest.")

    story(f"""
The sat is left in place, the truck on scpc. Things to try:

  a wider carrier for the truck, its modcod and its bytes in show:
cloonix cli {NET} cnf sat1 st1 scpc_bw=8000
cloonix cli {NET} cnf sat1 show

  a storm on the truck: its carrier takes a lower modcod at the next
  sync of the gateway:
cloonix cli {NET} cnf sat1 st1 fade_up=8

  the truck back on dama, slots on demand:
cloonix cli {NET} cnf sat1 st1 access=dama cra=3000
""")

if __name__ == "__main__":
    guarded(main, ["studio", "truck", "home", "sat1"])
