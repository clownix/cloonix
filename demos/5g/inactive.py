#!/usr/bin/env python3
r"""inactive - RRC_INACTIVE: a phone asleep that its cell still knows

    ./inactive.py [net]          the net defaults to nemo

One nr, two cells 500 m apart, a data network and one UE near the first;
a server on the data network, a laptop behind the UE; the core 20 ms
from the cells, ng_ms=20::

     srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2

An idle UE has lost its connection: its first packet takes a random
access, an RRC setup and a service request through the AMF, a security
mode and a reconfiguration. 5G added a third state, RRC_INACTIVE: the
cell releases the UE with suspend, keeps its context, its keys and its
bearers, and gives it an I-RNTI; the UE sleeps as if idle, and comes
back in one exchange with its cell, RRCResumeRequest, RRCResume, the core
never asked:

  ACT 1  inactivity=3000: three times ue1 idle, then a ping of pc1;
         the first reply after the service request, through the core.
  ACT 2  inactive=3000: three times ue1 inactive, then a ping; the
         first reply after a resume, shorter, no service request.
  ACT 3  nat=off, srv pings pc1 while ue1 is inactive: the cell pages it
         in its own area, by its I-RNTI, and ue1 resumes; the AMF pages
         no one.
  ACT 4  ue1 inactive, carried at 120 km/h to gnb2: out of the area of
         gnb1, it tells gnb2, which has not its context, a cause
         rna-Update; gnb2 sets it up through the core, and it sleeps
         again, inactive on gnb2.

Image: trixie
Size:  2 containers, 2 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The release with suspend and its I-RNTI, the resume request and its
  cause, the paging of the cell by I-RNTI; double-click on nr1 once
  captured, filter

    nrrrc.irnti

    cloonix cli nemo cnf nr1 sniff=on
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the lte and the nr
# part in demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, item_show, median,
    need_image, pings, run, step, story, wait_answer)
from ltelib import attached, events, now_of

HISTORY = """\
3G kept a phone at rest in states between connected and idle, a quick way
back. LTE had two only, and every return went through the core. 5G brought the
third back in 2018, RRC_INACTIVE: the cell keeps what it knows of the phone,
which returns in one exchange.

Today: it spares the battery of phones that send a little often, messages,
sensors, watches.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}


def ue1_is(state, secs=15):
    """The line of ue1 once in that rrc state, secs at most."""
    for _ in range(secs * 2):
        ue = item_show("nr1")["ue1"]
        if " %s " % state in ue:
            return ue
        time.sleep(0.5)
    sys.exit("ue1 never %s:\n%s" % (state, ue))


def first_replies(state):
    """Three rounds: ue1 back in state, a ping of pc1 to srv; the round
    trips of the first replies."""
    got = []
    for _ in range(3):
        ue1_is(state)
        loss, rtts = pings("pc1", "srv", count=1)
        if loss or not rtts:
            sys.exit("pc1 to srv from %s: no reply" % state)
        got.append(rtts[0])
    story("      the first reply from %s: %s ms"
          % (state, ", ".join("%.0f" % r for r in got)))
    story()
    return median(got)


def kinds(evs, ue="ue1"):
    return [e[1] for e in evs if e[2] == ue]


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     srv 172.17.0.2 --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1 172.16.0.2

    A phone that sends a little now and then: idle between its packets,
    then inactive.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-320 y=0
