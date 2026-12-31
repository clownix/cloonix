#!/usr/bin/env python3
r"""sctp_streams - SCTP: ten streams in one association, a loss stalls one.

    ./sctp_streams.py [net]     the net defaults to nemo

The experiment of hol.py, with SCTP in place of QUIC. An SCTP association
carries numbered streams, negotiated in the INIT; every message is sent on
one of them, sendmsg() with a SCTP_SNDINFO naming the stream, and the order
is kept within each stream only. server sends a message of 100 bytes every
10 ms, to the ten streams in turn; the cable loses 2% of what goes to
client. Over TCP a loss holds back all that follows it; over SCTP, only the
later messages of its own stream. SCTP had it in 2000, QUIC in 2013.
https://www.rfc-editor.org/rfc/rfc9260#section-1.5.2

    client 10.0.0.1 -- lanA -- [cable] -- lanB -- server 10.0.0.2
                  25 ms each way, B2A 2% lost    tcp 7002, sctp 7001

  ACT 1  1000 messages over TCP: the late ones, more than 30 ms over the
         fastest, in bursts across all the streams.
  ACT 2  1000 messages over SCTP: about one late message per loss.
  ACT 3  the two counts side by side.

Image: transport_trixie (python3)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth0 sniff=on
    cloonix cli nemo sniff server eth0 --dump "ip proto 132"

  The DATA chunks: a TSN for the association, and a stream number with
  its own sequence number, the SSN; a SACK with a gap block, then the DATA
  of the missing TSN again. Its webshark: sctp.data_sid, the stream of a
  DATA; sctp.sack_gap_block_start, the SACKs of a loss.

Important
  SCTP is a module of the kernel of the host, which a container cannot
  load: sudo modprobe sctp.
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
    cable, cable_set, install, json_of, late, longest_run, median,
    need_module, opening, proof, say, streams_hit, verdict)

HISTORY = """\
Multi-streaming was in SCTP from its first RFC, 2960 in 2000, Randall
Stewart and Qiaobing Xie among its authors: the telephone signalling of a
thousand calls on one association, a lost packet holding back one call, not
all of them. The web met the problem again with HTTP/2 over TCP, and QUIC
took the same answer.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3"
HOST_MODULES = ("sctp",)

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
  Ten SCTP streams: a loss holds back its stream only.
"""
COUNT = 1000
SYSCTL = "sysctl -w net.sctp.rto_min=200 net.sctp.rto_initial=500 >/dev/null"


def measure(proto, port):
    delays = json_of(CLIENT, "python3 /root/flowdemo.py hol-get %s 10.0.0.2 "
                             "%d %d" % (proto, port, COUNT))
    if not delays:
        raise RuntimeError("hol-get %s gave no measure" % proto)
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
    need_module(CLIENT, "test -d /proc/sys/net/sctp",
                "sctp")
    cable(CABLE, "lanA", "lanB")
    cable_set(CABLE, "both", delay=25)

    step("server: ten streams over tcp 7002 and over sctp 7001")
    install(SERVER, "flowdemo.py")
    install(CLIENT, "flowdemo.py")
    for node in ALL:
        ssh(node, SYSCTL)
    ssh(SERVER, "nohup python3 /root/flowdemo.py hol-serve tcp 7002 "
                "</dev/null >/var/log/hol_tcp.log 2>&1 &")
    ssh(SERVER, "nohup python3 /root/flowdemo.py hol-serve sctp 7001 "
                "</dev/null >/var/log/hol_sctp.log 2>&1 &")
    ssh(CLIENT, "ping -c 2 -W 1 10.0.0.2 >/dev/null", check=False)
    cable_set(CABLE, "B2A", loss=200)
    hold()

    step("act 1: over TCP, 1000 messages, 2% lost")
    tcp, tcp_late = measure("tcp", 7002)
    show("TCP", tcp, tcp_late)
    hold()

    step("act 2: over SCTP, the same messages, the same loss")
    sctp, sctp_late = measure("sctp", 7001)
    show("SCTP", sctp, sctp_late)
    hold()

    step("act 3: side by side")
    say("late messages: TCP %d, SCTP %d" % (len(tcp_late), len(sctp_late)))

    verdict([("the 1000 messages over TCP", len(tcp) == COUNT),
             ("the 1000 messages over SCTP", len(sctp) == COUNT),
             ("TCP: losses held back messages of every stream",
              len(streams_hit(tcp, tcp_late)) >= 8),
             ("TCP: the late ones come in runs of 3 or more",
              longest_run(tcp_late) >= 3),
             ("SCTP: twice fewer late messages than TCP at least",
              2 * len(sctp_late) < len(tcp_late)),
             ("SCTP: no run longer than 2", longest_run(sctp_late) <= 2)])
    story("""
the network is left up. Things to try:

the association: its streams and its paths
cloonix cli %s ssh client "cat /proc/net/sctp/assocs"
5%% lost: the gap grows
cloonix cli %s cnf cable B2A loss=500
cloonix cli %s ssh client "python3 /root/flowdemo.py hol-get sctp 10.0.0.2 7001 300"
""" % (NET, NET, NET))


main()
