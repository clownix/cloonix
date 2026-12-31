#!/usr/bin/env python3
"""c2c - three cloonix servers, two c2c cables, and one ping across both.

    ./c2c.py [centre] [left] [right]      defaults: nemo fido mito

A c2c joins two cloonix servers. One server in the middle, a c2c to each of
the other two, and a route between them::

      fido                    nemo                     mito
   .--------.             .-----------.             .--------.
   | fidocnt|             |  nemocnt  |             | mitocnt|
   |  eth0  |             | eth0 eth1 |             |  eth0  |
   '---+----'             '--+-----+--'             '----+---'
       |                     |     |                     |
     lanf                  lanf   lanm                 lanm
       |                     |     |                     |
   [nemo2fido]==========[nemo2fido] [nemo2mito]======[nemo2mito]
        the first c2c             the second c2c

   lanf   10.10.0.0/24    nemocnt eth0 .1    fidocnt eth0 .2
   lanm   10.20.0.0/24    nemocnt eth1 .1    mitocnt eth0 .2

A c2c is a cable and not a router: its two ends are one broadcast domain,
so 10.10.0.0/24 spans nemo and fido, 10.20.0.0/24 nemo and mito. nemocnt,
the only machine on both, routes between them, and each leaf has a static
route through it: the final ping leaves fido, crosses a c2c into nemo, is
routed there, crosses the other c2c into mito, and comes back.

  ACT 1  the three containers, one per server
  ACT 2  the two c2c, both created from the centre
  ACT 3  the cabling, the addresses and the static routes
  ACT 4  fidocnt pings mitocnt, and the ttl says it was routed

The three servers run before it starts::

    cloonix start nemo ; cloonix start fido ; cloonix start mito

Image: trixie
Size:  3 containers on 3 servers, 2 lans, 2 c2c

THE PACKET TO CATCH
-------------------
  On a leaf:

    cloonix cli fido cnf fidocnt eth0 sniff=on
    cloonix cli fido sniff fidocnt eth0 --dump arp

  fidocnt arps for 10.10.0.1, on another server, and gets an answer: an arp
  crossed a c2c, the two ends being one broadcast domain. The final ping
  has ttl=63: one router on the path, nemocnt, the two c2c crossed without
  a decrement.

Important
  With c2c a topology spreads over several machines: what needs more cpu
  or memory than one host, a large frrspider, a 5G core beside a radio
  simulator, is a c2c topology.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, need_image, run, step, story,
    wait_said)

# the nets beside the centre: all.py checks them before its first demo
OTHER_NETS = ("fido", "mito")

# NET is the centre, its first argument; the two leaves its second and third
LEFT = sys.argv[2] if len(sys.argv) > 2 else OTHER_NETS[0]
RIGHT = sys.argv[3] if len(sys.argv) > 3 else OTHER_NETS[1]


def main():
    step("checking the three servers")
    # a c2c needs both of its servers, and the far one is not asked until
    # the master connects: a missing leaf would show up later as a c2c
    # that never turns green
    if len({NET, LEFT, RIGHT}) != 3:
        sys.exit("the three names must differ, got: %s, %s, %s"
                 % (NET, LEFT, RIGHT))
    missing = [n for n in (NET, LEFT, RIGHT)
               if run(f"cloonix cli {n} dump commands", check=False,
                      quiet=True).returncode]
    if missing:
        sys.exit("WARNING no answer from %s: this demo needs three servers "
                 "running, %s, %s, %s.\n"
                 "Started before the demo, from a bundle or as toys of "
                 "their own:\n%s\n"
                 "or with three other names:\n"
                 "./c2c.py <centre> <left> <right>"
                 % (" and ".join(missing), NET, LEFT, RIGHT,
                    "\n".join("cloonix start " + n for n in missing)))
    story("  centre %s, leaves %s and %s" % (NET, LEFT, RIGHT))

    step("checking the image")
    need_image("trixie")
    story(f"""
    {LEFT}/{LEFT}cnt eth0 -- lanf -- [{NET}2{LEFT}] === [{NET}2{LEFT}] -- lanf -- eth0 {NET}/{NET}cnt
       10.10.0.2/24                                        10.10.0.1/24
    {RIGHT}/{RIGHT}cnt eth0 -- lanm -- [{NET}2{RIGHT}] === [{NET}2{RIGHT}] -- lanm -- eth1 {NET}/{NET}cnt
       10.20.0.2/24                                        10.20.0.1/24

    Two subnets, not one: a c2c is a cable, so each of them spans two
    servers. Only {NET}cnt is on both, so only {NET}cnt can route between
    them. One container per server, named after its server: the canvas of
    each net says where you are.
