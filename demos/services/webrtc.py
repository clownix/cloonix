#!/usr/bin/env python3
r"""webrtc - a video call between two homes behind their NATs: ICE, STUN, then TURN

    ./webrtc.py [net]          the net defaults to nemo

Two machines in two homes, each behind the NAT of its box, an internet
between the boxes, a server of STUN and TURN on it that also carries the
signalling of the call::

     pcA 10.1.0.2 -- lan_a -- natA -- lan_wan -- natB -- lan_b -- pcB 10.2.0.2
                                198.51.100.1  |  198.51.100.2
                                       turn 198.51.100.10

pcA calls pcB with the webrtcbin of GStreamer, as a browser does: an
offer and an answer of SDP through the signalling, then each side
gathers its candidates, its own address, host, the address its NAT
gives it as the STUN server sees it, srflx, and with TURN an address on
the relay, relay; ICE pairs them, checks each pair with a STUN Binding
from both sides, selects one; DTLS agrees the keys of SRTP on it, and
the video of pcA flows, VP8 at 25 frames a second:

  ACT 1  NATs keeping the port of a machine whatever it talks to, a
         filter for what nobody asked: the checks of both sides open
         the way, the pair of host and srflx is selected, the call goes
         straight from box to box.
  ACT 2  the NATs made symmetric, a new port for each place a machine
         talks to: the srflx address is good for the STUN server alone,
         every check is dropped, no frame passes.
  ACT 3  the same NATs, TURN given: each side allocates an address on
         the relay, the pair with a relay is selected, the video goes
         through the server. The relay refuses the private addresses of
         the homes as peers, as a public relay is told to: it has no way
         to them, and coturn ends an allocation whose relay cannot send.

Image: media_trixie (GStreamer webrtcbin, coturn, nftables, rtcpeer)
Size:  5 containers, 3 lans

THE PACKET TO CATCH
-------------------
  The checks of ICE on the internet, the one with USE-CANDIDATE the pair
  nominated, then DTLS and the RTP of the call; in act 3 the Allocate of
  TURN and its ChannelData. In the webshark of natA eth1, filter

    stun.att.type == 0x0025

    cloonix cli nemo cnf natA eth1 sniff=on
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, put, run, ssh, step,
    story, wait_answer)

HISTORY = """\
Google bought Global IP Solutions in 2010 and opened its code as WebRTC in
2011: a call between two browsers, with no plugin. The IETF wrote how it
crosses the network: ICE, STUN, TURN, DTLS, SRTP. The W3C made it a standard
in January 2021.

Today: the video calls of the web run on it; those that no direct way joins go
through a relay.
"""

ADDR = {"pcA": "10.1.0.2", "pcB": "10.2.0.2", "turn": "198.51.100.10"}

# a box: what goes out on eth1 masqueraded, nothing comes in unasked
NAT = """table ip nat {
    chain post {
        type nat hook postrouting priority 100;
        oifname eth1 masquerade
    }
}
table ip filter {
    chain input {
        type filter hook input priority 0;
        iifname eth1 ct state new drop
    }
    chain forward {
        type filter hook forward priority 0;
        iifname eth1 ct state new drop
    }
}
"""
# the same box symmetric: a port drawn for each flow
SYMMETRIC = NAT.replace("oifname eth1 masquerade",
                        "oifname eth1 masquerade fully-random")


def call(extra, secs=15):
    """pcB answers in the background, pcA offers; the lines of both, the
    summary of pcB: (state, local, remote, frames)."""
    ssh("pcB", "rtcpeer answer 198.51.100.10 %s --seconds %d "
        "</dev/null >/tmp/answer.log 2>&1 &" % (extra, secs + 4))
    time.sleep(2)
    out_a = ssh("pcA", "rtcpeer offer 198.51.100.10 %s --seconds %d"
                % (extra, secs), check=False)
    time.sleep(5)
    out_b = ssh("pcB", "cat /tmp/answer.log", check=False)
    for who, out in (("pcA", out_a), ("pcB", out_b)):
        story("    %s:" % who)
        for l in out.splitlines():
            if "candidate" in l or "pair" in l or "ice " in l or \
               "frames" in l:
                story("    " + l)
    story()
    m = re.search(r"summary state=(\S+) local=(\S+) remote=(\S+) "
                  r"frames=(\d+)", out_b)
    if not m:
        sys.exit("pcB gave no summary of its call:\n%s" % out_b[-600:])
    return m.group(1), m.group(2), m.group(3), int(m.group(4))


def boxes(rules):
    for nat in ("natA", "natB"):
        put(nat, "/tmp/nat.nft", rules)
        ssh(nat, "nft flush ruleset && nft -f /tmp/nat.nft && conntrack -F "
            ">/dev/null 2>&1; true")


def main():
    step("checking the net and the image")
    need_image("media_trixie")
    story(HISTORY)
    story("""
     pcA -- lan_a -- natA -- lan_wan -- natB -- lan_b -- pcB
                                 |
                               turn

    Two homes, each behind its box, and a video call between them.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf pcA x=-480 y=0
