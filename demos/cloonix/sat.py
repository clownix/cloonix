#!/usr/bin/env python3
r"""sat - a base and two vehicles over one satellite, star then mesh.

    ./sat.py [net]                 the net defaults to nemo

One sat, a gateway and two terminals, each on a lan of its own; one subnet
across the satellite::

                           base 10.0.0.1
                            |
                          lan_gw
                            |
                           G1
                       [ sat sat1 ]
                         T1    T2
                        /        \
                  lan_st1        lan_st2
                     |              |
                   veh1            veh2
                 10.0.0.11       10.0.0.12

A sat is a whole satellite system in one item: the gateway of a base, the
terminals of the vehicles, the satellite 35 786 km up between them, 125 ms
from each station. The forward link carries BBFrames of DVB-S2, the return
link bursts of DVB-RCS2 in the slots the gateway gives:

  ACT 1  a vehicle and the base: two crossings each way, half a second for
         a ping; the modcod of each terminal in cnf show.
  ACT 2  topology=star: veh1 to veh2 goes through the base, four crossings
         each way, one second for a ping; the same echo request caught
         leaving veh1 and arriving at veh2, half a second later.
  ACT 3  topology=mesh: the satellite sends the burst of veh1 straight down
         to veh2, two crossings, a quarter of a second.
  ACT 4  a fade of 8 dB on the downlink of veh2: the gateway lowers the
         modcod of veh2 from the c/n it reports, and the pings go on.

Image: trixie
Size:  3 containers, 3 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The echo request of veh1 to veh2, on the two wires:

    cloonix cli nemo cnf veh1 eth0 sniff=on
    cloonix cli nemo cnf veh2 eth0 sniff=on

    cloonix cli nemo sniff veh1 eth0 --dump icmp
    cloonix cli nemo sniff veh2 eth0 --dump icmp

  In a star it reaches veh2 half a second after it left veh1, the base in
  the middle; in a mesh a quarter of a second, the satellite alone. The
  gateway sees nothing of it in a mesh: sniff base eth0 stays silent.
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, item_show, need_image,
    run, step, story, wait_answer)
from satlib import cross, logged_on, wires


# the addresses pings() of demolib reads, by the name of the machine
ADDR = {"base": "10.0.0.1", "veh1": "10.0.0.11", "veh2": "10.0.0.12"}


def main():
    step("checking the net and the image")
    need_image("trixie")
    story("""
                 base 10.0.0.1
                  |
                lan_gw
                  |
              [ sat1 ]
              /      \\
        lan_st1      lan_st2
           |            |
         veh1          veh2
      10.0.0.11     10.0.0.12

    A gateway at the base, a terminal on each vehicle, the satellite
    125 ms from each station: one subnet across, as across a switch.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf base x=-320 y=0
cloonix cli {NET} cnf lan_gw x=-160 y=0
cloonix cli {NET} cnf sat1 x=0 y=0
cloonix cli {NET} cnf lan_st1 x=160 y=-90
cloonix cli {NET} cnf lan_st2 x=160 y=90
cloonix cli {NET} cnf veh1 x=320 y=-90
cloonix cli {NET} cnf veh2 x=320 y=90
cloonix cli {NET} cnf base eth0 angle=90
cloonix cli {NET} cnf sat1 gw1 angle=270
cloonix cli {NET} cnf sat1 st1 angle=61
cloonix cli {NET} cnf sat1 st2 angle=119
cloonix cli {NET} cnf veh1 eth0 angle=270
cloonix cli {NET} cnf veh2 eth0 angle=270
""")

    step("three containers, the sat, their lans")
    run(f"""
cloonix cli {NET} add cnt base eth=1 trixie
cloonix cli {NET} add cnt veh1 eth=1 trixie
cloonix cli {NET} add cnt veh2 eth=1 trixie
cloonix cli {NET} plug base eth0 lan_gw
cloonix cli {NET} plug veh1 eth0 lan_st1
cloonix cli {NET} plug veh2 eth0 lan_st2
""")
    wait_answer("base")
    wait_answer("veh1")
    wait_answer("veh2")
    run(f"""
