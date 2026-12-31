#!/usr/bin/env python3
r"""bird - the other routing daemon: OSPF the same, in a different program.

    ./bird.py [net]                the net defaults to nemo

Three routers in a line, each pair on its own lan, a host at each end::

  hA -- l1 -- r1 -- l2 -- r2 -- l3 -- r3 -- l4 -- hB
       .10   .1 .1      .2 .2      .3 .3     .10
              10.0.1     10.0.2     10.0.3

  hA 10.0.1.10          hB 10.0.4.10

Every rN runs BIRD speaking OSPF on its links between routers, so hA
reaches hB across three hops none was told of by hand.

  ACT 1  the routers up and addressed, no routing daemon: hA does not reach
         hB, the middle routers having no route to the far lans.
  ACT 2  bird starts on all three: the adjacencies form, the link-state
         database converges, every router has a route to every lan, and hA
         pings hB.
  ACT 3  the middle link r2--r3 cut: OSPF floods the change and, with no
         second path, the far side goes away; restored, the route comes
         back on its own.

Image: bird_trixie (bird2)
Size:  7 containers, 4 lans

THE PACKET TO CATCH
-------------------
  OSPF is IP protocol 89:

    cloonix cli nemo cnf r2 eth0 sniff=on
    cloonix cli nemo sniff r2 eth0 --dump ip proto 89

  Hellos every few seconds; the packet to catch is the LSA flooded the
  instant a link changes, in ACT 3.

Important
  bird is installed, its configuration written at run time. The frr demos
  of the routing area run the same OSPF in another program.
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
    NET, erase_net, failed, guarded, hold, need_image, put, run, step,
    story, Tap, wait_answer)

HISTORY = """\
BIRD began in 1998 as a student project at Charles University in Prague, by
Martin Mares, Pavel Machek and Ondrej Filip; CZ.NIC, the Czech domain
registry, has maintained it since 2009. It has a configuration language of its
own.

Today: it is the route server of most large internet exchanges, DE-CIX, AMS-IX
and LINX among them, with hundreds of BGP sessions in one program.
"""

CARD = r"""
    hA -- l1 -- r1 -- l2 -- r2 -- l3 -- r3 -- l4 -- hB
   10.0.1.10  .1 .1     .2 .2     .3 .3    10.0.4.10

  Three BIRD routers in a line. hA and hB are two hops apart at each end
  and three routers apart from each other; OSPF gives every router a route
  to every lan, so hA reaches hB with nothing configured by hand but the
  addresses on the wires.
"""

# The same file on the three routers: OSPF on the two links of each, the
# router id the address of its eth0. No router is told of the far lans,
# which is the whole point of a routing protocol.
BIRD_CONF = """\
log syslog all;
router id from "eth0";
protocol device { }
protocol direct { ipv4; }
protocol kernel {
    ipv4 { export all; };
    learn;
}
protocol ospf v2 {
    ipv4 { import all; export all; };
    area 0 {
    interface "eth0";
    interface "eth1";
    };
}
"""

# OSPF waits 40 s on a lan before electing its DR, then floods: the routes
# land close to a minute after bird starts.
def wait_hA_reaches_hB():
    for _ in range(50):
        if run(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.0.4.10"',
               check=False, quiet=True).returncode == 0:
            return True
        time.sleep(2)
    return False


def main():
    story(HISTORY)
    step("checking the server and the image")
    need_image("bird_trixie")
    erase_net()
    story(CARD)

    step("placing, creating and cabling the five machines")
    run(f"""
cloonix cli {NET} cnf hA x=-600 y=0
cloonix cli {NET} cnf l1 x=-450 y=0
cloonix cli {NET} cnf r1 x=-300 y=0
cloonix cli {NET} cnf l2 x=-150 y=0
cloonix cli {NET} cnf r2 x=0 y=0
cloonix cli {NET} cnf l3 x=150 y=0
cloonix cli {NET} cnf r3 x=300 y=0
cloonix cli {NET} cnf l4 x=450 y=0
cloonix cli {NET} cnf hB x=600 y=0
cloonix cli {NET} cnf hA eth0 angle=90
cloonix cli {NET} cnf r1 eth0 angle=270
cloonix cli {NET} cnf r1 eth1 angle=90
cloonix cli {NET} cnf r2 eth0 angle=270
cloonix cli {NET} cnf r2 eth1 angle=90
cloonix cli {NET} cnf r3 eth0 angle=270
cloonix cli {NET} cnf r3 eth1 angle=90
cloonix cli {NET} cnf hB eth0 angle=270
""")
    run(f"""
cloonix cli {NET} add cnt hA eth=1 bird_trixie
cloonix cli {NET} add cnt r1 eth=2 bird_trixie
cloonix cli {NET} add cnt r2 eth=2 bird_trixie
cloonix cli {NET} add cnt r3 eth=2 bird_trixie
cloonix cli {NET} add cnt hB eth=1 bird_trixie
cloonix cli {NET} plug hA eth0 l1
cloonix cli {NET} plug r1 eth0 l1
cloonix cli {NET} plug r1 eth1 l2
cloonix cli {NET} plug r2 eth0 l2
cloonix cli {NET} plug r2 eth1 l3
cloonix cli {NET} plug r3 eth0 l3
cloonix cli {NET} plug r3 eth1 l4
cloonix cli {NET} plug hB eth0 l4
""")
    for name in ("hA", "r1", "r2", "r3", "hB"):
        wait_answer(name)
    run(f"""