""")

    step("erasing the nets, then placing the items")
    erase_net(NET)
    erase_net(LEFT)
    erase_net(RIGHT)
    run(f"""
cloonix cli {NET} cnf {NET}2{LEFT} x=-400 y=0
cloonix cli {NET} cnf lanf x=-200 y=0
cloonix cli {NET} cnf {NET}cnt x=0 y=0
cloonix cli {NET} cnf lanm x=200 y=0
cloonix cli {NET} cnf {NET}2{RIGHT} x=400 y=0
cloonix cli {NET} cnf {NET}cnt eth0 angle=270
cloonix cli {NET} cnf {NET}cnt eth1 angle=90
cloonix cli {LEFT} cnf {LEFT}cnt x=-200 y=0
cloonix cli {LEFT} cnf lanf x=0 y=0
cloonix cli {LEFT} cnf {NET}2{LEFT} x=200 y=0
cloonix cli {LEFT} cnf {LEFT}cnt eth0 angle=90
cloonix cli {RIGHT} cnf {NET}2{RIGHT} x=-200 y=0
cloonix cli {RIGHT} cnf lanm x=0 y=0
cloonix cli {RIGHT} cnf {RIGHT}cnt x=200 y=0
cloonix cli {RIGHT} cnf {RIGHT}cnt eth0 angle=270
""")

    step("act 1: one container on each of the three servers")
    run(f"""
cloonix cli {NET} add cnt {NET}cnt eth=2 trixie
cloonix cli {LEFT} add cnt {LEFT}cnt eth=1 trixie
cloonix cli {RIGHT} add cnt {RIGHT}cnt eth=1 trixie
""")
    story(f"  {NET}cnt has two interfaces, the leaves one each")
    for net in (NET, LEFT, RIGHT):
        found, _ = wait_said(f'cloonix cli {net} ssh {net}cnt "echo yes"', "yes", 90)
        if not found:
            sys.exit("%s/%scnt never answered" % (net, net))

    step("act 2: the two c2c, both created from the centre")
    # one command, on the centre only, builds BOTH ends: the master is the
    # one given the name of the distant cloonix, its peer_create makes the
    # slave there, same name. add c2c on both servers would make two
    # masters and no slave, each destroying the other for ever
    run(f"""
cloonix cli {NET} add c2c {NET}2{LEFT} {LEFT}
cloonix cli {NET} add c2c {NET}2{RIGHT} {RIGHT}
""")
    # the slave end appears on the leaf once the master reached its switch
    # over tcp; cabling it before would be refused
    for leaf in (LEFT, RIGHT):
        found, _ = wait_said(f"cloonix cli {leaf} dump commands", f"{NET}2{leaf}", 60, every=1)
        if not found:
            sys.exit(
                "the c2c %s2%s never appeared on %s.\n"
                "  The master is on %s and it connects to %s over tcp, so what\n"
                "  this usually means is that %s cannot be reached at the address\n"
                "  and port its block of cloonix.cfg gives, or that the two\n"
                "  passwords differ.\n"
                "  Check both blocks:   grep -A8 'CLOONIX_NET: %s' <config>"
                % (NET, leaf, leaf, NET, leaf, leaf, leaf))
        story(f"  {NET}2{leaf} exists on {NET} and on {leaf}")
    story()
    story(f"    One command built each pair. The master is on {NET} because")
    story("    that is where the command was given; the slave appeared on")
    story("    the other server by itself, with the same name.")
    story()

    step("act 3: cabling, addresses and the two static routes")
    # a c2c end is cabled like any other endpoint, plug <item> <lan>
    run(f"""
cloonix cli {NET} plug {NET}cnt eth0 lanf
cloonix cli {NET} plug {NET}2{LEFT} lanf
cloonix cli {LEFT} plug {LEFT}cnt eth0 lanf
cloonix cli {LEFT} plug {NET}2{LEFT} lanf
cloonix cli {NET} plug {NET}cnt eth1 lanm
cloonix cli {NET} plug {NET}2{RIGHT} lanm
cloonix cli {RIGHT} plug {RIGHT}cnt eth0 lanm
cloonix cli {RIGHT} plug {NET}2{RIGHT} lanm
""")
    # the centre is on both subnets: no route to add, but forwarding, off
    # by default; each leaf one address and one route to the other leaf
    run(f"""
