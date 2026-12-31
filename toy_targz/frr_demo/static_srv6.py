#!/usr/bin/env python3
r"""static_srv6 - SRv6 traffic engineering: the path written in the packet.

    ./static_srv6.py [net]     the net defaults to nemo

The FRR User Guide, page static, section "SRv6 Route Commands": a static
route of staticd with segments, the list of the SRv6 segments a packet must
visit. zebra installs it as a seg6 encapsulation: r1 wraps the IPv6 packet
of h1 in an outer IPv6 header and a Segment Routing Header, RFC 8754,
holding the three segments. Each segment is an address of a router, a SID,
and names what that router does, RFC 8986: End on r5 and r3, take the next
segment and forward; End.DT6 on r4, take the inner packet out and route
it. These behaviours are routes of the Linux kernel, seg6local, written
with ip route. The core routes with OSPFv3 and knows nothing of the path.
https://docs.frrouting.org/en/latest/static.html#srv6-route-commands

              r2
            /    \                     short: r1 r2 r4
    h1 -- r1      r4 -- h4
            \    /                     segments: fc00:5::e fc00:3::e fc00:4::d6
             r5 - r3

  h1 2001:db8:a::10, h4 2001:db8:b::10; the link of rN and rM is
  2001:db8:NM::/64, rN being ::N; rN owns the locator fc00:N::/64, on lo,
  its End SID fc00:N::e; r4 also has the End.DT6 SID fc00:4::d6.

  ACT 1  OSPFv3 only: the pings of h1, 1000 bytes, cross r2.
  ACT 2  r1 adds the static route of the doc, h4's network out of eth1
         with the segments fc00:5::e/fc00:3::e/fc00:4::d6: the requests go
         r1 r5 r3 r4, an SRH in each; caught entering r5, r3 and r4, the
         outer destination is the active segment and Segments Left counts
         down, 2, 1, 0. The replies come back over r2: the source alone
         chose the path.
  ACT 3  the static route removed: the requests cross r2 again.

Image: frr_trixie (zebra, ospf6d, staticd)
Size:  7 containers, 7 lans

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf r5 eth0 sniff=on
    cloonix cli nemo sniff r5 eth0 --dump "ip6 proto 43"

  An echo request of h1 in ACT 2, inside an outer IPv6 header from r1 to
  fc00:5::e whose next header is 43, the routing header of type 4, the
  SRH: three segments, Segments Left 2.

Important
  No MPLS, no module to load: SRv6 is IPv6, the seg6 encapsulation is in
  the kernel since Linux 4.10, seg6local since 4.14. The demo turns
  seg6_enabled on in every router.
"""
import os
import socket
import sys

# What every demo shares is in demos/lib/demolib.py, frrlib.py on top.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, count_on, frr_setup, grab_on, hold, in_parallel, \
    reached, ssh, step, story
from frrlib import conf, forwarding, has, opening, proof, until, verdict, \
    vtysh

HISTORY = """\
Segment routing was proposed by Clarence Filsfils at Cisco in 2013: the
path in the packet, no state in the core. Its IPv6 form, SRv6, writes each
segment as an IPv6 address in a Segment Routing Header, RFC 8754 of 2020,
and gives each address a behaviour, End, End.X, End.DT6, the network
programming of RFC 8986 of 2021. Linux has SRv6 since 4.10, in 2017, and
its seg6local behaviours since 4.14, the work of David Lebrun at UCLouvain.

Today: SRv6 runs in the backbones of operators and in data centres; in
Linux every router is an SRv6 node with nothing to install.
"""

ROOTFS_CHOICES = ("frr_trixie",)
TOOL = "vtysh"

H1, H4 = "h1", "h4"
R1, R2, R3, R4, R5 = "r1", "r2", "r3", "r4", "r5"
ROUTERS = (R1, R2, R3, R4, R5)
ALL = ROUTERS + (H1, H4)
L12, L15, L24, L35, L34 = "lan12", "lan15", "lan24", "lan35", "lan34"
LH1, LH4 = "lanh1", "lanh4"

