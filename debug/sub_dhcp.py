#!/usr/bin/env python3
"""sub_dhcp - cnf eth0 ip=dhcp, the address asked by the agent, whatever the
image: a nat gives each machine of its lan its own, the gateway and the name
servers, that of the host is reached; asked again, the same; the line it shows
does the same; the place of a machine that is gone goes to the next; a kvm; a lan
where nobody gives one, an interface that is not there: said, in time.
"""
from sublib import *

N, L = "tisubDhn", "tisubDhl"
M = ["tisubDh%d" % i for i in (1, 2, 3, 4)]


def machine(name, lan=L):
    add_cnt(name, "v")
    must(cli("plug", name, "eth0", lan), "plug %s" % name)
    wait_answer(name)


def by_dhcp(name):
    """The address it has then, that the line shown says too."""
    out = must(cli("cnf", name, "eth0", "ip=dhcp"), "cnf ip=dhcp").strip()
    has = re.findall(r"inet (\S+)", ssh(name, "ip -4 -o addr show dev eth0"))
    want = "cloonix cli %s cnf %s eth0 ip=%s gw=10.117.0.1" % (
        NET, name, " ".join(has))
    if out != want:
        raise Fail("%s: %r said, it has %s" % (name, out, has))
    ssh(name, "ping -c 1 -W 2 10.117.0.1")
    if "nameserver" not in ssh(name, "cat /etc/resolv.conf"):
        raise Fail("%s has no name server" % name)
    return has[0]


def t_each():
    got = [by_dhcp(m) for m in M[:2]]
    if got != ["10.117.0.10/24", "10.117.0.11/24"]:
        raise Fail("two machines, their addresses: %s" % got)
    ssh(M[0], "ping -c 1 -W 2 10.117.0.11")
    if by_dhcp(M[0]) != got[0]:
        raise Fail("asked again, another address")


def t_gone():
    delete(M[0])
    machine(M[2])
    if by_dhcp(M[2]) != "10.117.0.10/24":
        raise Fail("the first address is not given again")
    ssh(M[2], "ping -c 1 -W 2 10.117.0.11")


def t_kvm():
    kvm(M[3], eth="v")
    must(cli("plug", M[3], "eth0", L), "plug %s" % M[3])
    by_dhcp(M[3])


def t_nobody():
    must(cli("unplug", M[1], "eth0", L), "unplug")
    must(cli("plug", M[1], "eth0", L + "2"), "plug")
    for itf, said in (("eth0", "nobody gives an address"),
                      ("eth7", "No such device")):
        start = time.time()
        r = cli("cnf", M[1], itf, "ip=dhcp")
        if not r.returncode or said not in r.stderr or \
                time.time() - start > 12:
            raise Fail("%s: exit %d in %.0f s, %s" % (
                itf, r.returncode, time.time() - start, r.stderr))
    if "10.117.0.11/24" not in ssh(M[1], "ip -4 -o addr show dev eth0"):
        raise Fail("the address it had is lost")


def sub_dhcp():
    clean(N, *M)
    try:
        must(cli("add", "nat", N), "add nat")
        must(cli("plug", N, L), "plug nat")
        for m in M[:2]:
            machine(m)
        steps(t_each, t_gone, t_kvm, t_nobody)
    finally:
        clean(N, *M)


if __name__ == "__main__":
    run("an address by dhcp", sub_dhcp)