cloonix cli {NET} ssh {NET}cnt "ip addr add 10.10.0.1/24 dev eth0"
cloonix cli {NET} ssh {NET}cnt "ip link set dev eth0 up"
cloonix cli {NET} ssh {NET}cnt "ip addr add 10.20.0.1/24 dev eth1"
cloonix cli {NET} ssh {NET}cnt "ip link set dev eth1 up"
cloonix cli {NET} ssh {NET}cnt "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {LEFT} ssh {LEFT}cnt "ip addr add 10.10.0.2/24 dev eth0"
cloonix cli {LEFT} ssh {LEFT}cnt "ip link set dev eth0 up"
cloonix cli {LEFT} ssh {LEFT}cnt "ip route replace 10.20.0.0/24 via 10.10.0.1"
cloonix cli {RIGHT} ssh {RIGHT}cnt "ip addr add 10.20.0.2/24 dev eth0"
cloonix cli {RIGHT} ssh {RIGHT}cnt "ip link set dev eth0 up"
cloonix cli {RIGHT} ssh {RIGHT}cnt "ip route replace 10.10.0.0/24 via 10.20.0.1"
""")
    for net in (NET, LEFT, RIGHT):
        story(f"  routing table of {net}/{net}cnt:")
        out = run(f'cloonix cli {net} ssh {net}cnt "ip route"').stdout
        for line in out.rstrip().split("\n"):
            story("      " + line)
    story()
    story("    The leaves have one static route each, and it is the only")
    story("    reason they can see one another. The centre has none: both")
    story("    subnets are on its own interfaces, so they are already in")
    story("    its table as connected routes.")
    story()

    step("act 4: a leaf pings the other leaf, across both c2c")
    story(f"    {LEFT}/{LEFT}cnt pings {RIGHT}/{RIGHT}cnt")
    # no command reports a c2c peered, the canvas shows it green: the test
    # is the traffic, once the udp ports are agreed over tcp, a few seconds
    found, out = wait_said(f'cloonix cli {LEFT} ssh {LEFT}cnt "ping -c 5 -W 5 10.20.0.2"', "ttl=", 90)
    if not found:
        story("\nthe ping never got through. The last attempt said:")
        story("    " + (out.strip() or "nothing at all").replace("\n", "\n    "))
        failed("\n  Look at the canvas of %s: a c2c is green when both tcp and\n"
               "  udp are peered, light red when only tcp is. Light red means\n"
               "  the udp is not getting through -- c2c_udp_ip in cloonix.cfg\n"
               "  must be an address the distant cloonix can send udp back to,\n"
               "  and a firewall between the two must let the whole port range\n"
               "  above c2c_udp_port_low through, not one port." % NET)
    story()
    for line in out.rstrip().split("\n"):
        story("      " + line)
    story()
    story(f"    That packet left {LEFT}, crossed a c2c into {NET}, was routed")
    story("    there from one subnet to the other, crossed the second c2c")
    story(f"    into {RIGHT}, and came back the same way.")
    story()
    story("    ttl=63 is the proof it was ROUTED and not bridged. A packet")
    story("    leaves with ttl 64 and every router on the way takes one off.")
    story("    A c2c takes none: it is a cable, and a cable does not touch")
    story(f"    the ip header. One decrement, one router -- {NET}cnt.")
    story()

    story(f"""the three nets are left up. Things to try:

  the same ping the other way, which proves the return path on its own:
cloonix cli {RIGHT} ssh {RIGHT}cnt "ping -c 5 10.10.0.2"

  watch the frames on the centre, on either side of the routing:
cloonix cli {NET} sniff {NET}cnt eth0
cloonix cli {NET} sniff {NET}cnt eth1

  break one static route and watch it fail as unreachable, at the leaf,
  without a packet ever being sent:
cloonix cli {LEFT} ssh {LEFT}cnt "ip route del 10.20.0.0/24"
cloonix cli {LEFT} ssh {LEFT}cnt "ping -c 5 10.20.0.2"

  and delete one c2c from the centre, which takes its far end with it:
cloonix cli {NET} del {NET}2{LEFT}
""")

guarded(main, [NET + "cnt"])