WIRING = {
    R1: [(0, L12, "2001:db8:12::1/64"), (1, L15, "2001:db8:15::1/64"),
         (2, LH1, "2001:db8:a::1/64")],
    R2: [(0, L12, "2001:db8:12::2/64"), (1, L24, "2001:db8:24::2/64")],
    R5: [(0, L15, "2001:db8:15::5/64"), (1, L35, "2001:db8:35::5/64")],
    R3: [(0, L35, "2001:db8:35::3/64"), (1, L34, "2001:db8:34::3/64")],
    R4: [(0, L24, "2001:db8:24::4/64"), (1, L34, "2001:db8:34::4/64"),
         (2, LH4, "2001:db8:b::1/64")],
    H1: [(0, LH1, "2001:db8:a::10/64")],
    H4: [(0, LH4, "2001:db8:b::10/64")],
}
# demolib writes GATEWAY with ip route, IPv4: the hosts get theirs with -6
GATEWAY = {}
HOST_GW = {H1: "2001:db8:a::1", H4: "2001:db8:b::1"}
NUM = {R1: 1, R2: 2, R3: 3, R4: 4, R5: 5}
EDGE = {R1: 2, R4: 2}
H4_NET = "2001:db8:b::/64"
H4_ADDR = "2001:db8:b::10"
SEGMENTS = ("fc00:5::e", "fc00:3::e", "fc00:4::d6")
STATIC = "ipv6 route %s eth1 segments %s" % (H4_NET, "/".join(SEGMENTS))
BIG = "greater 1000"
REQ = "dst host %s and %s" % (H4_ADDR, BIG)
REP = "src host %s and %s" % (H4_ADDR, BIG)
SRH = "ip6 proto 43"
# entering r5, r3, r4: the active segment, Segments Left
HOPS = ((R5, 0, SEGMENTS[0], 2), (R3, 0, SEGMENTS[1], 1),
        (R4, 1, SEGMENTS[2], 0))

LAYOUT = {
    H1: (-560, 0), LH1: (-440, 0), R1: (-300, 0),
    L12: (-150, -110), R2: (0, -200), L24: (150, -110),
    R4: (300, 0), LH4: (440, 0), H4: (560, 0),
    L15: (-220, 130), R5: (-110, 220), L35: (0, 220), R3: (110, 220),
    L34: (220, 130),
}
ETHS = {
    (H1, "eth0"): 90, (R1, "eth2"): 270, (R1, "eth0"): 45, (R1, "eth1"): 135,
    (R2, "eth0"): 225, (R2, "eth1"): 135, (R4, "eth0"): 315,
    (R4, "eth1"): 225, (R4, "eth2"): 90, (H4, "eth0"): 270,
    (R5, "eth0"): 315, (R5, "eth1"): 90, (R3, "eth0"): 270, (R3, "eth1"): 45,
}

CARD = r"""
              r2
            /    \
    h1 -- r1      r4 -- h4      (OSPFv3, staticd on r1)
            \    /
             r5 - r3

  The shortest way is over r2; a static route of r1 with three SRv6
  segments sends h4's traffic over r5 and r3, the path in the packet.
"""

def frr_conf(node):
    c = ["hostname %s" % node]
    for num, _lan, _a in WIRING[node]:
        if EDGE.get(node) == num:
            continue
        c += ["interface eth%d" % num,
              " ipv6 ospf6 area 0",
              " ipv6 ospf6 network point-to-point",
              " ipv6 ospf6 hello-interval 1",
              " ipv6 ospf6 dead-interval 4"]
    c += ["router ospf6",
          " ospf6 router-id %d.%d.%d.%d" % ((NUM[node],) * 4),
          " redistribute connected"]
    return "\n".join(c)

def configure(node):
    """Forwarding and SRv6 on, the locator on lo, the SIDs as seg6local
    routes of the kernel, frr started."""
    n = NUM[node]
    forwarding(node)
    ssh(node, "sysctl -w net.ipv6.conf.all.seg6_enabled=1 "
              "net.ipv6.conf.default.seg6_enabled=1 %s >/dev/null"
              % " ".join("net.ipv6.conf.eth%d.seg6_enabled=1" % num
                         for num, _l, _a in WIRING[node]))
    ssh(node, "ip -6 addr add fc00:%d::1/64 dev lo" % n)
    ssh(node, "ip -6 route add fc00:%d::e/128 encap seg6local action End "
              "dev eth0" % n)
    if node == R4:
        ssh(node, "ip -6 route add fc00:4::d6/128 encap seg6local action "
                  "End.DT6 table 254 dev eth0")
    frr_setup(node, ["ospf6d", "staticd"], frr_conf(node))

def host(node):
    ssh(node, "ip -6 route add default via %s" % HOST_GW[node])

def ping():
    return ssh(H1, "ping -c 5 -W 1 -s 1000 %s" % H4_ADDR, check=False)

def count(node, num, filt):
    """Packets matching filt on node ethnum during the pings of h1."""
    got = count_on(node, num, filt, ping, settle=1.0)
    if got is None:
        return 0, ping()
    story("    %d packet(s) \"%s\" on %s eth%d during the pings."
          % (got["count"], filt, node, num))
    return got["count"], got["out"]

def first_srh(data):
    """(outer source, outer destination, Segments Left, the segments in the
    order of the path) of the first frame of data, None if it has no SRH.
    The SRH lists the segments last first."""
    if len(data) < 62 or data[12:14] != b"\x86\xdd" or data[20] != 43:
        return None
    srh = data[54:]
    if len(srh) < 8 or srh[2] != 4 or len(srh) < 8 + 16 * (srh[4] + 1):
        return None
    six = lambda b: socket.inet_ntop(socket.AF_INET6, bytes(b))
    segs = [six(srh[8 + 16 * i:24 + 16 * i]) for i in range(srh[4] + 1)]
    return six(data[22:38]), six(data[38:54]), srh[3], segs[::-1]

