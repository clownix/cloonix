#!/usr/bin/env python3
r"""idle - a phone at rest: released, woken by itself, paged by the network.

    ./idle.py [net]                the net defaults to nemo

One lte, one cell, a PDN and one UE; a server on the PDN, a laptop
behind the UE::

     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

A UE with nothing to send or receive for inactivity= ms is released by
its cell: it stays registered, keeps its address, and listens only to
the paging of its cell, one subframe every 1.28 s. Its first packet
connects it again, a service request; a packet for it waits at the SGW
while the MME pages it:

  ACT 1  inactivity=3000: three seconds after its last packet ue1 is
         idle, its address kept, no RNTI.
  ACT 2  pc1 pings srv from idle: the first reply after the random
         access, the RRC connection and the service request, about
         100 ms; the next ones about 20 ms.
  ACT 3  nat=off, srv pings pc1 while ue1 is idle: the SGW holds the
         echo request, the MME pages ue1, ue1 answers at its next
         paging occasion: the first reply up to 1.4 s.
  ACT 4  power=off: ue1 detaches over a connection of its own; the
         pings of srv find no UE, counted in the drops of pdn1;
         power=on attaches it again.

Image: trixie
Size:  2 containers, 2 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The echo request of srv to pc1 on the lan of pc1, a second after it
  left srv when ue1 was idle:

    cloonix cli nemo cnf pc1 eth0 sniff=on
    cloonix cli nemo sniff pc1 eth0 --dump icmp

  The paging on the air, a P-RNTI at the paging occasion of ue1, then
  its preamble; in the webshark of lte1, filter lte.rnti_kind == 2:

    cloonix cli nemo cnf lte1 sniff=on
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
    guarded, hold, item_show, median, num, pings, place, run, ssh, step,
    story)
from ltelib import attached, events, now_of, wait_event

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
Alfred J. Gross patented the pager in 1949. A phone at rest is one: it listens
at its moments only, and the network calls it when something comes. LTE lets
go the radio of a phone that has nothing to send, and keeps its address in the
core.

Today: a phone spends most of its day so. The first packet after a silence
waits a tenth of a second from the phone, up to a paging cycle from the
network.
"""

SRV, PC1 = "srv", "pc1"
ALL = (SRV, PC1)
LTE = "lte1"
LAN_PDN, LAN_1 = "lan_pdn", "lan_ue1"
WIRING = {
    SRV: [(0, LAN_PDN, "172.17.0.2/24")],
    PC1: [(0, LAN_1, "172.16.0.2/24")],
}
GATEWAY = {PC1: "172.16.0.1"}
ADDR = {SRV: "172.17.0.2", PC1: "172.16.0.2"}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1))

LAYOUT = {
    SRV: (-320, 0),
    LAN_PDN: (-160, 0),
    LTE: (0, 0),
    LAN_1: (160, 0),
    PC1: (320, 0),
}

ETHS = {
    (SRV, "eth0"): 90,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 90,
    (PC1, "eth0"): 270,
}

def idle_now():
    """ue1 released, its line in show: asked every second, 10 s at most."""
    for _ in range(10):
        ue = item_show(LTE).get("ue1", "")
        if " idle registered " in ue:
            return ue
        time.sleep(1)
    sys.exit("ue1 never went idle:\n%s" % ue)

