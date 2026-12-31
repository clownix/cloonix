#!/usr/bin/env python3
r"""dualstack - two phones of IPv4 and IPv6: a /64 each, no NAT.

    ./dualstack.py [net]           the net defaults to nemo

One cell, a PDN and two UEs; a server on the PDN, the laptop of each
phone behind its UE::

                                                  U1 --- lan_ue1 --- pc1
     srv 172.17.0.2 --- lan_pdn --- P1 [ lte1 ]
         fd17::2                                  U2 --- lan_ue2 --- pc2

     pdn1  172.17.0.1  fd17::1/64, the PGW; the /64 of its UEs in fd16::/48
     ue1   fd16:0:0:1::/64          ue2   fd16:0:0:2::/64

A phone attaches with a PDN type: IPv4, or IPv4v6, both stacks. For
IPv6 the network gives no address: the phone gets an interface
identifier for its link-local address in the attach accept, then the
/64 of its own in a router advertisement of the PGW. Its modem says that
/64 again on its lan, so the laptop behind makes its address in it,
SLAAC, and routes through fe80::1, the modem:

  ACT 1  pdn1 of IPv4 only: pc1 reaches srv at 172.17.0.2 through the NAT
         of the PGW, its IPv6 has no route out of its lan.
  ACT 2  pdn1 ipv6=on, the two phones switched off and on: the attach of
         IPv4v6, each its /64; pc1 makes its address, pings srv at
         fd17::2 and srv pings pc1 at its own address, no NAT.
  ACT 3  pc1 pings pc2 in the /64 of ue2, the packets turned at the PGW.

Image: trixie
Size:  3 containers, 3 lans, 1 lte

THE PACKET TO CATCH
-------------------
  The router advertisement of the modem on the lan of ue1, the /64 of
  ue1 in it, then the neighbour solicitation and the echo of pc1:

    cloonix cli nemo cnf pc1 eth0 sniff=on
    cloonix cli nemo sniff pc1 eth0 --dump icmp6

  The PDN type and the interface identifier in the attach accept, the
  router solicitation and advertisement on the air; in the webshark of
  lte1, filter nas-eps.esm.pdn_type == 3 || icmpv6.type == 134:

    cloonix cli nemo cnf lte1 sniff=on
"""
import ipaddress
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the lte part in
# demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, hold, item_show, pings, place, run, ssh, step, story)
from ltelib import attached, events, now_of, wait_event

ROOTFS_CHOICES = ("trixie",)

HISTORY = """\
LTE gives a phone both kinds of address in one attach: one of IPv4, and a
whole /64 of IPv6 announced by the network. RFC 7278, of 2014, has the phone
share it with the machines behind it. Reliance Jio, in India, brought over 200
million subscribers to IPv6 in nine months, to June 2017.

Today: a laptop tethered to a phone has an IPv6 address of its own, with no
NAT.
"""

SRV, PC1, PC2 = "srv", "pc1", "pc2"
ALL = (SRV, PC1, PC2)
LTE = "lte1"
LAN_PDN, LAN_1, LAN_2 = "lan_pdn", "lan_ue1", "lan_ue2"
WIRING = {
    SRV: [(0, LAN_PDN, "172.17.0.2/24")],
    PC1: [(0, LAN_1, "172.16.0.2/24")],
    PC2: [(0, LAN_2, "172.16.0.3/24")],
}
GATEWAY = {PC1: "172.16.0.1", PC2: "172.16.0.1"}
ADDR = {SRV: "172.17.0.2", PC1: "172.16.0.2", PC2: "172.16.0.3"}
ATTACH = (("pdn1", LAN_PDN), ("ue1", LAN_1), ("ue2", LAN_2))
SRV6 = "fd17::2"
PREFIX = {PC1: ("ue1", "fd16:0:0:1::/64"), PC2: ("ue2", "fd16:0:0:2::/64")}
INET6 = re.compile(r"inet6 ([0-9a-f:]+)/64 scope global")

LAYOUT = {
    SRV: (-320, 0),
    LAN_PDN: (-160, 0),
    LTE: (0, 0),
    LAN_1: (160, -90),
    LAN_2: (160, 90),
    PC1: (320, -90),
    PC2: (320, 90),
}

ETHS = {
    (SRV, "eth0"): 90,
    (LTE, "pdn1"): 270,
    (LTE, "ue1"): 61,
    (LTE, "ue2"): 119,
    (PC1, "eth0"): 270,
    (PC2, "eth0"): 270,
}

def ipv6_on(node):
    """IPv6 on eth0, router advertisements taken, addresses of the mac."""
    ssh(node, "sysctl -w net.ipv6.conf.eth0.disable_ipv6=0 "
              "net.ipv6.conf.eth0.accept_ra=1 "
              "net.ipv6.conf.eth0.autoconf=1 "
              "net.ipv6.conf.eth0.addr_gen_mode=0 >/dev/null")

def global6(node):
    """The global addresses of eth0 a node can send from: a tentative one,
    its duplicate detection not done, is no source yet."""
    out = ssh(node, "ip -6 -o addr show dev eth0 scope global", check=False)
    return [m.group(1) for line in out.splitlines()
            for m in [INET6.search(line)]
            if m and not any(w in line for w in ("temporary", "tentative",
                                                  "dadfailed"))]

