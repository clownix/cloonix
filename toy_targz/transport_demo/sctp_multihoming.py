#!/usr/bin/env python3
r"""sctp_multihoming - SCTP: one association over two networks, a cable pulled.

    ./sctp_multihoming.py [net]     the net defaults to nemo

An SCTP association knows all the addresses of each end, given in the INIT
and the INIT ACK. Data goes to the primary address of the peer; HEARTBEAT
chunks watch the others. When the primary path stops answering, the
retransmissions go to another address, and after path_max_retrans failures
the path is marked inactive: the messages flow on by the other network.
This is the redundancy that the signalling of telephony asked for: SIGTRAN
carries SS7 over SCTP, the 4G and 5G cores speak S1AP, NGAP and Diameter
over it. client sends a message of 100 bytes every 10 ms; at 5 s the cable
of its eth0 is pulled. The same with TCP first.
https://www.rfc-editor.org/rfc/rfc9260#section-6.4

    client eth0 10.0.1.1 ---- lan1 ---- server eth0 10.0.1.2
           ^ pulled 5 s in
    client eth1 10.0.2.1 ---- lan2 ---- server eth1 10.0.2.2

  ACT 1  TCP to 10.0.1.2, 1000 messages: after the pull, none arrives.
  ACT 2  the cable back; SCTP to 10.0.1.2, 1500 messages: after the pull
         the messages go on by lan2, a gap of a few hundred ms, none lost.
  ACT 3  /proc/net/sctp/remaddr of client: 10.0.1.2 inactive, 10.0.2.2
         active.

Image: transport_trixie (python3)
Size:  2 containers, 2 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth1 sniff=on
    cloonix cli nemo sniff server eth1 --dump "ip proto 132"

  Before the pull, HEARTBEAT and HEARTBEAT ACK only, every second; after
  it, the DATA chunks retransmitted to 10.0.2.2, then all the new ones.
  Its webshark: sctp.chunk_type == 4, the HEARTBEATs.

Important
  SCTP is a module of the kernel of the host, which a container cannot
  load: sudo modprobe sctp.
"""
import json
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
from demolib import NET, hold, run, ssh, step, story
from translib import (
    install, need_module, opening, proof, say, verdict)

HISTORY = """\
SCTP came out of the SIGTRAN group of the IETF, to carry the signalling of
telephone networks over IP: RFC 2960 of Randall Stewart, Qiaobing Xie and
others in 2000, RFC 4960 in 2007, RFC 9260 in 2022. Multihoming was its
answer to the redundant links of SS7. Linux has had it since 2.5, the
lksctp project of La Monte Yarroll, Jon Grimm and Sridhar Samudrala.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3"
HOST_MODULES = ("sctp",)

CLIENT, SERVER = "client", "server"
ALL = (CLIENT, SERVER)
WIRING = {
    CLIENT: [(0, "lan1", "10.0.1.1/24"), (1, "lan2", "10.0.2.1/24")],
    SERVER: [(0, "lan1", "10.0.1.2/24"), (1, "lan2", "10.0.2.2/24")],
}
GATEWAY = {}
LAYOUT = {CLIENT: (-260, 160), "lan1": (0, 60), "lan2": (0, 260),
          SERVER: (260, 160)}
ETHS = {(CLIENT, "eth0"): 60, (CLIENT, "eth1"): 120,
        (SERVER, "eth0"): 300, (SERVER, "eth1"): 240}
CARD = r"""
    client =X= lan1 ==== server     lan1 pulled 5 s in
           === lan2 ====
  TCP stops with its path; the SCTP association goes on by lan2.
