#!/usr/bin/env python3
r"""ptp_asymmetry - PTP believes the path is the same both ways; make it lie.

    ./ptp_asymmetry.py [net]     the net defaults to nemo

A slave clock gets four times: t1, the grandmaster sends Sync; t2, the
slave receives it; t3, the slave sends Delay_Req; t4, the grandmaster
receives it. Then
    mean path delay = ((t2 - t1) + (t4 - t3)) / 2
    offset          = ((t2 - t1) - (t4 - t3)) / 2
which holds only if the path takes as long each way. The two containers
share the clock of their host: the true offset is zero, and whatever ptp4l
measures beyond its noise is the error of that assumption. The cable is an
a2b, its delay set per direction: an offset error of half the difference
appears, and the delayAsymmetry of ptp4l, told the asymmetry, takes it out.
https://linuxptp.nwtime.org/documentation/ptp4l/

    gm 10.0.0.1 -- lanA -- [cable] -- lanB -- sl 10.0.0.2
    priority1 10      A2B gm to sl, B2A back     ptp4l, free running

  ACT 1  10 ms each way: offset about 0, mean path delay about 10 ms.
  ACT 2  15 ms from gm to sl, 5 ms back: the mean path delay is still 10
         ms, the offset jumps to 5 ms, the clocks unchanged.
  ACT 3  ptp4l of sl started again with delayAsymmetry 5000000, in ns:
         the offset is about 0 again.

Image: housekeeping_trixie (linuxptp)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf sl eth0 sniff=on
    cloonix cli nemo sniff sl eth0 --dump "udp port 319"

  The event messages, Sync and Delay_Req, on udp 319, their timestamps
  taken by the kernel as they cross the socket; Follow_Up and
  Delay_Resp, on udp 320, carry t1 and t4. Its webshark:
  ptp.v2.messagetype == 0x01, the Delay_Req of sl.

Important
  delayAsymmetry, in ptp4l as in IEEE 1588, is half the difference of the
  two delays, the correction of each one way, though the man page of
  ptp4l calls it the difference.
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
from demolib import NET, hold, run, step, story, wait_exists
from hklib import current, gm_of, opening, ptp4l_up, say, until, verdict
from statistics import median

HISTORY = """\
The symmetric path is the assumption of NTP, David Mills in 1985, and of
PTP after it, IEEE 1588 of 2002; an unknown asymmetry is an error neither
can see. The telecom profiles of PTP, G.8275 of the ITU-T, ask for every
link to be calibrated for it; White Rabbit, at CERN from 2008, measures it
on its fibres to reach a nanosecond.
"""

ROOTFS_CHOICES = ("housekeeping_trixie",)
TOOL = "ptp4l pmc"

GM, SL, CABLE = "gm", "sl", "cable"
ALL = (GM, SL)
WIRING = {
    GM: [(0, "lanA", "10.0.0.1/24")],
    SL: [(0, "lanB", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {GM: (-360, 120), "lanA": (-180, 120), CABLE: (0, 120),
          "lanB": (180, 120), SL: (360, 120)}
ETHS = {(GM, "eth0"): 90, (SL, "eth0"): 270,
        (CABLE, "A"): 270, (CABLE, "B"): 90}
CARD = r"""
    gm -- [ 15 ms one way, 5 ms back ] -- sl
  One clock, two containers: the offset PTP measures is its own error.
"""


def delays(a2b, b2a):
    for way, ms in (("A2B", a2b), ("B2A", b2a)):
        r = run("cloonix cli %s cnf %s %s delay=%d" % (NET, CABLE, way, ms), check=False)
        if r.returncode:
            raise RuntimeError("the cable refused %s delay=%d" % (way, ms))


def settle():
    """The median of five readings of sl, 2 s apart, after 14 s for the
    filters of ptp4l: (offset ms, mean path delay ms)."""
    time.sleep(14)
    offs, dels = [], []
    for _ in range(5):
        o, d = current(SL)
        if o is not None:
            offs.append(o / 1e6)
            dels.append(d / 1e6)
        time.sleep(2)
    return (median(offs), median(dels)) if offs else (None, None)


def report(off, dly):
    if off is None:
        say("sl, GET CURRENT_DATA_SET: no answer")
    else:
        say("sl, GET CURRENT_DATA_SET: offset %+.2f ms, mean path delay "
            "%.2f ms" % (off, dly))


def main():
    opening()
    r = run("cloonix cli %s add a2b %s" % (NET, CABLE), check=False)
    if r.returncode or not wait_exists(CABLE, 20):
        raise RuntimeError("the server would not add the a2b %s" % CABLE)
    run("cloonix cli %s plug %s A lanA" % (NET, CABLE), check=False)
    run("cloonix cli %s plug %s B lanB" % (NET, CABLE), check=False)
    delays(10, 10)
    ptp4l_up(GM, priority1=10)
    ptp4l_up(SL)
    gm_id = gm_of(GM)[0]
    until(lambda: gm_of(SL)[0] == gm_id, 20, 1)

    step("act 1: 10 ms each way")
    off1, dly1 = settle()
    report(off1, dly1)
    hold()

    step("act 2: 15 ms from gm to sl, 5 ms back")
    delays(15, 5)
    off2, dly2 = settle()
    report(off2, dly2)
    say("the error expected: (15 - 5) / 2 = 5 ms")
    hold()

    step("act 3: sl told delayAsymmetry 5000000")
    ptp4l_up(SL, asymmetry=5000000)
    off3, dly3 = settle()
    report(off3, dly3)
    hold()

    near = lambda v, want, tol: v is not None and abs(v - want) <= tol
    verdict([("sl follows gm", gm_of(SL)[0] == gm_id),
             ("10 ms each way: offset within 1.5 ms of 0", near(off1, 0, 1.5)),
             ("mean path delay about 10 ms", near(dly1, 10, 3)),
             ("15 and 5: offset within 1.5 ms of 5", near(off2, 5, 1.5)),
             ("mean path delay still about 10 ms", near(dly2, 10, 3)),
             ("delayAsymmetry: offset within 1.5 ms of 0", near(off3, 0, 1.5))])
    story("""
the network is left up. Things to try:

the other way round, the correction now wrong: an offset of -10 ms
cloonix cli %s cnf cable A2B delay=5
cloonix cli %s cnf cable B2A delay=15
cloonix cli %s ssh sl "pmc -u -b 0 'GET CURRENT_DATA_SET'"
""" % (NET, NET, NET))


main()