def srh_on(node, num):
    """The SRH of the first packet entering node by ethnum, how many had
    one, the ping."""
    got = grab_on(node, num, SRH, ping, settle=1.0)
    if got is None:
        return None, 0, ping()
    story("    %d packet(s) \"%s\" on %s eth%d during the pings."
          % (got["count"], SRH, node, num))
    return first_srh(got["data"]), got["count"], got["out"]

def via_r2():
    return has(R1, "show ipv6 route %s" % H4_NET, ["ospf6", "via eth0"])

def main():
    opening()

    step("act 1: OSPFv3 only, h1 reaches h4 over r2")
    in_parallel(configure, list(ROUTERS), "frr start")
    in_parallel(host, [H1, H4], "default route")
    ok_ospf = until(via_r2, 120)
    ok_loc = until(lambda: has(R1, "show ipv6 route fc00:3::/64",
                               ["ospf6"]), 60)
    proof("r1, its route to h4, by OSPFv3 over r2:",
          vtysh(R1, "show ipv6 route %s" % H4_NET))
    proof("r5, its End SID, a route of its kernel:",
          ssh(R5, "ip -6 route show fc00:5::e", check=False))
    until(lambda: reached(ssh(H1, "ping -c 1 -W 1 %s" % H4_ADDR,
                              check=False)), 30, 1)
    n_r2, out = count(R2, 0, REQ)
    n_r5, _o = count(R5, 0, BIG)
    proof("h1 -> h4:", out)
    ok_ping1 = reached(out)
    hold()

    step("act 2: r1 adds the static route with three segments")
    conf(R1, STATIC)
    seg6 = "seg6 " + ",".join(SEGMENTS)
    ok_static = until(lambda: has(R1, "show ipv6 route static",
                                  [H4_NET, seg6]), 30)
    proof("r1, its static routes:", vtysh(R1, "show ipv6 route static"))
    kernel = ssh(R1, "ip -6 route show %s" % H4_NET, check=False)
    proof("r1, the same route in its kernel:", kernel)
    seen, n_srh = {}, {}
    for node, num, _d, _l in HOPS:
        seen[node], n_srh[node], out = srh_on(node, num)
        got = seen[node]
        proof("entering %s, the outer header and its SRH:" % node,
              "from %s to %s, Segments Left %d, segments %s"
              % (got[0], got[1], got[2], " ".join(got[3]))
              if got else "nothing caught")
    n2_req, _o = count(R2, 0, REQ)
    n2_rep, out = count(R2, 0, REP)
    proof("h1 -> h4, the long way:", out)
    ok_ping2 = reached(out)
    hold()

    step("act 3: the static route removed, back over r2")
    conf(R1, "no " + STATIC)
    ok_back = until(lambda: H4_NET not in vtysh(R1, "show ipv6 route static")
                    and "encap" not in ssh(R1, "ip -6 route show %s" % H4_NET,
                                           check=False), 30)
    n_r2_3, out = count(R2, 0, REQ)
    n_r5_3, _o = count(R5, 0, BIG)
    proof("h1 -> h4:", out)
    ok_ping3 = reached(out)

    verdict([("OSPFv3 routes h4 over r2", ok_ospf),
             ("the locators are in OSPFv3", ok_loc),
             ("act 1: the requests cross r2, nothing big r5",
              n_r2 > 0 and n_r5 == 0),
             ("h1 reaches h4", ok_ping1),
             ("r1 has the static route with its segments",
              ok_static and "encap seg6" in kernel),
             ("act 2: no request on r1-r2", n2_req == 0),
             ("the replies still come back over r2", n2_rep > 0)] +
            [("entering %s, in an SRH: destination %s, Segments Left %d"
              % (node, dst, left),
              n_srh[node] > 0 and bool(seen[node]) and
              seen[node][1:] == (dst, left, list(SEGMENTS)))
             for node, _n, dst, left in HOPS] +
            [("h1 reaches h4 the long way", ok_ping2),
             ("without the static route, the requests back over r2",
              ok_back and n_r2_3 > 0 and n_r5_3 == 0),
             ("h1 reaches h4", ok_ping3)])

    story("""
the network is left up, without the static route. Things worth trying:

two segments only, r3 then r4, OSPFv3 finding the way to r3:
cloonix cli %s ssh r1 "vtysh -c 'conf t' -c 'ipv6 route %s eth1 segments fc00:3::e/fc00:4::d6'"

the SIDs of r4, seg6local routes of its kernel:
cloonix cli %s ssh r4 "ip -6 route show | grep seg6local"

the SRH on the wire:
cloonix cli %s cnf r3 eth0 sniff=on
cloonix cli %s sniff r3 eth0 --dump "ip6 proto 43"
""" % (NET, H4_NET, NET, NET, NET))

main()
