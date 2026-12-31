#!/usr/bin/env python3
r"""isis - the routing protocol of the carriers, which does not run over IP.

    ./isis.py [net]                the net defaults to nemo

Three routers in a triangle, a host behind two of them::

                  r2
                /    \
    hA ---- r1 -------- r3 ---- hB

  IS-IS runs on the three sides of the triangle. From r1 to r3 the direct
  side costs 10, the way through r2 costs 20.

  ACT 1  the adjacencies come up, every router computes its routes, hA
         reaches hB over the direct side.
  ACT 2  the direct side is cut. The two routers flood a new link state,
         every router computes again, the traffic goes through r2.
  ACT 3  the side is restored and the direct path is taken again.

Image: frr_trixie (zebra, isisd)
Size:  5 containers, 5 lans

THE PACKET TO CATCH
-------------------
  IS-IS has no IP header: its hellos and link states are ethernet frames
  with an LLC header, the OSI network layer it was written for. The filter
  has no word for it, it is reached by exclusion:

    cloonix cli nemo cnf r1 eth1 sniff=on
    cloonix cli nemo sniff r1 eth1 --dump "not ip and not ip6 and not arp"

  The packet to catch is the link state r1 floods at the cut of
  ACT 2: one frame, and r2 learns a link it is not attached to is gone.

Important
  Nothing is baked into the image: the configuration of frr is written at
  run time.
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
    NET, erase_net, failed, frr_setup, guarded, hold, need_image, reached,
    run, sniffed, step, story, wait_answer, wait_said)

HISTORY = """\
IS-IS was written at Digital Equipment Corporation in the 1980s for DECnet,
largely by Radia Perlman and Dave Oran. Ross Callon taught it to carry IP
routes in 1990, RFC 1195. It runs beside IP and not over it, so IPv6 took a
new field and no new protocol.

Today: it is the interior protocol of most large carriers, where OSPF is that
of companies.
"""


# the frr.conf of each router: the host side of r1 and r3 passive, the
# others point-to-point with a hello a second
R1_CONF = """\
hostname r1
interface eth0
 ip router isis lab
 isis passive
interface eth1
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
interface eth2
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
router isis lab
 net 49.0001.0000.0000.0001.00
 is-type level-2-only
 lsp-gen-interval 1
"""

R2_CONF = """\
hostname r2
interface eth0
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
interface eth1
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
router isis lab
 net 49.0001.0000.0000.0002.00
 is-type level-2-only
 lsp-gen-interval 1
"""

R3_CONF = """\
hostname r3
interface eth0
 ip router isis lab
 isis passive
interface eth1
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
interface eth2
 ip router isis lab
 isis network point-to-point
 isis hello-interval 1
 isis hello-multiplier 3
router isis lab
 net 49.0001.0000.0000.0003.00
 is-type level-2-only
 lsp-gen-interval 1
"""

CARD = r"""
                  r2
                /    \
    hA ---- r1 -------- r3 ---- hB

  IS-IS on the three sides. The direct side costs 10, the way through r2
  costs 20: the direct side carries the traffic until it is cut.