cloonix cli {NET} ssh hA "ip addr add 10.0.1.10/24 dev eth0 && ip link set eth0 up"
cloonix cli {NET} ssh hA "ip route add default via 10.0.1.1"
cloonix cli {NET} ssh r1 "ip addr add 10.0.1.1/24 dev eth0 && ip link set eth0 up"
cloonix cli {NET} ssh r1 "ip addr add 10.0.2.1/24 dev eth1 && ip link set eth1 up"
cloonix cli {NET} ssh r2 "ip addr add 10.0.2.2/24 dev eth0 && ip link set eth0 up"
cloonix cli {NET} ssh r2 "ip addr add 10.0.3.2/24 dev eth1 && ip link set eth1 up"
cloonix cli {NET} ssh r3 "ip addr add 10.0.3.3/24 dev eth0 && ip link set eth0 up"
cloonix cli {NET} ssh r3 "ip addr add 10.0.4.3/24 dev eth1 && ip link set eth1 up"
cloonix cli {NET} ssh hB "ip addr add 10.0.4.10/24 dev eth0 && ip link set eth0 up"
cloonix cli {NET} ssh hB "ip route add default via 10.0.4.3"
cloonix cli {NET} ssh r1 "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh r2 "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh r3 "sysctl -w net.ipv4.ip_forward=1"
""")

    step("act 1: addressed, but no routing daemon yet")
    story()
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 10.0.4.10"', check=False)
    story("    hA -> hB with no routing:")
    story(r.stdout.strip() or "(no output)")
    ok_before = "100% packet loss" in r.stdout
    story()
    story("    The two ends are three routers apart and the routers know")
    story("    only their own two lans. Nothing has told r1 where 10.0.4.0")
    story("    is, so the packet dies in the middle. This is the problem a")
    story("    routing protocol exists to solve.")
    hold()

    step("act 2: bird starts, OSPF converges, hA reaches hB")
    story()
    put("r1", "/etc/bird/bird.conf", BIRD_CONF)
    put("r2", "/etc/bird/bird.conf", BIRD_CONF)
    put("r3", "/etc/bird/bird.conf", BIRD_CONF)
    run(f"""
cloonix cli {NET} ssh r1 "mkdir -p /run/bird && bird -c /etc/bird/bird.conf"
cloonix cli {NET} ssh r2 "mkdir -p /run/bird && bird -c /etc/bird/bird.conf"
cloonix cli {NET} ssh r3 "mkdir -p /run/bird && bird -c /etc/bird/bird.conf"
""")
    if not wait_hA_reaches_hB():
        failed("OSPF did not converge: hA never reached hB")
    story("    r2 has learnt every lan, not just its own two:")
    r = run(f'cloonix cli {NET} ssh r2 "ip route"')
    for line in r.stdout.strip().split("\n"):
        story("      %s" % line)
    story()
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 10.0.4.10"', check=False)
    story("    hA -> hB, now that OSPF has filled the tables:")
    story(r.stdout.strip())
    ok_after = " 0% packet loss" in r.stdout
    story()

    step("act 3: cut the middle link, and watch OSPF notice")
    story()
    # The capture runs cloonix cli nemo cnf r2 eth0 sniff=on, then
    # cloonix cli nemo sniff r2 eth0 --bytes ip and not udp and not tcp
    ospf = Tap("r2", 0, "ip and not udp and not tcp")
    seen = ospf.ready()
    time.sleep(1)
    ospf.clear()
    run(f"cloonix cli {NET} unplug r2 eth1 l3")
    time.sleep(12)
    ospf.stop()
    story("    r2--r3 unplugged. On r2 eth0, OSPF packets while it reacts:")
    if seen:
        story("      %d OSPF packet(s) crossed r2 eth0 as the topology changed"
              % ospf.count)
    story()
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 10.0.4.10"', check=False)
    story("    hA -> hB with the only path broken:")
    story(r.stdout.strip())
    ok_broken = "100% packet loss" in r.stdout
    story()
    story("    There was one path and it is gone, so the far side is")
    story("    unreachable -- which proves the route was OSPF's doing. A")
    story("    static line would still be pointing at a dead link.")
    hold()
    run(f"cloonix cli {NET} plug r2 eth1 l3")
    run(f'cloonix cli {NET} ssh r2 "ip addr add 10.0.3.2/24 dev eth1"', check=False)
    run(f'cloonix cli {NET} ssh r2 "ip link set dev eth1 up"')
    if wait_hA_reaches_hB():
        r = run(f'cloonix cli {NET} ssh hA "ping -c 3 10.0.4.10"', check=False)
        story("    link restored, OSPF reconverged, hA -> hB again:")
        story(r.stdout.strip())
    story()

    if not (ok_before and ok_after and ok_broken):
        failed("a check failed: before=%s after=%s broken=%s"
               % (ok_before, ok_after, ok_broken))

    story(f"""
the network is left up. Things to try:

  the OSPF neighbours bird sees, and the link-state database:
cloonix cli {NET} ssh r2 "birdc show ospf neighbors"
cloonix cli {NET} ssh r2 "birdc show route"

  catch OSPF flooding when you break a link by hand:
cloonix cli {NET} sniff r1 eth1 --dump ip proto 89
cloonix cli {NET} ssh r2 "ip link set eth1 down"
""")


guarded(main, ["hA", "r1", "r2", "r3", "hB"])
