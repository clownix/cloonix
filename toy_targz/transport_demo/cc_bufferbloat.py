#!/usr/bin/env python3
r"""cc_bufferbloat - a big queue at a slow link: CUBIC fills it, BBR does not.

    ./cc_bufferbloat.py [net]     the net defaults to nemo

The cable is a link of 250 kB/s, 2 Mbit/s, with a queue of 500 kB in front
of it: two seconds of traffic, the oversized buffer of a home router or a
cellular link. CUBIC grows its window until a packet is dropped, so it
fills the queue first: every packet behind it, a ping or a keystroke, waits
the length of the queue. BBR paces at the bottleneck rate it measured and
keeps about one round trip of data in flight: the queue stays short. The
two transfers get the same rate; the round trip of a ping that runs
meanwhile tells them apart. Jim Gettys named it bufferbloat in 2010.
https://www.bufferbloat.net

    client 10.0.0.1 -- lanA -- [cable] -- lanB -- server 10.0.0.2, iperf3 -s
               A2B 250 kB/s, a queue of 500 kB, 5 ms each way

  ACT 1  ping alone: the round trip of the empty link.
  ACT 2  iperf3 -C cubic, 12 s, a ping every half second meanwhile.
  ACT 3  iperf3 -C bbr, the same.

Image: transport_trixie (iperf3)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth0 sniff=on
    cloonix cli nemo sniff server eth0 --dump "icmp"

  The echo requests of client reach server late, behind the queue, the
  replies come back at once: the delay is all in the direction of the
  data.

Important
  BBR is a module of the kernel of the host, which a container cannot
  load: sudo modprobe tcp_bbr.
"""
import os
import re
import sys
import threading
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, translib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from translib import (
    busiest, cable, cable_set, iperf_idle, iperf_mbit, json_of, median,
    need_module, opening, proof, say, ss_fields, until, verdict)

HISTORY = """\
Jim Gettys, chasing the slowness of his home link in 2010, found seconds of
data queued in the buffers of modems and routers, and named it
bufferbloat. The answers were active queue management in the routers,
CoDel of Kathleen Nichols and Van Jacobson in 2012, then fq_codel of Dave
Taht and Eric Dumazet; and senders that do not fill the queue, BBR of Neal
Cardwell and Yuchung Cheng at Google in 2016.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "iperf3 ss ping"
HOST_MODULES = ("tcp_bbr",)

CLIENT, SERVER, CABLE = "client", "server", "cable"
ALL = (CLIENT, SERVER)
WIRING = {
    CLIENT: [(0, "lanA", "10.0.0.1/24")],
    SERVER: [(0, "lanB", "10.0.0.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-360, 120), "lanA": (-180, 120), CABLE: (0, 120),
          "lanB": (180, 120), SERVER: (360, 120)}
ETHS = {(CLIENT, "eth0"): 90, (SERVER, "eth0"): 270,
        (CABLE, "A"): 270, (CABLE, "B"): 90}
CARD = r"""
    client -- [ 2 Mbit/s, a queue of 2 s ] -- server
  Same rate for both; CUBIC fills the queue, BBR leaves it short.
"""
SECONDS = 12


def rtts(out):
    return [float(x) for x in re.findall(r"time=([0-9.]+) ms", out)]


def loaded(algo):
    """(Mbit/s, the round trips of the pings meanwhile, ss -ti 6 s in)."""
    res = {}
    iperf_idle(SERVER)
    t = threading.Thread(target=lambda: res.setdefault("j", json_of(
        CLIENT, "iperf3 -c 10.0.0.2 -t %d -C %s -J | tr -d '\\n'; echo"
        % (SECONDS, algo))))
    t.start()
    time.sleep(2)
    pings = rtts(ssh(CLIENT, "ping -c 16 -i 0.5 -W 5 10.0.0.2", check=False))
    ss = ssh(CLIENT, "ss -tiH dport = 5201", check=False)
    t.join()
    mbit, said = iperf_mbit(res.get("j"))
    if said:
        say("iperf3: %s" % said)
    return mbit, pings, busiest(ss, algo)


def report(name, mbit, pings, ss):
    proof("client, ss -ti during the transfer:", ss_fields(ss))
    say("%s: %.2f Mbit/s; ping meanwhile: median %.0f ms, max %.0f ms"
        % (name, mbit, median(pings), max(pings) if pings else 0))


def main():
    opening()
    need_module(CLIENT, "grep -qw bbr "
                "/proc/sys/net/ipv4/tcp_available_congestion_control",
                "tcp_bbr")
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=5)
    cable_set(CABLE, "A2B", rate=250, qsize=500)
    ssh(SERVER, "iperf3 -s -D")
    until(lambda: "5201" in ssh(SERVER, "ss -tlnH sport = 5201", check=False),
          10, 1)
    hold()

    step("act 1: ping alone")
    idle = rtts(ssh(CLIENT, "ping -c 6 -i 0.5 10.0.0.2", check=False))
    say("the empty link: median %.0f ms" % median(idle))
    hold()

    step("act 2: CUBIC, %d s, a ping every half second" % SECONDS)
    cubic, cubic_pings, cubic_ss = loaded("cubic")
    report("CUBIC", cubic, cubic_pings, cubic_ss)
    time.sleep(4)
    hold()

    step("act 3: BBR, the same")
    bbr, bbr_pings, bbr_ss = loaded("bbr")
    report("BBR", bbr, bbr_pings, bbr_ss)
    hold()

    verdict([("the empty link answers in under 30 ms",
              bool(idle) and median(idle) < 30),
             ("CUBIC: the link is used, 1.4 Mbit/s at least", cubic >= 1.4),
             ("BBR: the link is used, 1.4 Mbit/s at least", bbr >= 1.4),
             ("CUBIC: the ping waits 200 ms more at least",
              median(cubic_pings) >= median(idle) + 200),
             ("BBR: the ping waits twice less than with CUBIC at least",
              bool(bbr_pings) and
              2 * median(bbr_pings) <= median(cubic_pings))])
    story("""
the network is left up. Things to try:

a queue ten times smaller: CUBIC loses packets sooner, the ping waits less
cloonix cli %s cnf cable A2B qsize=50
cloonix cli %s ssh client "iperf3 -c 10.0.0.2 -t 12 -C cubic"
""" % (NET, NET))


main()