"""

def main():
    story(HISTORY)
    step("checking the net and the image")
    need_image("frr_trixie")
    story(CARD)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf hA x=-560 y=120
cloonix cli {NET} cnf lanA x=-430 y=120
cloonix cli {NET} cnf r1 x=-300 y=120
cloonix cli {NET} cnf lan13 x=0 y=120
cloonix cli {NET} cnf r3 x=300 y=120
cloonix cli {NET} cnf lanB x=430 y=120
cloonix cli {NET} cnf hB x=560 y=120
cloonix cli {NET} cnf lan12 x=-150 y=-30
cloonix cli {NET} cnf r2 x=0 y=-180
cloonix cli {NET} cnf lan23 x=150 y=-30
cloonix cli {NET} cnf hA eth0 angle=90
cloonix cli {NET} cnf r1 eth0 angle=270
cloonix cli {NET} cnf r1 eth1 angle=90
cloonix cli {NET} cnf r1 eth2 angle=45
cloonix cli {NET} cnf r2 eth0 angle=225
cloonix cli {NET} cnf r2 eth1 angle=135
cloonix cli {NET} cnf r3 eth0 angle=90
cloonix cli {NET} cnf r3 eth1 angle=270
cloonix cli {NET} cnf r3 eth2 angle=315
cloonix cli {NET} cnf hB eth0 angle=270
""")

    step("creating and cabling the five machines")
    run(f"""
cloonix cli {NET} add cnt hA eth=1 frr_trixie
cloonix cli {NET} add cnt r1 eth=3 frr_trixie
cloonix cli {NET} add cnt r2 eth=2 frr_trixie
cloonix cli {NET} add cnt r3 eth=3 frr_trixie
cloonix cli {NET} add cnt hB eth=1 frr_trixie
cloonix cli {NET} plug hA eth0 lanA
cloonix cli {NET} plug r1 eth0 lanA
cloonix cli {NET} plug r1 eth1 lan13
cloonix cli {NET} plug r1 eth2 lan12
cloonix cli {NET} plug r2 eth0 lan12
cloonix cli {NET} plug r2 eth1 lan23
cloonix cli {NET} plug r3 eth0 lanB
cloonix cli {NET} plug r3 eth1 lan13
cloonix cli {NET} plug r3 eth2 lan23
cloonix cli {NET} plug hB eth0 lanB
""")
    wait_answer("hA")
    wait_answer("r1")
    wait_answer("r2")
    wait_answer("r3")
    wait_answer("hB")
    run(f"""
cloonix cli {NET} ssh hA "ip addr add 10.1.0.10/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh hA "ip route add default via 10.1.0.1"
cloonix cli {NET} ssh r1 "ip addr add 10.1.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh r1 "ip addr add 10.0.13.1/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r1 "ip addr add 10.0.12.1/24 dev eth2 && ip link set dev eth2 up"
cloonix cli {NET} ssh r2 "ip addr add 10.0.12.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh r2 "ip addr add 10.0.23.2/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r3 "ip addr add 10.3.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh r3 "ip addr add 10.0.13.3/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh r3 "ip addr add 10.0.23.3/24 dev eth2 && ip link set dev eth2 up"
cloonix cli {NET} ssh hB "ip addr add 10.3.0.10/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh hB "ip route add default via 10.3.0.1"
""")

    step("act 1: the adjacencies come up, hA reaches hB over the direct side")
    story()
    run(f"""
cloonix cli {NET} ssh r1 "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh r2 "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh r3 "sysctl -w net.ipv4.ip_forward=1"
""")
    # /etc/frr of each router written, frr started with isisd, its frr.conf
    # applied: the lines it runs are printed
    frr_setup("r1", ["isisd"], R1_CONF)
    frr_setup("r2", ["isisd"], R2_CONF)
    frr_setup("r3", ["isisd"], R3_CONF)
    found, way = wait_said(f'cloonix cli {NET} ssh r1 "ip route get 10.3.0.10 2>/dev/null | head -1"', "via 10.0.13.3", 60)
    if not found:
        sys.exit("isis did not converge on the direct side:\n%s\n%s"
                 % (way, run(f"""cloonix cli {NET} ssh r1 "vtysh -c 'show isis neighbor'" """, check=False).stdout))
    story("    r1, its neighbours:")
    story(run(f"""cloonix cli {NET} ssh r1 "vtysh -c 'show isis neighbor'" """, check=False).stdout.rstrip())
    story()
    story("    r1, its way to hB:")
    story("      %s" % way.strip())
    story()
    # r3 has its way back to hA a moment after r1 has its own: converged once
    # hA reaches hB
    wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.3.0.10"', " 0% packet loss", 60)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 10.3.0.10"', check=False).stdout
    story("    hA -> hB:")
    story(r.strip())
    ok_direct = reached(r)
    story()
    story("    The neighbours are named by system id, not by address: IS-IS")
    story("    knows its neighbours before it knows anything about IP.")
    hold()

    step("act 2: the direct side is cut, the traffic goes through r2")
    story()
    run(f'cloonix cli {NET} cnf r1 eth2 sniff=on')
    got = sniffed(f"cloonix cli {NET} sniff r1 eth2 --bytes not ip and not ip6 and not arp",
                  lambda: (run(f'cloonix cli {NET} ssh r1 "ip link set eth1 down"').stdout,
                           time.sleep(6))[0], settle=4.0)
    if got is not None:
        story("    %d IS-IS frame(s) on the side r1-r2 during the cut:"
              % got["count"])
        story("    hellos, and the link states that tell r2 of the change.")
        story()
    found, way = wait_said(f'cloonix cli {NET} ssh r1 "ip route get 10.3.0.10 2>/dev/null | head -1"', "via 10.0.12.2", 60)
    if not found:
        failed("isis did not move to the way through r2:\n%s" % way)
    story("    r1, its way to hB now:")
    story("      %s" % way.strip())
    story()
    wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.3.0.10"', " 0% packet loss", 60)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 10.3.0.10"', check=False).stdout
    story("    hA -> hB, through r2:")
    story(r.strip())
    ok_reroute = reached(r)
    hold()

    step("act 3: the side is restored, the direct path is taken again")
    story()
    run(f'cloonix cli {NET} ssh r1 "ip link set eth1 up"')
    run(f'cloonix cli {NET} ssh r1 "ip addr add 10.0.13.1/24 dev eth1"', check=False)
    ok_back, way = wait_said(f'cloonix cli {NET} ssh r1 "ip route get 10.3.0.10 2>/dev/null | head -1"', "via 10.0.13.3", 60)
    story("    r1, its way to hB:")
    story("      %s" % way.strip())
    story()
    wait_said(f'cloonix cli {NET} ssh hA "ping -c1 -W1 10.3.0.10"', " 0% packet loss", 60)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 10.3.0.10"', check=False).stdout
    story(r.strip())
    story()

    if not (ok_direct and ok_reroute and ok_back):
        failed("a check failed: direct=%s reroute=%s back=%s"
               % (ok_direct, ok_reroute, ok_back))

    story(f"""
the network is left up. Things to try:

  the link state database, the same on the three routers:
cloonix cli {NET} ssh r2 "vtysh -c 'show isis database'"

  the routes isis gave to the kernel:
cloonix cli {NET} ssh r1 "vtysh -c 'show ip route isis'"

  the hellos, one a second, with no IP header:
cloonix cli {NET} sniff r1 eth2 --dump "not ip and not ip6 and not arp"
""")

guarded(main, ["hA", "r1", "r2", "r3", "hB"])
