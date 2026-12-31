#!/usr/bin/env python3
r"""rain - a storm over one terminal, the modcod following the c/n.

    ./rain.py [net]                the net defaults to nemo

One sat, a gateway and two terminals; a base behind the gateway, a
village in clear sky and a village under a storm; one subnet across::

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
                     sunny          rainy
                   10.0.0.11      10.0.0.12

Rain absorbs the radio waves of the Ku and Ka bands: under a storm the
carrier to noise ratio, c/n, of a dish falls by 10 dB and more. DVB-S2
gives each terminal the modcod its c/n allows, adaptive coding and
modulation, ACM: the terminal reports its c/n every second in its SAC,
the gateway picks the modcod, the satellite is a quarter of a second
away. The figures of this demo are those of a sat at 20 dB of c/n on
each link.

  ACT 1  clear sky: both villages in 32APSK-9/10, 16.99 dB end to end.
  ACT 2  a storm cell crosses rainy, 0 to 14 dB in 10 s and back, no
         margin: the modcod follows 0.5 to 1.5 s late, the frames sent in
         a modcod the fading c/n no longer carries are lost; sunny keeps
         its modcod and loses nothing.
  ACT 3  the same storm with fwd_margin=3: the modcod chosen 3 dB under
         the reported c/n, no frame lost, a lower rate in clear sky.
  ACT 4  a storm too deep: 25 dB, under the threshold of the most robust
         modcod, the link of rainy is down until the rain stops.

Image: trixie
Size:  3 containers, 3 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The echo requests of the base on the wire of rainy, a gap in their
  sequence numbers for each frame lost in the storm:

    cloonix cli nemo cnf rainy eth0 sniff=on
    cloonix cli nemo sniff rainy eth0 --dump icmp

  The losses on the satellite, each BBFrame under its threshold, in red
  in the webshark of the sat with the filter sat.verdict != 0:

    cloonix cli nemo cnf sat1 sniff=on
"""
import os
import re
import sys
import threading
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
from satlib import logged_on

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
Rain takes a few dB from a satellite link at 12 GHz, ten and more at 20. NASA
launched ACTS in 1993 to try these high bands. With DVB-S2, in 2005, each
terminal reports its signal and the gateway sends it the modcod that this
signal reads.

