#!/usr/bin/env python3
r"""ptp_bmca - PTP: the clocks of a lan elect their grandmaster.

    ./ptp_bmca.py [net]     the net defaults to nemo

The Precision Time Protocol, IEEE 1588, gives a lan one reference clock,
the grandmaster, and every other clock measures its offset to it. No one
configures who is the grandmaster: each clock announces its qualities in
ANNOUNCE messages and all run the same Best Master Clock Algorithm on what
they hear: priority1 first, then class, accuracy, variance, priority2, and
the clock identity last, the smallest winning. Three clocks running ptp4l
of linuxptp; the demo reads their choice with pmc, the management client,
changes a priority, then stops the winner.
https://linuxptp.nwtime.org

    c1 10.0.0.1 ---+
    c2 10.0.0.2 ---+--- lan1      ptp4l: UDP over IPv4, software timestamps
    c3 10.0.0.3 ---+

  ACT 1  the three at priority1 128: the clock of smallest identity wins.
  ACT 2  the clock of greatest identity set to priority1 100: it wins.
  ACT 3  its ptp4l stopped: three ANNOUNCE intervals of silence, and the
         two left elect the smaller of their identities.

Image: housekeeping_trixie (linuxptp)
Size:  3 containers, 1 lan

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf c1 eth0 sniff=on
    cloonix cli nemo sniff c1 eth0 --dump "udp port 320"

  An ANNOUNCE of the grandmaster, to 224.0.1.129 port 320: its priority1,
  its clock class and accuracy, its identity, the fields the algorithm
  compares. Its webshark: ptp.v2.messagetype == 0x0b.

Important
  ptp4l runs with free_running 1: it measures, it does not steer, the
  clock of a container being the clock of its host. A clock that does not
  steer never locks, and its port stays UNCALIBRATED where a steering one
  would say SLAVE.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, hklib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, in_parallel, ssh, step, story
from hklib import (
    gm_of, identity_of, opening, pmc, proof, ptp4l_up, until, verdict)

HISTORY = """\
IEEE 1588 came out in 2002, John Eidson of Agilent its chair, to give
measuring instruments on a lan a common time to the microsecond; its
version 2, 2008, is the PTP of telecom, power grids and trading floors.
linuxptp, started by Richard Cochran in 2011 with the PTP clock support of
the Linux kernel, is its implementation on Linux.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "ptp4l pmc"

C1, C2, C3 = "c1", "c2", "c3"
ALL = (C1, C2, C3)
WIRING = {
    C1: [(0, "lan1", "10.0.0.1/24")],
    C2: [(0, "lan1", "10.0.0.2/24")],
    C3: [(0, "lan1", "10.0.0.3/24")],
}
GATEWAY = {}
LAYOUT = {C1: (-260, 40), C2: (-260, 200), "lan1": (0, 120),
          C3: (260, 120)}
ETHS = {(C1, "eth0"): 120, (C2, "eth0"): 60, (C3, "eth0"): 270}
CARD = r"""
    c1, c2, c3 -- lan1     ptp4l on each
  The grandmaster elected by the clocks: priority, then identity.
"""


def choices(nodes):
    """{node: (grandmaster, port state)}"""
    return dict((n, gm_of(n)) for n in nodes)


def show(got, ids):
    names = dict((v, k) for k, v in ids.items())
    proof("pmc, GET PARENT_DATA_SET and GET PORT_DATA_SET of each:",
          "\n".join("%s follows %s (%s), its port %s"
                    % (n, gm, names.get(gm, "?"), state)
                    for n, (gm, state) in sorted(got.items())))


def agreed(nodes, gm, ids):
    """All nodes follow gm, its port MASTER, the others not."""
    got = choices(nodes)
    owner = [n for n, i in ids.items() if i == gm][0]
    return all(g == gm for g, _s in got.values()) and \
        got[owner][1] == "MASTER" and \
        all(s in ("UNCALIBRATED", "SLAVE") for n, (_g, s) in got.items()
            if n != owner)


def main():
    opening()

    step("act 1: ptp4l on the three, all at priority1 128")
    in_parallel(ptp4l_up, list(ALL), "ptp4l")
    ids = dict((n, identity_of(n)) for n in ALL)
    proof("the clock identities, from GET DEFAULT_DATA_SET:",
          "\n".join("%s %s" % (n, ids[n]) for n in ALL))
    first = min(ids.values())
    ok1 = until(lambda: agreed(ALL, first, ids), 20, 1)
    show(choices(ALL), ids)
    hold()

    step("act 2: the greatest identity at priority1 100")
    last = max(ALL, key=lambda n: ids[n])
    ptp4l_up(last, priority1=100)
    ok2 = until(lambda: agreed(ALL, ids[last], ids), 20, 1)
    show(choices(ALL), ids)
    proof("%s, GET PARENT_DATA_SET, the priority it won with:" % C1,
          "\n".join(l.strip() for l in pmc(C1, "GET PARENT_DATA_SET")
                    .split("\n") if "grandmaster" in l))
    hold()

    step("act 3: the ptp4l of %s stopped" % last)
    ssh(last, "pkill -x ptp4l")
    left = [n for n in ALL if n != last]
    second = min(ids[n] for n in left)
    ok3 = until(lambda: agreed(left, second, ids), 20, 1)
    show(choices(left), ids)
    hold()

    follower = max(left, key=lambda n: ids[n])
    verdict([("priority1 alike: the smallest identity is grandmaster", ok1),
             ("priority1 100: %s is grandmaster" % last, ok2),
             ("%s gone: the two left elect the smaller identity" % last,
              ok3)])
    story("""
the network is left up. Things to try:

what a clock measures: its offset to the grandmaster, the path delay
cloonix cli %s ssh %s "pmc -u -b 0 'GET CURRENT_DATA_SET'"
the log of ptp4l: the state changes, the elections
cloonix cli %s ssh %s "cat /var/log/ptp4l.log"
""" % (NET, follower, NET, follower))


main()
