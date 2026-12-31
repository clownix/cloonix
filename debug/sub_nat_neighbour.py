#!/usr/bin/env python3
"""sub_nat_neighbour - a nat is a bystander for the machines of its lan but
its guest: it answers the arp for 10.117.0.1 only, and the neighbour
solicitations for its router address and its on-link /64 only. On one
lan, a nat, its guest G (10.117.0.10, by 10.117.0.1) and two neighbours P
and Q (10.8.9.1 and fd00:9::1, 10.8.9.2 and fd00:9::2). Q's eth0 down: P
asks for 10.8.9.2, fd00:9::2 and the link-local of Q and gets no answer: a
nat that answers with its own mac takes the traffic of Q. Q up again: P
reaches it at the mac of Q. Then P pings 10.117.0.1 by a mac no machine has:
the lan floods that frame to all its ports, the nat's too, and no one
answers it.
G gets its gateway at the mac of the nat before and after. Then another nat
takes the place of this one: it tells its address when it is plugged, G, that
sends nothing, has its mac at once, and reaches it. The ipv6 half is skipped
where the containers have no ipv6.
"""
import time
from sublib import *

N, G, P, Q, L = "tisubJnn", "tisubJng", "tisubJnp", "tisubJnq", "tisubJnl"
N2 = "tisubJnm"


def lladdr(node, ip):
    """the mac of ip in the neighbour table of node, "" when it has none"""
    w = ssh(node, "ip neigh show %s dev eth0" % ip, check=False).split()
    return w[w.index("lladdr") + 1] if "lladdr" in w else ""


def gateway_mac():
    """the arp of 10.117.0.1 is answered whatever its ping does"""
    ssh(G, "ping -c 1 -W 2 10.117.0.1", check=False)
    mac = lladdr(G, "10.117.0.1")
    if not mac:
        raise Fail("%s got no mac for its gateway 10.117.0.1" % G)
    return mac


def unanswered(ip, gw, what):
    """Q down: the neighbour entry of P for ip has no mac"""
    ssh(P, "ping -c 2 -W 1 %s" % ip, check=False)
    got = lladdr(P, ip.split("%")[0])
    if got:
        raise Fail("%s down, %s has %s for %s (%s): the %s of a neighbour "
                   "answered%s" % (Q, P, got, ip, ssh(P, "ip neigh show %s"
                   % ip.split("%")[0], check=False).strip(), what,
                   ", by the nat" if got == gw else ""))


def another_nat(gw):
    """N replaced by N2: G, that asks nothing, has the mac of N2 in 3 s"""
    must(cli("add", "nat", N2), "add nat")
    wait_topo(N2, True)
    ssh(G, "ip neigh change 10.117.0.1 lladdr %s nud reachable dev eth0" % gw)
    delete(N)
    must(cli("plug", N2, L), "plug %s %s" % (N2, L))
    end = time.time() + 3
    while lladdr(G, "10.117.0.1") in ("", gw):
        if time.time() > end:
            raise Fail("%s in the place of %s, %s still has %s for 10.117.0.1:"
                       " %s was not told" % (N2, N, G, gw, G))
        time.sleep(0.1)
    ping(G, "10.117.0.1", check=False)
    print("      %s in the place of %s: %s has its mac, %s, not asked"
          % (N2, N, G, gateway_mac()))


def has_v6(n):
    return ssh(n, "cat /proc/sys/net/ipv6/conf/eth0/disable_ipv6",
               check=False).strip() == "0"


def sub_nat_neighbour():
    clean(N, N2, G, P, Q)
    try:
        must(cli("add", "nat", N), "add nat")
        wait_topo(N, True)
        must(cli("plug", N, L), "plug %s %s" % (N, L))
        for n in (G, P, Q):
            add_cnt(n, "v")
            must(cli("plug", n, "eth0", L), "plug %s eth0 %s" % (n, L))
        for n in (G, P, Q):
            wait_answer(n)
        address(G, 0, "10.117.0.10/24")
        ssh(G, "ip route replace default via 10.117.0.1")
        address(P, 0, "10.8.9.1/24")
        address(Q, 0, "10.8.9.2/24")
        v6 = has_v6(P) and has_v6(Q)
        if v6:
            ssh(P, "ip -6 addr add fd00:9::1/64 dev eth0 nodad")
            ssh(Q, "ip -6 addr add fd00:9::2/64 dev eth0 nodad")
            w = ssh(Q, "ip -6 -o addr show dev eth0 scope link").split()
            if len(w) < 4 or not w[3].startswith("fe80:"):
                raise Fail("%s has no link-local address: %s" % (Q, w))
            q_ll = w[3].split("/")[0]
        q_mac = ssh(Q, "cat /sys/class/net/eth0/address").strip()
        gw = gateway_mac()
        for ip in ("10.8.9.2", "fd00:9::2") if v6 else ("10.8.9.2",):
            ping(P, ip)
            if lladdr(P, ip) != q_mac:
                raise Fail("%s has %s for %s, the mac of %s is %s"
                           % (P, lladdr(P, ip), ip, Q, q_mac))

        ssh(Q, "ip link set dev eth0 down")
        ssh(P, "ip neigh flush dev eth0")
        unanswered("10.8.9.2", gw, "arp")
        if v6:
            ssh(P, "ip -6 neigh flush dev eth0")
            unanswered("fd00:9::2", gw, "solicitation")
            unanswered("%s%%eth0" % q_ll, gw, "solicitation")
            print("      %s down: no answer for 10.8.9.2, fd00:9::2 and %s, "
                  "the nat silent" % (Q, q_ll))
        else:
            print("      %s down: no answer for 10.8.9.2, the nat silent "
                  "(no ipv6 in the containers: not checked)" % Q)

        ssh(Q, "ip link set dev eth0 up")
        for _ in range(5):
            if ping(P, "10.8.9.2", check=False):
                break
            time.sleep(1)
        else:
            ping(P, "10.8.9.2")
        if lladdr(P, "10.8.9.2") != q_mac:
            raise Fail("%s up again, %s has %s for 10.8.9.2, the mac of %s "
                       "is %s" % (Q, P, lladdr(P, "10.8.9.2"), Q, q_mac))
        g_reach = ping(G, "10.117.0.1", check=False)
        ssh(P, "ip route replace 10.117.0.1/32 dev eth0")
        ssh(P, "ip neigh replace 10.117.0.1 lladdr 02:00:00:00:99:99 dev eth0 "
               "nud permanent")
        out = ssh(P, "ping -c 3 -i 0.3 -W 2 10.117.0.1", check=False)
        ssh(P, "ip neigh del 10.117.0.1 dev eth0; "
               "ip route del 10.117.0.1/32 dev eth0", check=False)
        if " 0 received" not in out:
            raise Fail("%s reached 10.117.0.1 by a mac no machine has: the "
                       "nat took a frame the lan flooded to it:\n%s" % (P, out))
        print("      a frame for a mac no machine has, flooded to the nat: not "
              "taken%s" % ("" if g_reach else " (the guest does not ping "
              "10.117.0.1 here: not conclusive)"))
        if gateway_mac() != gw:
            raise Fail("the mac of 10.117.0.1 changed for %s" % G)
        another_nat(gw)
        for n in (G, P, Q, N2):
            delete(n)
    finally:
        clean(N, N2, G, P, Q)


if __name__ == "__main__":
    run("nat, its neighbours", sub_nat_neighbour)