"""
# Shorter timers than the defaults, the failover in a second or two:
# retransmission timeout from 200 ms to 1 s, a heartbeat every second, a
# path down after 2 retransmissions.
SYSCTL = ("sysctl -w net.sctp.rto_initial=500 net.sctp.rto_min=200 "
          "net.sctp.rto_max=1000 net.sctp.hb_interval=1000 "
          "net.sctp.path_max_retrans=2 >/dev/null")
PULL = 5


def arrivals(log):
    """[(seq, time)] of a msgsink log."""
    out = []
    for line in ssh(SERVER, "cat %s" % log, check=False).split("\n"):
        try:
            d = json.loads(line)
            out.append((d["seq"], d["t"]))
        except (ValueError, KeyError):
            continue
    return out


def pulled(proto, port, count, log):
    """count messages of proto, eth0 of client unplugged PULL s in: the
    arrivals and the time of the pull."""
    ssh(SERVER, "rm -f %s; nohup python3 /root/flowdemo.py msgsink %s %d %s "
                "</dev/null >/dev/null 2>&1 &" % (log, proto, port, log))
    time.sleep(1)
    t = threading.Thread(target=lambda: ssh(
        CLIENT, "timeout %d python3 /root/flowdemo.py msgsend %s 10.0.1.2 "
                "%d %d" % (count // 100 + 15, proto, port, count),
        check=False))
    t.start()
    time.sleep(PULL)
    cut = time.time()
    run("cloonix cli %s unplug client eth0" % NET, check=False)
    t.join()
    return arrivals(log), cut


def main():
    opening()
    need_module(CLIENT, "test -d /proc/sys/net/sctp",
                "sctp")
    install(CLIENT, "flowdemo.py")
    install(SERVER, "flowdemo.py")
    for node in ALL:
        ssh(node, SYSCTL)
    hold()

    step("act 1: TCP, 1000 messages, lan1 pulled %d s in" % PULL)
    tcp, cut = pulled("tcp", 7001, 1000, "/root/tcp.log")
    tcp_after = [s for s, t in tcp if t > cut + 1]
    say("TCP: %d messages arrived, %d of them more than 1 s after the pull"
        % (len(tcp), len(tcp_after)))
    hold()

    step("act 2: the cable back; SCTP, 1500 messages, the same pull")
    run("cloonix cli %s plug client eth0 lan1" % NET, check=False)
    time.sleep(2)
    sctp, cut = pulled("sctp", 7000, 1500, "/root/sctp.log")
    times = [t for _s, t in sctp]
    gap = max((b - a for a, b in zip(times, times[1:])), default=0)
    seqs = sorted(s for s, _t in sctp)
    say("SCTP: %d messages arrived, %d after the pull; the longest gap "
        "%.2f s" % (len(sctp), len([t for t in times if t > cut]), gap))
    hold()

    step("act 3: the paths as client sees them")
    rem = ssh(CLIENT, "cat /proc/net/sctp/remaddr", check=False)
    proof("client, /proc/net/sctp/remaddr, STATE 2 active, 0 inactive:", rem)
    proof("client, /proc/net/sctp/assocs, the primary marked *:",
          ssh(CLIENT, "cat /proc/net/sctp/assocs", check=False))
    lines = rem.split("\n")
    col = lines[0].split().index("STATE") if "STATE" in lines[0] else -1
    state = {}
    for line in lines[1:]:
        f = line.split()
        if col >= 0 and len(f) > col:
            state[f[0]] = f[col]
    hold()

    verdict([("TCP: messages arrived before the pull", len(tcp) > 300),
             ("TCP: none more than 1 s after it", not tcp_after),
             ("SCTP: the 1500 messages, none lost",
              seqs == list(range(1500))),
             ("SCTP: messages after the pull", any(t > cut + 1
                                                   for t in times)),
             ("SCTP: no gap of 3 s", gap < 3),
             ("client: 10.0.1.2 inactive, 10.0.2.2 active",
              state.get("10.0.1.2") == "0" and state.get("10.0.2.2") == "2")])
    story("""
the network is left up, lan1 pulled, the association kept 10 min.
Things to try:

the counters of SCTP on client: retransmissions, heartbeats
cloonix cli %s ssh client "cat /proc/net/sctp/snmp"
the cable back: a heartbeat later, 10.0.1.2 is active (2) again
cloonix cli %s plug client eth0 lan1
cloonix cli %s ssh client "cat /proc/net/sctp/remaddr"
""" % (NET, NET, NET))


main()
