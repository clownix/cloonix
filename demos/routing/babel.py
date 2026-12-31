#!/usr/bin/env python3
r"""babel - distance-vector routing that reroutes when a link comes and goes.

    ./babel.py [net]               the net defaults to nemo

A diamond: two disjoint paths between the same two routers, a host on each
end::

          +---- rt2 ----+
          |             |
   hA -- r1             r4 -- hB
          |             |
          +---- rt3 ----+

  Babel runs on r1 rt2 rt3 r4. There are two ways from r1 to r4; Babel picks
  one, and when it is cut it moves to the other with no static route and no
  operator.

  ACT 1  babel converges, hA reaches hB. r1 forwards to hB through one of
         the two middle routers.
  ACT 2  that middle router's far link is cut. Babel reroutes onto the other
         arm; hA keeps reaching hB after a short hiccup and r1's chosen path
         has changed.
  ACT 3  the link is restored and the far side stays reachable.

Image: babel_trixie (babeld)
Size:  6 containers, 5 lans

THE PACKET TO CATCH
-------------------
  Babel speaks UDP on port 6696 to a link-local multicast group:

    cloonix cli nemo cnf r1 eth1 sniff=on
    cloonix cli nemo sniff r1 eth1 --dump udp port 6696

  The packet to catch is the update r1 sends after ACT 2, retracting
  the route it lost and taking up the new one.

Important
  Nothing is baked into the image: babeld is installed, and the demo runs it
  on the router interfaces at run time with no configuration file at all.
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
    NET, erase_net, failed, guarded, hold, need_image, reached, run,
    sniffed, step, story, wait_answer, wait_said)

HISTORY = """\
Juliusz Chroboczek designed Babel around 2007; it is RFC 8966 now. Each router
keeps distances, as with the old RIP, but never makes a loop, on links that
come, go and vary, those of radio meshes above all.

Today: it routes community networks, and is the protocol the IETF chose for
the home; it ships in BIRD and FRR.
"""


CARD = r"""
          +---- rt2 ----+
          |             |
   hA -- r1             r4 -- hB
          |             |
          +---- rt3 ----+

  Two disjoint paths between r1 and r4. Babel chooses one and reroutes onto
  the other when it is cut -- no static route, no operator.