def first_and_rest(src, dst, what, low, high):
    """Five pings from idle: the first round trip between low and high
    ms, the median of the others under it."""
    loss, rtts = pings(src, dst, count=5, interval=0.5)
    rest = median(rtts[1:])
    if len(rtts) < 2:
        sys.exit("%s: %s%% loss, round trips %s ms" % (what, loss, rtts))
    if loss or len(rtts) < 5 or not low <= rtts[0] <= high or \
       rest >= rtts[0]:
        failed("%s: %s%% loss, round trips %s ms, the first %d to %d "
               "and over the others wanted" % (what, loss, rtts, low, high))
    story("      %s: the first %.0f ms, then %.0f ms" % (what, rtts[0], rest))
    story()

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ] --- lan_ue1 --- pc1 172.16.0.2

    A phone at rest, woken by its laptop, then by the network.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("two containers, the lte, their lans")
    build(rootfs)
    r = run("cloonix cli %s add lte %s enbs=1 pdns=1 ues=1" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    attached(LTE, ("ue1",))

    step("act 1: inactivity=3000, ue1 released")
    run("cloonix cli %s cnf %s inactivity=3000" % (NET, LTE), check=False)
    after = now_of(LTE)
    ssh(PC1, "ping -c 1 -W 4 %s" % ADDR[SRV], check=False)
    ue = idle_now()
    story()
    events(LTE, after)
    story("      ue1 %s %s ip=%s rnti=%s"
          % (ue.split()[2], ue.split()[3], field(ue, "ip"),
             field(ue, "rnti")))
    story()
    story("    Three seconds with no packet: the cell releases the RRC")
    story("    connection; the core keeps the address and the bearer, the")
    story("    UE keeps its registration.")
    if field(ue, "ip") != ADDR[PC1]:
        failed("ue1 idle without its address: %s" % ue)

    step("act 2: pc1 pings srv from idle")
    after = now_of(LTE)
    first_and_rest(PC1, SRV, "from the UE", 40, 400)
    events(LTE, after)
    story()
    story("    The packet of pc1 waits in the modem: a preamble, the RRC")
    story("    connection with cause mo-data, 4, the service request; then")
    story("    the bearer is up again and the other pings go straight.")
    hold()

    step("act 3: nat=off, srv pings pc1 while ue1 is idle")
    run("cloonix cli %s cnf %s pdn1 nat=off" % (NET, LTE), check=False)
    ssh(SRV, "ip route add 172.16.0.0/24 via 172.17.0.1")
    idle_now()
    after = now_of(LTE)
    first_and_rest(SRV, PC1, "from the network", 60, 3000)
    got = events(LTE, after)
    if not any(e[1] == "paging" for e in got):
        failed("no paging of ue1 in the events of %s" % LTE)
    else:
        story()
        story("    The SGW holds the echo request and tells the MME, which pages")
        story("    ue1 in its cell; ue1 hears it at its paging occasion, one in")
        story("    1.28 s, connects with cause mt-access, 2, and sends its")
        story("    service request: the packet goes down.")

    step("act 4: ue1 switched off, then on")
    after = now_of(LTE)
    run("cloonix cli %s cnf %s ue1 power=off" % (NET, LTE), check=False)
    if wait_event(LTE, "detach", "ue1", after, 10) is None:
        failed("ue1 never detached:\n%s" % item_show(LTE).get("ue1"))
    drops = num(item_show(LTE)["pdn1"], "drops")
    ssh(SRV, "ping -c 3 -W 1 %s" % ADDR[PC1], check=False)
    time.sleep(1)
    now = num(item_show(LTE)["pdn1"], "drops")
    story()
    events(LTE, after)
    story("      pdn1 drops=%d, %d before the pings" % (now, drops))
    story()
    story("    Switched off, ue1 sends its detach request over a connection")
    story("    of its own; the core frees its address: what srv sends to it")
    story("    is dropped at the PGW.")
    if now < drops + 3:
        failed("pdn1 dropped %d of the 3 pings of srv, 3 wanted"
               % (now - drops))
    after = now_of(LTE)
    run("cloonix cli %s cnf %s ue1 power=on" % (NET, LTE), check=False)
    attached(LTE, ("ue1",))
    events(LTE, after)

    story("""
The lte is left in place, nat=off, ue1 on. Things to try:

  ue1 kept connected, no release:
cloonix cli %s cnf %s inactivity=0

  the paging on the air, then the preamble of ue1, in the webshark of
  lte1 with the filter lte.rnti_kind == 2 || lte.kind == 3:
cloonix cli %s cnf %s sniff=on

  the events of ue1, each release, paging and service request:
cloonix cli %s cnf %s show events
""" % (NET, LTE, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
