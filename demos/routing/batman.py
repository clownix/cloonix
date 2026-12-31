#!/usr/bin/env python3
r"""batman - a mesh that routes at layer 2, below IP entirely.

    ./batman.py [net]              the net defaults to nemo

Four nodes cabled in a chain, so not every node hears every other::

  n1 -- lanA -- n2 -- lanB -- n3 -- lanC -- n4

Every node runs batman-adv, B.A.T.M.A.N. advanced, a routing protocol in
the kernel that forwards ethernet frames. Each node has one interface on
top of the mesh, bat0, and to the IP layer the four look like one flat
switch, though no node is cabled to more than two others.

  ACT 1  the mesh forms: n1 and n4, sharing no lan, reach each other over
         bat0, their frames carried hop by hop by n2 and n3, with no IP
         route through a middle node.
  ACT 2  batctl shows the originator table: who each node reaches, through
         which neighbour.
  ACT 3  n2 taken out of the mesh: n1 and n4 lose their only path, a chain
         having no spare.

Image: batman_trixie (batctl, batman-adv)
Size:  4 containers, 3 lans

THE PACKET TO CATCH
-------------------
  batman-adv has its own ethertype, 0x4305, carrying the OGMs nodes
  broadcast to announce themselves, with no IP in them: the capture is
  unfiltered, read by eye:

    cloonix cli nemo cnf n2 eth0 sniff=on
    cloonix cli nemo sniff n2 eth0 --dump

Important
  batman-adv is a kernel module, used by a container of a user and not
  loaded by it: on the host, once per boot, then the demo as a user, the net
  not run as root:

    sudo modprobe batman-adv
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
    NET, cut_off, erase_net, failed, guarded, hold, need_host_modules,
    need_image, reached, run, sniffed, step, story, wait_answer, wait_said)

HISTORY = """\
B.A.T.M.A.N. came out of the Freifunk community wireless networks of Germany
around 2006. Its form batman-adv moved into the linux kernel and down to layer
2: the mesh carries ethernet frames, so all that is above runs unchanged.

Today: it carries the Freifunk meshes, tens of thousands of nodes, and has
been in the kernel since 2.6.38.
"""

HOST_MODULES = ("batman-adv",)

CARD = r"""
   n1 -- lanA -- n2 -- lanB -- n3 -- lanC -- n4
  10.7.0.1     10.7.0.2     10.7.0.3     10.7.0.4  (all on bat0)

  Four batman-adv nodes in a chain. n1 and n4 share no lan yet reach each
  other over bat0: the mesh carries their frames through n2 and n3.
