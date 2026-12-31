#!/usr/bin/env python3
r"""regions - two beams, joined on the ground or switched on board.

    ./regions.py [net]             the net defaults to nemo

One sat, two gateways and two terminals: a beam over the north with its
gateway gw1, a beam over the south with its gateway gw2, the two
gateways on one network on the ground; one subnet across::

                            hub 10.0.0.1
                              |
                          lan_ground
                           /      \
                         G1        G2
                       [  sat sat1  ]
                         T1        T2
                       spot 1    spot 2
                         |          |
                      lan_st1    lan_st2
                         |          |
                       north      south
                     10.0.0.11  10.0.0.12

A satellite of many beams reuses its frequencies from beam to beam: each
beam has its own gateway, its own carriers, its own terminals. Between
two beams a frame goes down to a gateway, across the ground and up
again, or the satellite decodes it and switches it on board.

  ACT 1  a bent pipe: north to south goes down to gw1, across the ground
         to gw2 and up again, four crossings of 125 ms each way, a
         second for a ping.
  ACT 2  fwd_mode=ip rtn_mode=ip: the satellite decodes each frame and
         switches it to the beam of its destination, two crossings each
         way, half a second; nothing goes over the ground.
  ACT 3  the gateway of the south beyond the horizon, reached by a link
         between two satellites, 40 ms each way: the hub sees the south
         80 ms further, north to south switched on board does not change.

Image: trixie
Size:  3 containers, 3 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The echo request of north to south, on the two wires:

    cloonix cli nemo cnf north eth0 sniff=on
    cloonix cli nemo cnf south eth0 sniff=on
    cloonix cli nemo sniff south eth0 --dump icmp

  It reaches south 500 ms after it left north through the gateways,
  250 ms once switched on board.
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
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, hold, item_show, num, pings, place, run, ssh, step, story)
from satlib import cross, logged_on, wires

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
A call of Iridium, in 1998, went from satellite to satellite down to a gateway
anywhere on Earth. Spaceway 3, in 2007, was the first commercial geostationary
satellite to read its packets and switch them between its beams. The low
constellations have carried laser links since 2021.

Today: a satellite covers a continent with tens or hundreds of beams, each
with its gateway on the ground; a few switch on board.
"""

HUB, NORTH, SOUTH = "hub", "north", "south"
ALL = (HUB, NORTH, SOUTH)
SAT = "sat1"
LAN_G, LAN_1, LAN_2 = "lan_ground", "lan_st1", "lan_st2"
WIRING = {
    HUB: [(0, LAN_G, "10.0.0.1/24")],
    NORTH: [(0, LAN_1, "10.0.0.11/24")],
    SOUTH: [(0, LAN_2, "10.0.0.12/24")],
}
GATEWAY = {}
ADDR = {HUB: "10.0.0.1", NORTH: "10.0.0.11", SOUTH: "10.0.0.12"}
ATTACH = (("gw1", LAN_G), ("gw2", LAN_G), ("st1", LAN_1), ("st2", LAN_2))

LAYOUT = {
    HUB: (0, -240),
    LAN_G: (0, -150),
    SAT: (0, -20),
    LAN_1: (-300, 100),
    LAN_2: (300, 100),
    NORTH: (-300, 200),
    SOUTH: (300, 200),
}

ETHS = {
    (HUB, "eth0"): 180,
    (SAT, "gw1"): 345,
    (SAT, "gw2"): 15,
    (SAT, "st1"): 248,
    (SAT, "st2"): 112,
    (NORTH, "eth0"): 0,
    (SOUTH, "eth0"): 0,
}

