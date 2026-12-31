#!/usr/bin/env python3
r"""lldp_moved - a box shut down, a cable moved: what LLDP knows, and when.

    ./lldp_moved.py [net]     the net defaults to nemo

An LLDP neighbour is kept for the time-to-live of its last frame,
tx-interval times tx-hold, 2 s times 4 here. A box that stops cleanly says
goodbye: a shutdown LLDPDU, a time-to-live of zero, and its neighbours
forget it at once. A cable pulled says nothing: the switch keeps the stale
entry until its time-to-live runs out, while the switch at the new end
learns the box at its next frame. The table of a switch is a picture a few
seconds old, and the demo measures how old.
https://lldpd.github.io/usage.html

    h1 -- lana -- s1 eth0
    h2 -- lanb -- s1 eth1      then: h2 -- lanc -- s2 eth0

  ACT 1  lldpd on the four, a frame every 2 s: s1 hears h1 on eth0, h2 on
         eth1; s2 hears nobody.
  ACT 2  lldpd of h1 stopped: its shutdown LLDPDU, s1 forgets h1 at once.
  ACT 3  the cable of h2 moved from lanb to lanc: s2 learns h2 in a
         couple of seconds, s1 keeps h2 on eth1 until its time-to-live of
         8 s runs out.

Image: housekeeping_trixie (lldpd)
Size:  4 containers, 3 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf h1 eth0 sniff=on
    cloonix cli nemo sniff h1 eth0 --dump "not ip and not ip6 and not arp"

  The last frame of h1, ethertype 0x88cc: chassis id, port id, and a time
  to live of 0, nothing else. Its webshark: lldp.time_to_live == 0.

Important
  lldpd drops its privileges to the user _lldpd: with the single uid
  mapping of a toy it cannot, see setup.sh.
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, hklib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, in_parallel, needs_subuid, run, ssh, step, story
from hklib import lldpd_up, neighbours, opening, proof, say, until, verdict

HISTORY = """\
The time-to-live and the shutdown frame are in 802.1AB since its first
edition, 2005: a neighbour table must forget by itself, a box going away
may say so. lldpd, of Vincent Bernat, sends that frame when it is stopped.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "lldpd lldpcli"

S1, S2, H1, H2 = "s1", "s2", "h1", "h2"
ALL = (S1, S2, H1, H2)
WIRING = {
    S1: [(0, "lana", None), (1, "lanb", None)],
    S2: [(0, "lanc", None)],
    H1: [(0, "lana", None)],
    H2: [(0, "lanb", None)],
}
GATEWAY = {}
LAYOUT = {H1: (-300, 40), "lana": (-150, 40), S1: (0, 100),
          "lanb": (-150, 200), H2: (-300, 200), "lanc": (150, 280),
          S2: (300, 280)}
ETHS = {(S1, "eth0"): 300, (S1, "eth1"): 240, (S2, "eth0"): 270,
        (H1, "eth0"): 90, (H2, "eth0"): 90}
CARD = r"""
    h1 -- s1 -- h2      then h2 moved to s2
  A goodbye is heard at once; a pulled cable, at the end of a TTL.
"""


def table(node):
    return [(local, name) for local, name, _p, _i, _c, _v in neighbours(node)]


def show(node):
    proof("%s hears:" % node, "\n".join("%s: %s" % r for r in table(node))
          or "nobody")


def timed(test, timeout):
    """Seconds until test() holds, None at the timeout."""
    start = time.time()
    if until(test, timeout, 0.5):
        return round(time.time() - start, 1)
    return None


def main():
    opening()
    needs_subuid()

    step("act 1: lldpd on the four")
    in_parallel(lldpd_up, list(ALL), "lldpd")
    until(lambda: len(table(S1)) == 2, 15, 1)
    first = table(S1)
    show(S1)
    show(S2)
    hold()

    step("act 2: lldpd of h1 stopped")
    ssh(H1, "pkill -x lldpd")
    gone = timed(lambda: ("eth0", H1) not in table(S1), 6)
    say("s1 forgot h1 after %s s" % gone)
    lldpd_up(H1)
    hold()

    step("act 3: the cable of h2 moved from lanb to lanc")
    run("cloonix cli %s unplug h2 eth0" % NET, check=False)
    moved = time.time()
    run("cloonix cli %s plug h2 eth0 lanc" % NET, check=False)
    stale_now = ("eth1", H2) in table(S1)
    learned = timed(lambda: ("eth0", H2) in table(S2), 10)
    say("s2 learned h2 after %s s" % learned)
    show(S1)
    forgot = timed(lambda: ("eth1", H2) not in table(S1), 15)
    if forgot is not None:
        forgot = round(time.time() - moved, 1)
    say("s1 forgot h2 %s s after the move" % forgot)
    show(S1)
    hold()

    verdict([("s1 hears h1 on eth0 and h2 on eth1",
              sorted(first) == [("eth0", H1), ("eth1", H2)]),
             ("h1 stopped: s1 forgets it within 3 s",
              gone is not None and gone <= 3),
             ("right after the move s1 still lists h2 on eth1", stale_now),
             ("s2 learns h2 within 5 s", learned is not None and learned <= 5),
             ("s1 forgets h2 between 4 and 12 s after the move",
              forgot is not None and 4 <= forgot <= 12)])
    story("""
the network is left up. Things to try:

a longer time-to-live: 30 s times 4, the default
cloonix cli %s ssh h2 "lldpcli configure lldp tx-interval 30"
cloonix cli %s ssh s2 "lldpcli show neighbors"
""" % (NET, NET))


main()