"""

def main():
    story(HISTORY)
    step("checking the net and the image")
    need_image("babel_trixie")
    story(CARD)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf hA x=-560 y=0
cloonix cli {NET} cnf r1 x=-300 y=0
cloonix cli {NET} cnf rt2 x=0 y=-190
cloonix cli {NET} cnf rt3 x=0 y=190
cloonix cli {NET} cnf r4 x=300 y=0
cloonix cli {NET} cnf hB x=560 y=0
cloonix cli {NET} cnf lh1 x=-430 y=0
cloonix cli {NET} cnf lu x=-150 y=-120
cloonix cli {NET} cnf lu2 x=150 y=-120
cloonix cli {NET} cnf ld x=-150 y=120
cloonix cli {NET} cnf ld2 x=150 y=120
cloonix cli {NET} cnf lh2 x=430 y=0
cloonix cli {NET} cnf hA eth0 angle=90
cloonix cli {NET} cnf r1 eth0 angle=270
cloonix cli {NET} cnf r1 eth1 angle=30
cloonix cli {NET} cnf r1 eth2 angle=150
cloonix cli {NET} cnf rt2 eth0 angle=210
cloonix cli {NET} cnf rt2 eth1 angle=120
cloonix cli {NET} cnf rt3 eth0 angle=300
cloonix cli {NET} cnf rt3 eth1 angle=30
cloonix cli {NET} cnf r4 eth0 angle=300
cloonix cli {NET} cnf r4 eth1 angle=150
cloonix cli {NET} cnf r4 eth2 angle=90
cloonix cli {NET} cnf hB eth0 angle=270
""")

    step("creating and cabling the six machines")
    run(f"""
cloonix cli {NET} add cnt hA eth=1 babel_trixie
cloonix cli {NET} add cnt r1 eth=3 babel_trixie
cloonix cli {NET} add cnt rt2 eth=2 babel_trixie
cloonix cli {NET} add cnt rt3 eth=2 babel_trixie
cloonix cli {NET} add cnt r4 eth=3 babel_trixie
cloonix cli {NET} add cnt hB eth=1 babel_trixie
cloonix cli {NET} plug hA eth0 lh1
cloonix cli {NET} plug r1 eth0 lh1
cloonix cli {NET} plug r1 eth1 lu
cloonix cli {NET} plug r1 eth2 ld
cloonix cli {NET} plug rt2 eth0 lu
cloonix cli {NET} plug rt2 eth1 lu2
cloonix cli {NET} plug rt3 eth0 ld
cloonix cli {NET} plug rt3 eth1 ld2
cloonix cli {NET} plug r4 eth0 lu2
cloonix cli {NET} plug r4 eth1 ld2
cloonix cli {NET} plug r4 eth2 lh2
cloonix cli {NET} plug hB eth0 lh2
""")
    wait_answer("hA")
    wait_answer("r1")
    wait_answer("rt2")
    wait_answer("rt3")
    wait_answer("r4")
    wait_answer("hB")
    run(f"""
cloonix cli {NET} ssh hA "ip addr add 10.0.1.10/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh hA "ip route add default via 10.0.1.1"
cloonix cli {NET} ssh r1 "ip addr add 10.0.1.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh r1 "ip addr add 10.0.2.1/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r1 "ip addr add 10.0.3.1/24 dev eth2 && ip link set dev eth2 up"
cloonix cli {NET} ssh rt2 "ip addr add 10.0.2.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh rt2 "ip addr add 10.0.4.2/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh rt3 "ip addr add 10.0.3.3/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh rt3 "ip addr add 10.0.5.3/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r4 "ip addr add 10.0.4.4/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh r4 "ip addr add 10.0.5.4/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r4 "ip addr add 10.0.6.4/24 dev eth2 && ip link set dev eth2 up"
cloonix cli {NET} ssh hB "ip addr add 10.0.6.10/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh hB "ip route add default via 10.0.6.4"
cloonix cli {NET} ssh r1 "sysctl -w net.ipv4.ip_forward=1 >/dev/null"
cloonix cli {NET} ssh rt2 "sysctl -w net.ipv4.ip_forward=1 >/dev/null"
cloonix cli {NET} ssh rt3 "sysctl -w net.ipv4.ip_forward=1 >/dev/null"
cloonix cli {NET} ssh r4 "sysctl -w net.ipv4.ip_forward=1 >/dev/null"
""")

    step("act 1: babel converges over the diamond")
    story()
    # babeld runs on every interface of a router, and announces only its
    # own addresses unless told: the lans too; -D daemon, its pid in a file
    run(f"""
cloonix cli {NET} ssh r1 "babeld -D -I /run/babeld.pid -C 'redistribute ip 10.0.0.0/8 le 24 allow' eth0 eth1 eth2"
cloonix cli {NET} ssh rt2 "babeld -D -I /run/babeld.pid -C 'redistribute ip 10.0.0.0/8 le 24 allow' eth0 eth1"
cloonix cli {NET} ssh rt3 "babeld -D -I /run/babeld.pid -C 'redistribute ip 10.0.0.0/8 le 24 allow' eth0 eth1"
cloonix cli {NET} ssh r4 "babeld -D -I /run/babeld.pid -C 'redistribute ip 10.0.0.0/8 le 24 allow' eth0 eth1 eth2"
""")
    for node in ("r1", "rt2", "rt3", "r4"):
        found, _ = wait_said(f'cloonix cli {NET} ssh {node} "test -f /run/babeld.pid && echo up"', "up", 20, every=1)
        if not found:
            sys.exit("babeld did not start on %s:\n%s" % (node, run(
                f'cloonix cli {NET} ssh {node} "tail -n 20 /var/log/syslog"', check=False).stdout))
    # converged once hA reaches hB
    found, _ = wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.0.6.10"', " 0% packet loss", 120)
    if not found:
        sys.exit("babel did not converge: hA never reached hB\n%s\n%s"
                 % (run(f'cloonix cli {NET} ssh r1 "ip -br addr; ip route; tail -n 30 /var/log/syslog"', check=False).stdout,
                    run(f'cloonix cli {NET} ssh r4 "ip route"', check=False).stdout))
    hop1 = run(f'cloonix cli {NET} ssh r1 "ip route get 10.0.6.10 2>/dev/null | head -1"', check=False).stdout.strip()
    story("    r1's chosen path to hB:")
    story("      %s" % hop1)
    story()
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 10.0.6.10"', check=False).stdout
    story("    hA -> hB:")
    story(r.strip())
    ok_after = reached(r)
    story()
    story("    Babel picked one of the two arms. Which one is not the point;")
    story("    that it picked without being told is.")
    hold()

    step("act 2: cut the chosen arm, watch babel move to the other")
    story()
    if "10.0.2.2" in hop1:
        # the arm of rt2 was chosen: r1 eth1 faces it, 10.0.4.2 its far end
        victim, eth, far = "rt2", "eth1", "10.0.4.2/24"
    else:
        victim, eth, far = "rt3", "eth2", "10.0.5.3/24"
    run(f"cloonix cli {NET} cnf r1 {eth} sniff=on")
    got = sniffed(f"cloonix cli {NET} sniff r1 {eth} --bytes udp port 6696",
                  lambda: (run(f'cloonix cli {NET} ssh {victim} "ip link set eth1 down"').stdout,
                           time.sleep(8))[0], settle=6.0)
    story("    %s far link down. Babel updates on r1's link to it:" % victim)
    if got is not None:
        story("      %d babel packet(s) while the route was withdrawn"
              % got["count"])
    story()
    found, _ = wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.0.6.10"', " 0% packet loss", 120)
    if not found:
        failed("babel did not reroute after the cut")
    hop2 = run(f'cloonix cli {NET} ssh r1 "ip route get 10.0.6.10 2>/dev/null | head -1"', check=False).stdout.strip()
    story("    r1's path to hB now:")
    story("      %s" % hop2)
    story()
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 10.0.6.10"', check=False).stdout
    story("    hA -> hB, still reachable over the other arm:")
    story(r.strip())
    ok_reroute = reached(r) and hop2 != hop1
    story()

    step("act 3: restore the link")
    story()
    run(f"""
cloonix cli {NET} ssh {victim} "ip link set eth1 up"
cloonix cli {NET} ssh {victim} "ip addr add {far} dev eth1"
""", check=False)
    wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.0.6.10"', " 0% packet loss", 120)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 10.0.6.10"', check=False).stdout
    story("    link back, hA -> hB:")
    story(r.strip())
    story()

    if not (ok_after and ok_reroute):
        failed("a check failed: after=%s reroute=%s"
               % (ok_after, ok_reroute))

    story(f"""
the network is left up. Things to try:

  the routes babel holds:
cloonix cli {NET} ssh r1 "ip route"

  catch a babel update by breaking a link by hand:
cloonix cli {NET} sniff r4 eth0 --dump udp port 6696
cloonix cli {NET} ssh rt2 "ip link set eth1 down"
""")

guarded(main, ["hA", "r1", "rt2", "rt3", "r4", "hB"])
