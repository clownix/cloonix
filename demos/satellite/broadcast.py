#!/usr/bin/env python3
r"""broadcast - one programme sent once, every home of the beam receiving.

    ./broadcast.py [net]           the net defaults to nemo

One sat, a gateway and four terminals; a studio behind the gateway, a
home behind each terminal; one subnet across the satellite::

                          studio 10.0.0.1
                             |
                           lan_gw
                             |
                             G1
                        [ sat sat1 ]
                       T1  T2  T3  T4
                      /    |    |    \
                lan_st1 lan_st2 lan_st3 lan_st4
                   |       |       |       |
                 home1   home2   home3   home4
                  .11     .12     .13     .14

A satellite 35 786 km up sees a third of the Earth: a frame the gateway
sends up comes down on every dish of the beam at once. A television
channel, a radio, a software update for a thousand shops are sent once
and received by all; a network of cables carries one copy per home.

  ACT 1  the studio broadcasts twenty packets of its programme: the
         gateway takes them once from its lan, each home receives the 20.
  ACT 2  the same programme sent home by home: four copies of each
         packet, four times the bytes taken by the gateway.
  ACT 3  a storm over home4: its modcod falls; a frame for all leaves in
         the lowest modcod of the beam, and every home still receives.
  ACT 4  a deeper storm: home4 is under the threshold of the most robust
         modcod and receives nothing; the three others receive all.

Image: trixie
Size:  5 containers, 5 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The broadcast echo requests of the studio, on the wire of a home:

    cloonix cli nemo cnf home1 eth0 sniff=on
    cloonix cli nemo sniff home1 eth0 --dump icmp

  Each request reaches every home a quarter of a second after it left the
  studio, two crossings of 125 ms; no home answers a ping sent to the
  broadcast address. The satellite itself, every BBFrame and its modcod:

    cloonix cli nemo cnf sat1 sniff=on
    cloonix cli nemo sniff sat1 --count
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
    guarded, hold, in_parallel, item_show, num, place, run, ssh, step,
    story)
from satlib import logged_on, wires

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
Arthur C. Clarke proposed in October 1945 three relays 35 786 km up, turning
with the Earth and covering it whole. Early Bird opened the first commercial
service across the Atlantic in 1965. The DVB Project wrote DVB-S in 1994, for
the dish of each home, and DVB-S2 in 2003.

Today: one transmission per channel reaches every dish of a continent, and
software, films and files go the same way.
"""

STUDIO = "studio"
HOMES = ("home1", "home2", "home3", "home4")
ALL = (STUDIO,) + HOMES
SAT = "sat1"
TERMS = ("st1", "st2", "st3", "st4")
LAN_GW = "lan_gw"
ADDR = {STUDIO: "10.0.0.1", "home1": "10.0.0.11", "home2": "10.0.0.12",
        "home3": "10.0.0.13", "home4": "10.0.0.14"}
WIRING = {
    STUDIO: [(0, LAN_GW, "10.0.0.1/24")],
    "home1": [(0, "lan_st1", "10.0.0.11/24")],
    "home2": [(0, "lan_st2", "10.0.0.12/24")],
    "home3": [(0, "lan_st3", "10.0.0.13/24")],
    "home4": [(0, "lan_st4", "10.0.0.14/24")],
}
GATEWAY = {}
ATTACH = (("gw1", LAN_GW), ("st1", "lan_st1"), ("st2", "lan_st2"),
          ("st3", "lan_st3"), ("st4", "lan_st4"))
BROADCAST = "10.0.0.255"
COUNT = 20
SIZE = 1000
FRAME = SIZE + 42                   # icmp data, headers icmp ip ethernet

LAYOUT = {
    STUDIO: (0, -260),
    LAN_GW: (0, -170),
    SAT: (0, -60),
    "lan_st1": (-330, 60),
    "lan_st2": (-110, 60),
    "lan_st3": (110, 60),
    "lan_st4": (330, 60),
    "home1": (-330, 160),
    "home2": (-110, 160),
    "home3": (110, 160),
    "home4": (330, 160),
}

ETHS = {
    (STUDIO, "eth0"): 180,
    (SAT, "gw1"): 0,
    (SAT, "st1"): 250,
    (SAT, "st2"): 223,
    (SAT, "st3"): 137,
    (SAT, "st4"): 110,
    ("home1", "eth0"): 0,
    ("home2", "eth0"): 0,
    ("home3", "eth0"): 0,
    ("home4", "eth0"): 0,
}

def heard(taps):
    """The echo requests each home received, by home."""
    out = {}
    for t in taps:
        with t.lock:
            out[t.node] = len(t.seen)
    return out

def table(counts, what):
    story()
    story("      %-28s %s" % ("", "  ".join("%5s" % h for h in HOMES)))
    story("      %-28s %s" % (what, "  ".join("%5d" % counts.get(h, 0)
                                             for h in HOMES)))
    story()

def tx_bytes():
    """Bytes the gateway took from its lan since the sat was made."""
    return num(item_show(SAT).get("gw1"), "tx_bytes")

def broadcast(taps):
    """COUNT broadcast pings of the studio, what each home received."""
    for t in taps:
        t.clear()
    ssh(STUDIO, "ping -b -c %d -i 0.2 -s %d -W 1 %s"
        % (COUNT, SIZE, BROADCAST), check=False)
    time.sleep(2)
    return heard(taps)

def unicast(home):
    ssh(STUDIO, "ping -c %d -i 0.2 -s %d -W 4 %s"
        % (COUNT, SIZE, ADDR[home]), check=False)