Today: the broadband satellites work so. A terminal under a storm goes slower,
its neighbours do not, and the operators sell an availability, the share of
the year a link stays up.
"""

BASE, SUNNY, RAINY = "base", "sunny", "rainy"
ALL = (BASE, SUNNY, RAINY)
SAT = "sat1"
LAN_GW, LAN_1, LAN_2 = "lan_gw", "lan_st1", "lan_st2"
WIRING = {
    BASE: [(0, LAN_GW, "10.0.0.1/24")],
    SUNNY: [(0, LAN_1, "10.0.0.11/24")],
    RAINY: [(0, LAN_2, "10.0.0.12/24")],
}
GATEWAY = {}
ADDR = {BASE: "10.0.0.1", SUNNY: "10.0.0.11", RAINY: "10.0.0.12"}
ATTACH = (("gw1", LAN_GW), ("st1", LAN_1), ("st2", LAN_2))
STORM = "tri:20000:14"
PINGS = 100                          # 5 a second, the period of STORM

LAYOUT = {
    BASE: (-320, 0),
    LAN_GW: (-160, 0),
    SAT: (0, 0),
    LAN_1: (160, -90),
    LAN_2: (160, 90),
    SUNNY: (320, -90),
    RAINY: (320, 90),
}

ETHS = {
    (BASE, "eth0"): 90,
    (SAT, "gw1"): 270,
    (SAT, "st1"): 61,
    (SAT, "st2"): 119,
    (SUNNY, "eth0"): 270,
    (RAINY, "eth0"): 270,
}

class Pinger(threading.Thread):
    """PINGS pings of the base to a village, 5 a second, in the
    background: the loss in percent once joined."""

    def __init__(self, dst):
        threading.Thread.__init__(self, daemon=True)
        self.dst, self.out = dst, ""
        self.start()

    def run(self):
        self.out = ssh(BASE, "ping -c %d -i 0.2 -W 2 %s"
                       % (PINGS, ADDR[self.dst]), check=False)

    def loss(self):
        self.join(PINGS * 0.2 + 60)
        m = re.search(r"(\d+)% packet loss", self.out)
        return int(m.group(1)) if m else 100

def storm(what):
    """The storm over rainy for one period, the state every 2 s; the
    frames rainy lost, the losses of the pings of each village."""
    lost0 = num(item_show(SAT).get("st2"), "fwd_lost")
    run("cloonix cli %s cnf %s st2 fade_down=%s" % (NET, SAT, STORM), check=False)
    p_rainy, p_sunny = Pinger(RAINY), Pinger(SUNNY)
    story()
    story("      %5s  %-9s %-12s %-9s %-12s" % ("time", "rainy c/n",
                                               "rainy modcod", "lost",
                                               "sunny modcod"))
    t0 = time.time()
    for k in range(10):
        time.sleep(max(0, t0 + 2 * (k + 1) - time.time()))
        state = item_show(SAT)
        story("      %3d s  %-9s %-12s %-9d %-12s"
              % (2 * (k + 1), field(state["st2"], "fwd_cn"),
                 field(state["st2"], "modcod"),
                 num(state["st2"], "fwd_lost") - lost0,
                 field(state["st1"], "modcod")))
    loss_rainy, loss_sunny = p_rainy.loss(), p_sunny.loss()
    run("cloonix cli %s cnf %s st2 fade_down=0" % (NET, SAT), check=False)
    lost = num(item_show(SAT).get("st2"), "fwd_lost") - lost0
    story()
    story("      %s: %d BBFrames lost by rainy; pings lost: rainy %d%%, "
          "sunny %d%%" % (what, lost, loss_rainy, loss_sunny))
    story()
    return lost, loss_rainy, loss_sunny

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
                 base 10.0.0.1
                  |
              [ sat1 ]
              /      \\
          sunny      rainy
       10.0.0.11   10.0.0.12

    A gateway at the base, a terminal at each village, the satellite
    125 ms from each station; a storm will cross rainy alone.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("three containers, the sat, their lans")
    build(rootfs)
    r = run("cloonix cli %s add sat %s gateways=1 terminals=2" % (NET, SAT), check=False)
    if r.returncode:
        sys.exit("add sat %s refused: %s"
                 % (SAT, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, SAT, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (SAT, side, lan, (r.stdout + r.stderr).strip()))

    step("act 1: clear sky, both villages in 32APSK-9/10")
    logged_on(SAT, ("st1", "st2"))
    for v in (SUNNY, RAINY):
        ssh(BASE, "ping -c 1 -W 4 %s" % ADDR[v], check=False)
    time.sleep(2)
    state = item_show(SAT)
    story()
    for st, v in (("st1", SUNNY), ("st2", RAINY)):
        story("      %s %-6s fwd_cn=%-6s modcod=%s"
              % (st, v, field(state[st], "fwd_cn"),
                 field(state[st], "modcod")))
    story()
    story("    20 dB on the uplink of the gateway, 20 dB on the downlink of")
    story("    a village: 16.99 dB end to end, the c/n of 32APSK-9/10,")
    story("    4.45 bits a symbol, 178 Mbit/s of the 40 Msymbol/s carrier.")
    loss, _ = pings(BASE, RAINY)
    if loss:
        failed("clear sky: rainy lost %d%% of the pings" % loss)
    hold()

    step("act 2: a storm cell over rainy, no margin")
    lost, loss_rainy, loss_sunny = storm("no margin")
    if lost < 5 or loss_rainy < 5 or loss_sunny:
        failed("no margin: %d BBFrames lost, pings lost rainy %d%% sunny "
               "%d%%; frames of rainy lost and none of sunny wanted"
               % (lost, loss_rainy, loss_sunny))
    else:
        story("    The SAC of each second, a quarter of a second to the")
        story("    gateway and a quarter of a second for the frames to come")
        story("    down: while the fade deepens, the c/n of a frame is under")
        story("    the threshold of the modcod chosen from an older report.")
        story("    As the rain stops, the c/n is above it, nothing is lost.")
        hold()

    step("act 3: the same storm, fwd_margin=3")
    run("cloonix cli %s cnf %s fwd_margin=3" % (NET, SAT), check=False)
    time.sleep(3)
    state = item_show(SAT)
    story()
    story("      clear sky, fwd_margin=3: sunny %s, rainy %s"
          % (field(state["st1"], "modcod"), field(state["st2"], "modcod")))
    story()
    lost, loss_rainy, loss_sunny = storm("fwd_margin=3")
    if lost or loss_rainy or loss_sunny:
        failed("fwd_margin=3: %d BBFrames lost, pings lost rainy %d%% "
               "sunny %d%%; none wanted" % (lost, loss_rainy, loss_sunny))
    else:
        story("    The modcod is chosen 3 dB under the reported c/n: the fade")
        story("    grows 1.4 dB a second, the report is never 3 dB late.")
        story("    No frame lost, and in clear sky 32APSK-4/5, 158 Mbit/s in")
        story("    place of 178: the price of the margin.")
        hold()

    step("act 4: a storm too deep, the link down")
    run("cloonix cli %s cnf %s st2 fade_down=25" % (NET, SAT), check=False)
    time.sleep(3)
    loss, _ = pings(RAINY, BASE)
    state = item_show(SAT)
    story("      rainy fwd_cn=%s modcod=%s"
          % (field(state["st2"], "fwd_cn"), field(state["st2"], "modcod")))
    story()
    story("    Under -2.35 dB, the threshold of QPSK-1/4, the most robust")
    story("    modcod: rainy decodes nothing, the link is down.")
    if loss != 100:
        failed("fade_down=25: %d%% of the pings lost, all wanted" % loss)
    run("cloonix cli %s cnf %s st2 fade_down=0" % (NET, SAT), check=False)
    time.sleep(3)
    ssh(RAINY, "ping -c 2 -W 4 %s" % ADDR[BASE], check=False)
    loss, _ = pings(RAINY, BASE)
    if loss:
        failed("clear sky again: %d%% of the pings lost" % loss)
    else:
        story("    The rain stopped: the link is back.")
        hold()
    run("cloonix cli %s cnf %s fwd_margin=0" % (NET, SAT), check=False)

    story("""
The sat is left in place, clear sky, no margin. Things to try:

  a SAC every 100 ms in place of 1 s, the modcod closer to the storm:
cloonix cli %s cnf %s sync=100
cloonix cli %s cnf %s st2 fade_down=tri:20000:14
cloonix cli %s cnf %s show

  a storm of 12 dB 2 s in every 10 s, the fade of a passing shower:
cloonix cli %s cnf %s st2 fade_down=onoff:2000:8000:12

  the losses in the webshark of the sat, filter sat.verdict != 0:
cloonix cli %s cnf %s sniff=on
""" % (NET, SAT, NET, SAT, NET, SAT, NET, SAT, NET, SAT))

if __name__ == "__main__":
    guarded(main, list(ALL) + [SAT])
