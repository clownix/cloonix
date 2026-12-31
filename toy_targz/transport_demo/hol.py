#!/usr/bin/env python3
r"""hol - head-of-line blocking: one lost packet, TCP and QUIC.

    ./hol.py [net]     the net defaults to nemo

One connection carries ten independent streams, the way a page carries its
images and scripts: server sends a message of 100 bytes every 10 ms, to the
streams in turn, each flushed in its own packet, the time of sending in it.
The cable loses 2% of what goes from server to client. Over TCP the ten
streams are one byte stream: a lost packet holds back everything behind it
until it is sent again. Over QUIC each stream is ordered on its own: the
loss holds back its stream only. The containers share the clock of the
host, so client measures the one-way delay of each message.
https://www.rfc-editor.org/rfc/rfc9000#section-2.2

    client 10.0.0.1 -- lanA -- [cable] -- lanB -- server 10.0.0.2
                  25 ms each way, B2A 2% lost    tcp 5000, quic udp 5001

  ACT 1  1000 messages over TCP: the late ones, more than 30 ms over the
         fastest, come in bursts across all the streams.
  ACT 2  1000 messages over QUIC (aioquic): about one late message per
         lost packet, alone.
  ACT 3  the two counts side by side.

Image: transport_trixie (python3-aioquic)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth0 sniff=on
    cloonix cli nemo sniff server eth0 --dump "tcp port 5000"

  A segment that the client acknowledges again and again, three duplicate
  ACKs, before the server sends it a second time: every message after it
  waited in the receive buffer of the client, whatever its stream.
"""
import os
import sys

# What every demo shares is in demos/lib/demolib.py, toylib.py, translib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from translib import (
    cable, cable_set, certificate, install, json_of, late, longest_run,
    median, opening, proof, say, streams_hit, verdict)

HISTORY = """\
Head-of-line blocking is as old as the queue; on the web it got its name
when SPDY, Mike Belshe and Roberto Peon at Google in 2009, put all the
requests of a page on one TCP connection: one loss stalled them all. HTTP/2
inherited the problem in 2015. QUIC gave each stream its own ordering, so
that a loss stalls only the stream it hits.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3"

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
    client -- [ 25 ms, 2% lost toward client ] -- server
  Ten streams on one connection: TCP stalls them all, QUIC one.
"""
COUNT = 1000


def measure(mode, port):
    """(delays, late indexes) of COUNT messages over mode."""
    delays = json_of(CLIENT, "python3 /root/quicdemo.py hol-get %s 10.0.0.2 "
                             "%d %d" % (mode, port, COUNT))
    if not delays:
        raise RuntimeError("hol-get %s gave no measure" % mode)
    return delays, late(delays)


def show(name, delays, slow):
    ms = [d[1] for d in delays]
    proof("%s, %d messages:" % (name, len(delays)),
          "fastest %.1f ms, median %.1f ms, slowest %.1f ms\n"
          "late, 30 ms over the fastest: %d, the longest run of them %d,\n"
          "streams they belong to: %s"
          % (min(ms), median(ms), max(ms), len(slow), longest_run(slow),
             " ".join(str(s) for s in streams_hit(delays, slow)) or "none"))


def main():
    opening()
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=25)

    step("server: ten streams over tcp 5000 and over quic udp 5001")
    certificate(SERVER)
    install(SERVER, "quicdemo.py")
    install(CLIENT, "quicdemo.py")
    ssh(SERVER, "nohup python3 /root/quicdemo.py hol-serve tcp 5000 "
                "</dev/null >/var/log/hol_tcp.log 2>&1 &")
    ssh(SERVER, "nohup python3 /root/quicdemo.py hol-serve quic 5001 "
                "</dev/null >/var/log/hol_quic.log 2>&1 &")
    ssh(CLIENT, "ping -c 2 -W 1 10.0.0.2 >/dev/null", check=False)
    cable_set(CABLE, "B2A", loss=200)
    hold()

    step("act 1: over TCP, 1000 messages, 2% lost")
    tcp, tcp_late = measure("tcp", 5000)
    show("TCP", tcp, tcp_late)
    hold()

    step("act 2: over QUIC, the same messages, the same loss")
    quic, quic_late = measure("quic", 5001)
    show("QUIC", quic, quic_late)
    hold()

    step("act 3: side by side")
    say("late messages: TCP %d, QUIC %d" % (len(tcp_late), len(quic_late)))
    hold()

    verdict([("the 1000 messages over TCP", len(tcp) == COUNT),
             ("the 1000 messages over QUIC", len(quic) == COUNT),
             ("TCP: losses held back messages of every stream",
              len(streams_hit(tcp, tcp_late)) >= 8),
             ("TCP: the late ones come in runs of 3 or more",
              longest_run(tcp_late) >= 3),
             ("QUIC: twice fewer late messages than TCP at least",
              2 * len(quic_late) < len(tcp_late)),
             ("QUIC: no run longer than 2", longest_run(quic_late) <= 2)])
    story("""
the network is left up. Things to try:

no loss: the two measures meet
cloonix cli %s cnf cable B2A loss=0
cloonix cli %s ssh client "python3 /root/quicdemo.py hol-get tcp 10.0.0.2 5000 300"
5%% lost: the gap grows
cloonix cli %s cnf cable B2A loss=500
""" % (NET, NET, NET))


main()