def modcods(what):
    state = item_show(SAT)
    story()
    for st, h in zip(TERMS, HOMES):
        story("      %s %-6s fwd_cn=%-6s modcod=%s"
              % (st, h, field(state[st], "fwd_cn"),
                 field(state[st], "modcod")))
    story()
    story("    %s" % what)
    return state

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
                       studio 10.0.0.1
                          |
                        [sat1]
               /       |       |       \\
            home1    home2   home3    home4
             .11      .12     .13      .14

    A gateway at the studio, a terminal at each home, the satellite
    125 ms from each station: one subnet across, as across a switch.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("five containers, the sat, its lans")
    build(rootfs)
    r = run("cloonix cli %s add sat %s gateways=1 terminals=4" % (NET, SAT), check=False)
    if r.returncode:
        sys.exit("add sat %s refused: %s"
                 % (SAT, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, SAT, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (SAT, side, lan, (r.stdout + r.stderr).strip()))
    logged_on(SAT, TERMS)
    story("    The four terminals logged on with the gateway.")
    for h in HOMES:
        ssh(STUDIO, "ping -c 1 -W 4 %s" % ADDR[h], check=False)
    taps = wires(HOMES)
    if not taps:
        sys.exit("the wires of the homes could not be sniffed")
    try:
        step("act 1: one broadcast, every home receiving")
        before = tx_bytes()
        got = broadcast(taps)
        once = tx_bytes() - before
        table(got, "echo requests received")
        story("      bytes the gateway took from its lan: %d, %d packets "
              "of %d bytes" % (once, COUNT, FRAME))
        story()
        story("    The studio sent each packet once; the gateway put it in")
        story("    a BBFrame for all, and the satellite brought it down on")
        story("    the four dishes at once.")
        if any(got[h] != COUNT for h in HOMES):
            failed("broadcast: %s, %d each wanted" % (got, COUNT))
        if not COUNT * FRAME <= once <= 1.2 * COUNT * FRAME:
            failed("broadcast: the gateway took %d bytes, %d wanted"
                   % (once, COUNT * FRAME))
        hold()

        step("act 2: the same programme sent home by home")
        for t in taps:
            t.clear()
        before = tx_bytes()
        in_parallel(unicast, list(HOMES), "unicast")
        time.sleep(2)
        got = heard(taps)
        four = tx_bytes() - before
        table(got, "echo requests received")
        story("      bytes the gateway took from its lan: %d, %.1f times "
              "the broadcast" % (four, four / float(once)))
        story()
        story("    One copy per home: the satellite carried four times the")
        story("    bytes for the same twenty packets of programme.")
        if any(got[h] != COUNT for h in HOMES):
            failed("unicast: %s, %d each wanted" % (got, COUNT))
        if not 3.6 * once <= four <= 4.4 * once:
            failed("unicast: %d bytes, four times %d wanted" % (four, once))
        hold()

        step("act 3: a storm over home4, every home still receiving")
        run("cloonix cli %s cnf %s st4 fade_down=12" % (NET, SAT), check=False)
        time.sleep(3)
        state = modcods("home4 reports its c/n in its SAC each second; the "
                        "gateway lowers its modcod.")
        if field(state["st4"], "modcod") != "8PSK-2/3":
            failed("fade_down=12: st4 in %s, 8PSK-2/3 wanted"
                   % field(state["st4"], "modcod"))
        got = broadcast(taps)
        table(got, "echo requests received")
        if any(got[h] != COUNT for h in HOMES):
            failed("storm: %s, %d each wanted" % (got, COUNT))
        else:
            story("    A frame for all leaves in the lowest modcod of the beam,")
            story("    8PSK-2/3 now, which home4 decodes: the whole beam pays")
            story("    the rate of the weakest dish, and every home receives.")
            hold()

        step("act 4: a deeper storm, home4 under every threshold")
        run("cloonix cli %s cnf %s st4 fade_down=25" % (NET, SAT), check=False)
        time.sleep(3)
        modcods("Under -2.35 dB, the threshold of QPSK-1/4, nothing is "
                "decoded at home4.")
        got = broadcast(taps)
        table(got, "echo requests received")
        if [got[h] for h in HOMES] != [COUNT] * 3 + [0]:
            failed("outage: %s, %d %d %d 0 wanted"
                   % (got, COUNT, COUNT, COUNT))
        else:
            story("    home4 loses the programme; the three other homes, in")
            story("    clear sky, receive it whole.")
            hold()
    finally:
        for t in taps:
            t.stop()
    run("cloonix cli %s cnf %s st4 fade_down=0" % (NET, SAT), check=False)

    story("""
The sat is left in place, clear sky. Things to try:

  a part of the carrier in a fixed modcod, as television is sent, whatever
  the c/n of the dishes: the frames of dscp EF in QPSK-1/2, modcod 4:
cloonix cli %s cnf %s gw1 vcm=4:30:ef dscp=on
cloonix cli %s ssh studio "ping -b -Q 0xb8 -c 20 -i 0.2 %s"

  a storm that comes and goes in 20 s over home4, its modcod following:
cloonix cli %s cnf %s st4 fade_down=tri:20000:14
cloonix cli %s cnf %s show

  the satellite captured, every BBFrame with its modcod, in the webshark
  of the sat on the canvas:
cloonix cli %s cnf %s sniff=on
""" % (NET, SAT, NET, BROADCAST, NET, SAT, NET, SAT, NET, SAT))

if __name__ == "__main__":
    guarded(main, list(ALL) + [SAT])