"""

def main():
    story(HISTORY)
    step("checking the net and the image")
    need_image("batman_trixie")
    story(CARD)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf n1 x=-450 y=0
cloonix cli {NET} cnf lanA x=-300 y=0
cloonix cli {NET} cnf n2 x=-150 y=0
cloonix cli {NET} cnf lanB x=0 y=0
cloonix cli {NET} cnf n3 x=150 y=0
cloonix cli {NET} cnf lanC x=300 y=0
cloonix cli {NET} cnf n4 x=450 y=0
cloonix cli {NET} cnf n1 eth0 angle=90
cloonix cli {NET} cnf n2 eth0 angle=270
cloonix cli {NET} cnf n2 eth1 angle=90
cloonix cli {NET} cnf n3 eth0 angle=270
cloonix cli {NET} cnf n3 eth1 angle=90
cloonix cli {NET} cnf n4 eth0 angle=270
""")

    step("creating and cabling the four nodes")
    run(f"""
cloonix cli {NET} add cnt n1 eth=1 batman_trixie
cloonix cli {NET} add cnt n2 eth=2 batman_trixie
cloonix cli {NET} add cnt n3 eth=2 batman_trixie
cloonix cli {NET} add cnt n4 eth=1 batman_trixie
cloonix cli {NET} plug n1 eth0 lanA
cloonix cli {NET} plug n2 eth0 lanA
cloonix cli {NET} plug n2 eth1 lanB
cloonix cli {NET} plug n3 eth0 lanB
cloonix cli {NET} plug n3 eth1 lanC
cloonix cli {NET} plug n4 eth0 lanC
""")
    wait_answer("n1")
    wait_answer("n2")
    wait_answer("n3")
    wait_answer("n4")

    step("act 1: the mesh forms, n1 and n4 reach each other over it")
    story()
    need_host_modules("n1", HOST_MODULES)
    # the mesh interfaces carry no IP: batman rides raw ethernet, bat0
    # gets the address
    run(f"""
cloonix cli {NET} ssh n1 "ip link set eth0 up"
cloonix cli {NET} ssh n1 "batctl if add eth0"
cloonix cli {NET} ssh n1 "ip link set up dev bat0"
cloonix cli {NET} ssh n1 "ip addr add 10.7.0.1/24 dev bat0"
cloonix cli {NET} ssh n2 "ip link set eth0 up"
cloonix cli {NET} ssh n2 "batctl if add eth0"
cloonix cli {NET} ssh n2 "ip link set eth1 up"
cloonix cli {NET} ssh n2 "batctl if add eth1"
cloonix cli {NET} ssh n2 "ip link set up dev bat0"
cloonix cli {NET} ssh n2 "ip addr add 10.7.0.2/24 dev bat0"
cloonix cli {NET} ssh n3 "ip link set eth0 up"
cloonix cli {NET} ssh n3 "batctl if add eth0"
cloonix cli {NET} ssh n3 "ip link set eth1 up"
cloonix cli {NET} ssh n3 "batctl if add eth1"
cloonix cli {NET} ssh n3 "ip link set up dev bat0"
cloonix cli {NET} ssh n3 "ip addr add 10.7.0.3/24 dev bat0"
cloonix cli {NET} ssh n4 "ip link set eth0 up"
cloonix cli {NET} ssh n4 "batctl if add eth0"
cloonix cli {NET} ssh n4 "ip link set up dev bat0"
cloonix cli {NET} ssh n4 "ip addr add 10.7.0.4/24 dev bat0"
""")
    found, _ = wait_said(f'cloonix cli {NET} ssh n1 "ping -c1 -W1 10.7.0.4"', " 0% packet loss", 45)
    if not found:
        failed("the mesh did not form: n1 never reached n4 over bat0")
    r = run(f'cloonix cli {NET} ssh n1 "ping -c 5 10.7.0.4"', check=False).stdout
    story("    n1 -> n4, two mesh hops apart, over bat0:")
    story(r.strip())
    ok_reach = reached(r)
    story()
    story("    n1 and n4 are on different lans and neither has an IP route")
    story("    toward the other. The frames were carried at layer 2 by n2")
    story("    and n3, which is what a mesh does.")
    hold()

    step("act 2: the mesh's own map, from batctl")
    story()
    story("    n1's originator table -- who it reaches, via which neighbour:")
    out = run(f'cloonix cli {NET} ssh n1 "batctl o 2>/dev/null"', check=False).stdout
    for line in out.strip().split("\n"):
        story("      %s" % line)
    story()

    step("act 3: take out the middle, and the chain breaks")
    story()
    run(f'cloonix cli {NET} cnf n3 eth0 sniff=on')
    got = sniffed(f"cloonix cli {NET} sniff n3 eth0 --bytes",
                  lambda: (run(f"""
cloonix cli {NET} ssh n2 "ip link set eth0 down"
cloonix cli {NET} ssh n2 "ip link set eth1 down"
""", check=False).stdout, time.sleep(6))[0], settle=5.0)
    story("    n2's links to both lans are taken down, splitting the chain.")
    story("    On n3's lanB side, frames still flying while it happens")
    story("    (OGMs, ethertype 0x4305):")
    if got is not None:
        story("      %d ethernet frame(s) crossed as n2 left" % got["count"])
    story()
    lost = run(f'cloonix cli {NET} ssh n1 "ping -c 3 10.7.0.4"', check=False).stdout
    story("    n1 -> n4 with the middle gone:")
    story(lost.strip())
    ok_broken = cut_off(lost)

    if not (ok_reach and ok_broken):
        failed("a check failed: reach=%s broken=%s" % (ok_reach, ok_broken))
    else:
        story()
        story("    A chain has one path and no spare. n2 was carrying every")
        story("    frame between the two halves; without it the mesh is split")
        story("    in two -- proof the traffic was riding the mesh.")
        story()

    story(f"""
the network is left up. Things to try:

  the mesh tables on any node:
cloonix cli {NET} ssh n1 "batctl o"
cloonix cli {NET} ssh n1 "batctl n"

  watch the OGMs flooding a cell (ethertype 0x4305, no IP):
cloonix cli {NET} sniff n2 eth0 --dump
""")

guarded(main, ["n1", "n2", "n3", "n4"])