def ground():
    """Bytes gw1 gave its lan, frames switched on board from each spot."""
    state = item_show(SAT)
    return (num(state.get("gw1"), "rx_bytes"),
            num(state.get("gw1"), "obp_frames"),
            num(state.get("gw2"), "obp_frames"))

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
                       hub 10.0.0.1
                            |
                    gw1 -- ground -- gw2
                         [ sat1 ]
                   spot 1          spot 2
                    north          south
                  10.0.0.11      10.0.0.12

    Two beams, a gateway each, the gateways on one lan on the ground:
    one subnet across the satellite and the ground.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("three containers, the sat of two beams, their lans")
    build(rootfs)
    r = run("cloonix cli %s add sat %s gateways=2 terminals=2" % (NET, SAT), check=False)
    if r.returncode:
        sys.exit("add sat %s refused: %s"
                 % (SAT, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, SAT, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (SAT, side, lan, (r.stdout + r.stderr).strip()))
    run("cloonix cli %s cnf %s st2 spot=2" % (NET, SAT), check=False)
    state = logged_on(SAT, ("st1", "st2"))
    story()
    for st, who in (("st1", NORTH), ("st2", SOUTH)):
        story("      %s %-5s spot=%s modcod=%s"
              % (st, who, field(state[st], "spot"),
                 field(state[st], "modcod")))
    story()
    story("    st1 logged on with gw1 in spot 1, st2 with gw2 in spot 2:")
    story("    two beams, each its own carriers and its own slots.")
    for dst in (NORTH, SOUTH):
        ssh(HUB, "ping -c 1 -W 4 %s" % ADDR[dst], check=False)
    ssh(NORTH, "ping -c 1 -W 4 %s" % ADDR[SOUTH], check=False)

    pair = wires((NORTH, SOUTH))
    try:
        step("act 1: a bent pipe, north to south through the ground")
        rx0, _, _ = ground()
        cross(pair, NORTH, SOUTH, 950, 1400, "through the gateways")
        rx1, _, _ = ground()
        story("      bytes gw1 gave the ground meanwhile: %d" % (rx1 - rx0))
        story()
        story("    The satellite sends down what it receives: north up and")
        story("    down to gw1, the ground to gw2, up and down to south, and")
        story("    the reply the same way back: four crossings each way.")
        if rx1 - rx0 < 5 * 98:
            failed("through the gateways: gw1 gave the ground %d bytes, "
                   "the five echo requests at least wanted" % (rx1 - rx0))
        hold()

        step("act 2: on board switching, north to south in two crossings")
        run("cloonix cli %s cnf %s fwd_mode=ip rtn_mode=ip" % (NET, SAT), check=False)
        time.sleep(2)
        rx0, ob1, ob2 = ground()
        cross(pair, NORTH, SOUTH, 480, 750, "switched on board")
        rx1, ob1b, ob2b = ground()
        story("      bytes gw1 gave the ground: %d; frames switched on "
              "board from spot 1: %d, from spot 2: %d"
              % (rx1 - rx0, ob1b - ob1, ob2b - ob2))
        story()
        story("    The satellite decodes the burst of north, finds the mac")
        story("    of south behind st2 of spot 2, and sends it down in the")
        story("    beam of the south: half the delay, no gateway, nothing on")
        story("    the ground. The gateways still give the slots and the")
        story("    modcods: the logon, the SAC and the TTP go through them.")
        if rx1 - rx0 >= 5 * 98 or ob1b - ob1 < 5 or ob2b - ob2 < 5:
            failed("on board: %d bytes on the ground, %d and %d frames "
                   "switched; none on the ground and five each way wanted"
                   % (rx1 - rx0, ob1b - ob1, ob2b - ob2))
        hold()

        step("act 3: the gateway of the south over a link between satellites")
        run("cloonix cli %s cnf %s gw2 isl=on" % (NET, SAT), check=False)
        run("cloonix cli %s cnf %s isl_delay=40" % (NET, SAT), check=False)
        time.sleep(2)
        loss_n, rtt_n = pings(HUB, NORTH)
        loss_s, rtt_s = pings(HUB, SOUTH)
        n = sum(rtt_n) / len(rtt_n) if rtt_n else 0
        s = sum(rtt_s) / len(rtt_s) if rtt_s else 0
        story("      hub to north %.0f ms, hub to south %.0f ms" % (n, s))
        story()
        story("    Every frame between gw2 and the terminals of its spot")
        story("    takes the link between the satellites, 40 ms each way:")
        story("    80 ms more to the south.")
        if loss_n or loss_s or not 40 <= s - n <= 160:
            failed("isl: hub to north %.0f ms, to south %.0f ms, %s%% and "
                   "%s%% loss; 80 ms more to the south wanted"
                   % (n, s, loss_n, loss_s))
        cross(pair, NORTH, SOUTH, 480, 750, "switched on board, isl on")
        story("    North to south is switched on board: the link between")
        story("    the satellites is not on its way.")
        hold()
    finally:
        for w in pair:
            w.stop()
    run("cloonix cli %s cnf %s gw2 isl=off" % (NET, SAT), check=False)

    story("""
The sat is left in place, switching on board. Things to try:

  the satellite regenerating the BBFrames without switching them, the
  frames of north to south through the ground again:
cloonix cli %s cnf %s fwd_mode=bbframe rtn_mode=bbframe

  a fade on the uplink of north, its bursts lost at the satellite and
  counted in its rtn_lost:
cloonix cli %s cnf %s st1 fade_up=30
cloonix cli %s cnf %s show

  north moved into the beam of the south:
cloonix cli %s cnf %s st1 spot=2
""" % (NET, SAT, NET, SAT, NET, SAT, NET, SAT))

if __name__ == "__main__":
    guarded(main, list(ALL) + [SAT])