cloonix cli {NET} cnf lan_dn x=-160 y=0
cloonix cli {NET} cnf nr1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=0
cloonix cli {NET} cnf pc1 x=320 y=0
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf nr1 dn1 angle=270
cloonix cli {NET} cnf nr1 ue1 angle=90
cloonix cli {NET} cnf pc1 eth0 angle=270
""")

    step("two containers, the nr, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_dn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} add nr nr1 gnbs=2 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
cloonix cli {NET} cnf nr1 ng_ms=20
cloonix cli {NET} cnf nr1 ue1 x=100 y=0
""")
    attached("nr1", ("ue1",))

    step("act 1: idle between the packets, inactivity=3000")
    run(f"cloonix cli {NET} cnf nr1 inactivity=3000")
    after = now_of("nr1")
    idle = first_replies("idle")
    got = kinds(events("nr1", after))
    if got.count("service") < 3:
        failed("from idle: %d service requests in the events, 3 wanted"
               % got.count("service"))
    else:
        story()
        story("    Each time: a preamble, the RRC setup, the service request to")
        story("    the AMF 20 ms away, the context set up in the cell, the")
        story("    security mode, the reconfiguration; then the echo request.")
        hold()

    step("act 2: inactive between the packets, inactive=3000")
    run(f"""
cloonix cli {NET} cnf nr1 inactivity=30000 inactive=3000
cloonix cli {NET} ssh pc1 "ping -c 1 -W 4 172.17.0.2"
""")
    after = now_of("nr1")
    inact = first_replies("inactive")
    got = kinds(events("nr1", after))
    story()
    story("    The cell kept the context of ue1: a preamble, the resume")
    story("    request with its I-RNTI, the resume; its keys and bearers")
    story("    as they were, the core not asked. %.0f ms against %.0f."
          % (inact, idle))
    if got.count("resume") < 3 or "service" in got or inact + 20 >= idle:
        failed("from inactive: %d resumes, 3 wanted, %d service requests, "
               "none wanted; a first reply of %.0f ms, 20 ms shorter than "
               "the %.0f from idle wanted"
               % (got.count("resume"), got.count("service"), inact, idle))
    hold()

    step("act 3: srv pings pc1 while ue1 is inactive")
    run(f"""
cloonix cli {NET} cnf nr1 dn1 nat=off
cloonix cli {NET} ssh srv "ip route add 172.16.0.0/24 via 172.17.0.1"
""")
    ue1_is("inactive")
    after = now_of("nr1")
    loss, _rtts = pings("srv", "pc1", count=3, interval=0.5)
    got = kinds(events("nr1", after))
    if loss or "ran_paging" not in got or "resume" not in got or \
       "paging" in got:
        failed("srv to the inactive ue1: %s%% loss, none wanted; events "
               "%s, ran_paging and resume wanted, no paging" % (loss, got))
    else:
        story()
        story("    The UPF sends the echo request down the tunnel to gnb1 as if")
        story("    ue1 were connected; gnb1 holds it, pages ue1 by its I-RNTI at")
        story("    its paging occasions, and ue1 resumes: no paging of the AMF.")
        hold()

    step("act 4: ue1 asleep, carried to gnb2")
    ue1_is("inactive")
    after = now_of("nr1")
    run(f"cloonix cli {NET} cnf nr1 ue1 speed=120 heading=0")
    time.sleep(10)
    run(f"cloonix cli {NET} cnf nr1 ue1 speed=0")
    ue = ue1_is("inactive")
    got = events("nr1", after)
    story()
    story("      ue1 cell=%s x=%s" % (field(ue, "cell"), field(ue, "x")))
    story()
    story("    ue1 woke on gnb2, outside the area of gnb1, and resumed there")
    story("    with the cause rna-Update, 8; gnb2 has not its context: it")
    story("    sets ue1 up, a service request through the AMF, and suspends")
    story("    it again, its context kept in gnb2 now.")
    if field(ue, "cell") != "2" or not any(
            e[1] == "connected" and e[3] == "gnb2" and e[4] == 8
            for e in got):
        failed("ue1 carried to gnb2: cell=%s, 2 wanted, a connection of "
               "cause 8 at gnb2 wanted in %s" % (field(ue, "cell"), got))

    story(f"""
The nr is left in place, nat=off, ue1 inactive on gnb2. Things to try:

  the suspend, the resume and the paging by I-RNTI, then nrrrc.irnti in
  the webshark of nr1:
cloonix cli {NET} cnf nr1 sniff=on
cloonix cli {NET} ssh pc1 "ping -c 1 172.17.0.2"

  no more RRC_INACTIVE, idle after 3 s again:
cloonix cli {NET} cnf nr1 inactive=0 inactivity=3000

  each suspend, resume and paging of the cell in the events:
cloonix cli {NET} cnf nr1 show events
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "nr1"])
