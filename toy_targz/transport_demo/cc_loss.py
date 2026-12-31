#!/usr/bin/env python3
r"""cc_loss - congestion control: CUBIC and BBR on a long path that loses 1%.

    ./cc_loss.py [net]     the net defaults to nemo

The congestion control of TCP decides how much a sender keeps in flight.
CUBIC, the default of Linux, reads a loss as congestion and cuts its
window by 30%; at 80 ms of round trip and one packet lost in a hundred it never
grows back, and a fast link carries a few Mbit/s. BBR builds a model of the
path instead, its bottleneck rate and its round trip, and paces at the
rate it measured; random losses barely move it. The choice is per socket:
iperf3 -C asks for one, setsockopt TCP_CONGESTION.
https://datatracker.ietf.org/doc/draft-ietf-ccwg-bbr/

    client 10.0.0.1 -- lanA -- [cable] -- lanB -- server 10.0.0.2, iperf3 -s
                  40 ms each way, A2B 1% lost

  ACT 1  iperf3 -C cubic, 10 s.
  ACT 2  iperf3 -C bbr, 10 s, the same cable.
  ACT 3  the two rates side by side.

Image: transport_trixie (iperf3)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf client eth0 sniff=on
    cloonix cli nemo sniff client eth0 --dump "tcp port 5201"

  With BBR the data segments leave at a steady spacing, the pacing rate;
  with CUBIC they leave in bursts, as the acks come back.

Important
  BBR is a module of the kernel of the host, which a container cannot
  load: sudo modprobe tcp_bbr.
"""
import os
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
    busiest, cable, cable_set, iperf_idle, iperf_mbit, json_of, need_module,
    opening, proof, say, ss_fields, until, verdict)

HISTORY = """\
TCP got its congestion control from Van Jacobson in 1988, after the
collapses of the early internet. CUBIC, Sangtae Ha, Injong Rhee and Lisong
Xu in 2008, is the default of Linux since 2.6.19. BBR, Neal Cardwell, Yuchung
Cheng and Van Jacobson at Google in 2016, left the loss as the signal and
measured the path instead; Linux has it since 4.9.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "iperf3 ss"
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
    client -- [ 40 ms each way, 1% lost ] -- server
  CUBIC reads each loss as congestion; BBR paces at the rate it measured.
"""
SECONDS = 10


def iperf(algo):
    """(Mbit/s received, a line of ss -ti 5 s in) of SECONDS of algo."""
    res = {}
    iperf_idle(SERVER)
    t = threading.Thread(target=lambda: res.setdefault("j", json_of(
        CLIENT, "iperf3 -c 10.0.0.2 -t %d -C %s -J | tr -d '\\n'; echo"
        % (SECONDS, algo))))
    t.start()
    time.sleep(SECONDS / 2)
    ss = ssh(CLIENT, "ss -tiH dport = 5201", check=False)
    t.join()
    mbit, said = iperf_mbit(res.get("j"))
    if said:
        say("iperf3: %s" % said)
    return mbit, busiest(ss, algo)


def main():
    opening()
    need_module(CLIENT, "grep -qw bbr "
                "/proc/sys/net/ipv4/tcp_available_congestion_control",
                "tcp_bbr")
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=40)
    cable_set(CABLE, "A2B", loss=100)
    ssh(SERVER, "iperf3 -s -D")
    until(lambda: "5201" in ssh(SERVER, "ss -tlnH sport = 5201", check=False),
          10, 1)
    proof("client, the algorithms it may use:", ssh(
        CLIENT, "cat /proc/sys/net/ipv4/tcp_available_congestion_control"))
    hold()

    step("act 1: CUBIC, %d s, 80 ms of round trip, 1%% lost" % SECONDS)
    cubic, cubic_ss = iperf("cubic")
    proof("client, ss -ti during the transfer:", ss_fields(cubic_ss))
    say("CUBIC: %.1f Mbit/s" % cubic)
    hold()

    step("act 2: BBR, the same cable")
    bbr, bbr_ss = iperf("bbr")
    proof("client, ss -ti during the transfer:", ss_fields(bbr_ss))
    say("BBR: %.1f Mbit/s" % bbr)
    hold()

    step("act 3: side by side")
    say("CUBIC %.1f Mbit/s, BBR %.1f Mbit/s" % (cubic, bbr))

    verdict([("CUBIC measured", cubic > 0),
             ("BBR measured", bbr > 0),
             ("the transfers used the algorithm asked",
              "cubic" in cubic_ss and "bbr" in bbr_ss),
             ("BBR: three times the rate of CUBIC at least",
              bbr >= 3 * cubic)])
    story("""
the network is left up. Things to try:

no loss: CUBIC finds its rate again
cloonix cli %s cnf cable A2B loss=0
cloonix cli %s ssh client "iperf3 -c 10.0.0.2 -t 10 -C cubic"
""" % (NET, NET))


main()