cloonix cli {NET} ssh base "ip addr add 10.0.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh veh1 "ip addr add 10.0.0.11/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh veh2 "ip addr add 10.0.0.12/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} add sat sat1 gateways=1 terminals=2
cloonix cli {NET} plug sat1 gw1 lan_gw
cloonix cli {NET} plug sat1 st1 lan_st1
cloonix cli {NET} plug sat1 st2 lan_st2
""")
    story("    gw1, st1 and st2 are the attachments of the sat: one lan each.")

    step("act 1: a vehicle and the base, half a second")
    state = logged_on("sat1", ("st1", "st2"))
    story()
    story("      st1 modcod=%s wf=%s" % (field(state["st1"], "modcod"), field(state["st1"], "wf")))
    story("      st2 modcod=%s wf=%s" % (field(state["st2"], "modcod"), field(state["st2"], "wf")))
    story()
    story("    Both terminals logged on with the gateway. Clear sky, 20 dB up")
    story("    and down, 16.99 dB end to end: the gateway sends them")
    story("    32APSK-9/10, they send in waveform 12. The first ping also")
    story("    asks the mac of the base, a broadcast across the satellite.")
    run(f'cloonix cli {NET} ssh veh1 "ping -c 1 -W 4 10.0.0.1"', check=False)
    run(f'cloonix cli {NET} ssh veh2 "ping -c 1 -W 4 10.0.0.1"', check=False)
    cross([], "veh1", "base", 480, 750, "clear sky")
    story("    Four crossings of 125 ms, veh1 up, down to the base, up, down")
    story("    to veh1, and the wait for the slots the gateway gives.")

    step("act 2: topology=star, veh1 to veh2 through the base")
    run(f'cloonix cli {NET} ssh veh1 "ping -c 1 -W 4 10.0.0.12"', check=False)
    pair = wires(("veh1", "veh2"))
    try:
        cross(pair, "veh1", "veh2", 950, 1400, "star")
        story("    Eight crossings: whatever a terminal sends goes to the")
        story("    gateway, which sends it on to the other terminal. Two")
        story("    vehicles speak through the base.")

        step("act 3: topology=mesh, veh1 to veh2 straight")
        run(f'cloonix cli {NET} cnf sat1 topology=mesh', check=False)
        cross(pair, "veh1", "veh2", 480, 750, "mesh")
        story("    Four crossings: the satellite sends the burst of veh1 down")
        story("    to veh2 as well as to the gateway. The base still gives the")
        story("    slots, the frames no longer go through it.")
    finally:
        for w in pair:
            w.stop()
    run(f'cloonix cli {NET} cnf sat1 topology=star', check=False)

    step("act 4: a fade on the downlink of veh2")
    run(f'cloonix cli {NET} cnf sat1 st2 fade_down=8', check=False)
    time.sleep(3)
    state = item_show("sat1")
    story()
    story("      st1 fwd_cn=%s modcod=%s" % (field(state["st1"], "fwd_cn"), field(state["st1"], "modcod")))
    story("      st2 fwd_cn=%s modcod=%s" % (field(state["st2"], "fwd_cn"), field(state["st2"], "modcod")))
    story()
    story("    st2 reports 11.36 dB in its SAC each second; the gateway sends")
    story("    it 16APSK-4/5 from then on, st1 keeps 32APSK-9/10.")
    if field(state["st2"], "modcod") != "16APSK-4/5":
        failed("fade_down=8: st2 in %s, 16APSK-4/5 wanted"
               % field(state["st2"], "modcod"))
    cross([], "veh2", "base", 480, 750, "fade_down=8")
    story("    All five replies: the frames of veh2 go in the modcod its c/n")
    story("    allows, 126 Mbit/s of the carrier instead of 178.")
    hold()
    run(f'cloonix cli {NET} cnf sat1 st2 fade_down=0', check=False)

    story(f"""
The sat is left in place, in a star, clear sky. Things to try:

  a fade that comes and goes in 20 s, the modcod of st2 following it:
cloonix cli {NET} cnf sat1 st2 fade_down=tri:20000:14
cloonix cli {NET} cnf sat1 show

  the satellite decoding what it receives, or switching at ip level, the
  vehicles then two crossings apart:
cloonix cli {NET} cnf sat1 fwd_mode=bbframe rtn_mode=bbframe
cloonix cli {NET} cnf sat1 fwd_mode=ip rtn_mode=ip

  the echo request of a mesh, caught on both vehicles:
cloonix cli {NET} cnf sat1 topology=mesh
cloonix cli {NET} sniff veh2 eth0 --dump icmp

  the satellite captured, every BBFrame, burst and signalling, here or in
  the webshark of the sat on the canvas:
cloonix cli {NET} cnf sat1 sniff=on
cloonix cli {NET} sniff sat1 --count
""")

if __name__ == "__main__":
    guarded(main, ["base", "veh1", "veh2", "sat1"])