cloonix cli {NET} cnf lan_a x=-360 y=0
cloonix cli {NET} cnf natA x=-200 y=0
cloonix cli {NET} cnf lan_wan x=0 y=0
cloonix cli {NET} cnf natB x=200 y=0
cloonix cli {NET} cnf lan_b x=360 y=0
cloonix cli {NET} cnf pcB x=480 y=0
cloonix cli {NET} cnf turn x=0 y=160
cloonix cli {NET} cnf pcA eth0 angle=90
cloonix cli {NET} cnf natA eth0 angle=270
cloonix cli {NET} cnf natA eth1 angle=90
cloonix cli {NET} cnf natB eth1 angle=270
cloonix cli {NET} cnf natB eth0 angle=90
cloonix cli {NET} cnf pcB eth0 angle=270
cloonix cli {NET} cnf turn eth0 angle=0
""")

    step("five containers, three lans")
    run(f"""
cloonix cli {NET} add cnt pcA eth=1 media_trixie
cloonix cli {NET} add cnt natA eth=2 media_trixie
cloonix cli {NET} add cnt turn eth=1 media_trixie
cloonix cli {NET} add cnt natB eth=2 media_trixie
cloonix cli {NET} add cnt pcB eth=1 media_trixie
cloonix cli {NET} plug pcA eth0 lan_a
cloonix cli {NET} plug natA eth0 lan_a
cloonix cli {NET} plug natA eth1 lan_wan
cloonix cli {NET} plug turn eth0 lan_wan
cloonix cli {NET} plug natB eth1 lan_wan
cloonix cli {NET} plug natB eth0 lan_b
cloonix cli {NET} plug pcB eth0 lan_b
""")
    for n in ("pcA", "natA", "turn", "natB", "pcB"):
        wait_answer(n)
    run(f"""
cloonix cli {NET} ssh pcA "ip addr add 10.1.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pcA "ip route add default via 10.1.0.1"
cloonix cli {NET} ssh natA "ip addr add 10.1.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh natA "ip addr add 198.51.100.1/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh natA "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh natB "ip addr add 10.2.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh natB "ip addr add 198.51.100.2/24 dev eth1 && ip link set dev eth1 up"
cloonix cli {NET} ssh natB "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh pcB "ip addr add 10.2.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pcB "ip route add default via 10.2.0.1"
cloonix cli {NET} ssh turn "ip addr add 198.51.100.10/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh turn "turnserver -o -n --listening-ip=198.51.100.10 --relay-ip=198.51.100.10 --user=demo:cloonix --realm=cloonix --lt-cred-mech --fingerprint --denied-peer-ip=10.0.0.0-10.255.255.255 --no-tls --no-dtls --no-cli --simple-log --log-file=/var/log/turn.log"
cloonix cli {NET} ssh turn "rtcsignal </dev/null >/var/log/rtcsignal.log 2>&1 &"
""")
    boxes(NAT)

    step("act 1: the boxes keep the port, the call goes straight")
    state, local, remote, frames = call("--stun 198.51.100.10")
    story("    Each side sent its checks to the srflx of the other: the first")
    story("    of pcA opened natA for natB, the next of pcB came in. pcB")
    story("    selected %s, %s: the video from natA to natB" % (local, remote))
    story("    directly, %d frames decoded." % frames)
    if frames < 100 or not re.match(r"(srflx|prflx):198\.51\.100\.1:",
                                    remote):
        failed("act 1: pcB with %d frames, 100 at least wanted, its "
               "remote %s, the srflx or prflx of natA wanted, ice %s"
               % (frames, remote, state))
    hold()

    step("act 2: symmetric boxes, STUN alone")
    boxes(SYMMETRIC)
    state, local, remote, frames = call("--stun 198.51.100.10")
    story("    natA gave pcA one port for the STUN server and another for")
    story("    natB: the srflx address pcB checks is no way to pcA, and natB")
    story("    drops what natA sends from a port it never talked to. ICE %s,"
          % state)
    story("    %d frames." % frames)
    if frames or state in ("connected", "completed"):
        failed("act 2: pcB with ice %s and %d frames, no call wanted "
               "between symmetric boxes" % (state, frames))
    hold()

    step("act 3: symmetric boxes, TURN given")
    state, local, remote, frames = call(
        "--stun 198.51.100.10 --turn demo:cloonix@198.51.100.10")
    story("    Each side allocated an address on the relay of turn, its")
    story("    permission for the box of the other, the homes' own 10.x")
    story("    refused: the pair of a relay was selected, %s" % local)
    story("    and %s; %d frames through turn." % (remote, frames))
    if frames < 100 or "relay" not in local + remote:
        failed("act 3: pcB with %d frames, 100 at least wanted, its pair "
               "%s %s, a relay wanted, ice %s; what turn said:\n%s"
               % (frames, local, remote, state,
                  ssh("turn", "grep -v refresh /var/log/turn.log | "
                      "tail -n 20", check=False)))

    story(f"""
The five containers are left in place, the boxes symmetric. Things to
try:

  the checks, the nomination and the relay in the webshark of natA eth1,
  filter stun, then dtls || rtp:
cloonix cli {NET} cnf natA eth1 sniff=on

  the relay alone, as a browser told iceTransportPolicy relay:
cloonix cli {NET} ssh pcB "rtcpeer answer 198.51.100.10 --turn demo:cloonix@198.51.100.10 --relay --seconds 20 </dev/null >/tmp/answer.log 2>&1 &"
cloonix cli {NET} ssh pcA "rtcpeer offer 198.51.100.10 --turn demo:cloonix@198.51.100.10 --relay --seconds 15"

  the allocations of the relay:
cloonix cli {NET} ssh turn "tail -n 20 /var/log/turn.log"
""")

if __name__ == "__main__":
    guarded(main, ["pcA", "natA", "turn", "natB", "pcB"])