def slaac(node):
    """The address node made in the /64 of its UE: asked every second,
    20 s at most."""
    ue, net = PREFIX[node]
    for _ in range(20):
        for a in global6(node):
            if ipaddress.ip_address(a) in ipaddress.ip_network(net):
                return a
        time.sleep(1)
    sys.exit("%s made no address in %s, the /64 of %s:\n%s\n%s"
             % (node, net, ue, ssh(node, "ip -6 addr show dev eth0",
                                   check=False),
                item_show(LTE).get(ue, "no line of %s" % ue)))

def ping6(src, dst, name):
    """Five pings of src to an IPv6 address: none lost wanted."""
    out = ssh(src, "ping -6 -c 5 -i 1 -W 4 %s" % dst, check=False)
    story()
    for line in out.splitlines()[-3:]:
        story("      " + line)
    story()
    if " 0% packet loss" not in out:
        failed("%s to %s at %s: pings lost:\n%s" % (src, name, dst, out))

def main():
    step("checking the net and the image")
    check_net()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
                                             --- lan_ue1 --- pc1
     srv 172.17.0.2 --- lan_pdn --- [ lte1 ]
         fd17::2                             --- lan_ue2 --- pc2

    Two phones and their laptops, on a PDN of IPv4, then of IPv4 and
    IPv6: a /64 for each phone, given by a router advertisement.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("three containers, the lte, their lans")
    build(rootfs)
    for node in ALL:
        ipv6_on(node)
    ssh(SRV, "ip -6 addr add %s/64 dev eth0 nodad" % SRV6)
    ssh(SRV, "ip -6 route add fd16::/48 via fd17::1")
    r = run("cloonix cli %s add lte %s enbs=1 pdns=1 ues=2" % (NET, LTE), check=False)
    if r.returncode:
        sys.exit("add lte %s refused: %s"
                 % (LTE, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, LTE, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (LTE, side, lan, (r.stdout + r.stderr).strip()))
    attached(LTE, ("ue1", "ue2"))

    step("act 1: pdn1 of IPv4 only")
    loss, _ = pings(PC1, SRV)
    out = ssh(PC1, "ping -6 -c 1 -W 2 %s 2>&1" % SRV6, check=False)
    story("      pc1 to %s: %s" % (SRV6, (out.strip().splitlines()
                                         or ["nothing"])[-1]))
    story("      pc1, its addresses of IPv6: %s"
          % (", ".join(global6(PC1)) or "none but its fe80:: of the lan"))
    story()
    story("    The PDN type of the attach was IPv4: the modem answers no")
    story("    router solicitation, pc1 has no address nor route of IPv6")
    story("    out of its lan.")
    if loss or global6(PC1) or " 0% packet loss" in out:
        failed("act 1: pc1 %d %% lost to srv in IPv4, %s in IPv6, no "
               "loss and no IPv6 wanted" % (loss, global6(PC1)))

    step("act 2: pdn1 ipv6=on, the phones switched off and on")
    run("cloonix cli %s cnf %s pdn1 ipv6=on" % (NET, LTE), check=False)
    after = now_of(LTE)
    for ue in ("ue1", "ue2"):
        run("cloonix cli %s cnf %s %s power=off" % (NET, LTE, ue), check=False)
    for ue in ("ue1", "ue2"):
        if wait_event(LTE, "detach", ue, after, 10) is None:
            failed("%s never detached:\n%s" % (ue, item_show(LTE).get(ue)))
    for ue in ("ue1", "ue2"):
        run("cloonix cli %s cnf %s %s power=on" % (NET, LTE, ue), check=False)
    attached(LTE, ("ue1", "ue2"))
    state = {}
    for _ in range(10):
        state = item_show(LTE)
        if all(field(state.get(ue), "ip6") == net
               for ue, net in PREFIX.values()):
            break
        time.sleep(1)
    else:
        failed("the UEs without their /64:\n%s"
               % "\n".join(state.get(ue, "") for ue, _ in PREFIX.values()))
    story()
    events(LTE, after)
    for ue, _ in sorted(PREFIX.values()):
        story("      %s ip=%s ip6=%s" % (ue, field(state[ue], "ip"),
                                        field(state[ue], "ip6")))
    a1 = slaac(PC1)
    story("      pc1 made %s, routes by %s"
          % (a1, ssh(PC1, "ip -6 route show default", check=False).strip()
             or "no default route"))
    ping6(PC1, SRV6, "srv")
    ping6(SRV, a1, "pc1")
    story("    The attach of IPv4v6 gave ue1 its interface identifier, the")
    story("    PGW its /64; the modem said it again on lan_ue1, pc1 made")
    story("    its address of it and of its mac. srv reaches pc1 at its own")
    story("    address: no NAT in IPv6.")
    hold()

    step("act 3: pc1 pings pc2, turned at the PGW")
    a2 = slaac(PC2)
    story("      pc2 made %s in the /64 of ue2" % a2)
    ping6(PC1, a2, "pc2")
    story("    Up the bearer of ue1 to the PGW, which knows the /64 of each")
    story("    of its UEs, and down the bearer of ue2.")

    story("""
The lte is left in place, pdn1 of IPv4v6. Things to try:

  the /64 of each UE, and the line of pdn1:
cloonix cli %s cnf %s show

  a way out of the lan of pdn1 for IPv6, a router at fd17::fe:
cloonix cli %s cnf %s pdn1 gw6=fd17::fe

  the PDN type and the router advertisements, in the webshark of lte1
  with the filter nas-eps.esm.pdn_type == 3 || icmpv6.type == 134:
cloonix cli %s cnf %s sniff=on
""" % (NET, LTE, NET, LTE, NET, LTE))

if __name__ == "__main__":
    guarded(main, list(ALL) + [LTE])
