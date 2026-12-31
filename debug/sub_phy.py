#!/usr/bin/env python3
"""sub_phy - the two ways an interface of the machine running the net is
brought in: macvlan, which leaves the interface on the host and adds <if>_1,
and absorb, which moves the interface off the host as <if>_0 and hands it back
on del; a macvlan sniffed and not stays a macvlan in dump commands. The
interfaces: the spares TESTITALL_PHY (macvlan) and TESTITALL_PHY_ABSORB
(absorb) name, eth1 and eth2 of the outside vm, then, or alone with none named,
the veths tisubphy0 and tisubphy1, made through sudo, their peers in the netns
tisubphy0ns and tisubphy1ns at 10.46.0.2 and 10.46.0.3: the container
tisubPhyC, 10.46.0.1 on the lan tisubPhyL, pings that far end through each
phy; then the macvlan across an a2b, whose guest it follows and not one of
another lan; a c2c beside it refused at once, the lan as it was. A veth
refused fails the test; a spare refused, or no interface, skips
its mode. eth0 is never touched.
"""
import subprocess
import time
from sublib import *
from testitall import c2c_peered

CNT, LAN, CNT_IP = "tisubPhyC", "tisubPhyL", "10.46.0.1"
CNT2, CNT2_IP = "tisubPhyD", "10.46.0.4"
WAN, WAN2, LAN2, LAN3 = "tisubPhyW", "tisubPhyV", "tisubPhyM", "tisubPhyN"
C2C = "%s2%s" % (NET, PEER)


def host_has_if(name):
    return subprocess.run(["ip", "link", "show", name],
                          capture_output=True).returncode == 0


def host_if(name):
    """the mac of an interface of the host, and if it is set up"""
    try:
        with open("/sys/class/net/%s/address" % name) as f:
            mac = f.read().strip()
        with open("/sys/class/net/%s/flags" % name) as f:
            return mac, bool(int(f.read(), 16) & 1)
    except OSError as e:
        return str(e), False


def added(iface, obj, *args):
    """The add of the phy: False when a spare is refused, which skips."""
    clean(obj)
    r = cli("add", "phy", iface, *args)
    if r.returncode == 0:
        return True
    why = (r.stdout + r.stderr).strip() or "no reason"
    if phy_far(iface):
        raise Fail("add phy %s %s refused, the veth made for it: %s"
                   % (iface, " ".join(args), why))
    print("      (%s on %s refused, not tested: %s)"
          % ("macvlan" if args else "absorb", iface, why))
    return False


def crosses(obj, iface):
    """A ping of the container through obj to the far end of a veth."""
    far = phy_far(iface)
    if not far:
        print("      (%s is a spare, its far end unknown: no ping through %s)"
              % (iface, obj))
        return
    if not in_topo(CNT):
        add_cnt(CNT, "v")
        must(cli("plug", CNT, "eth0", LAN), "plug %s" % CNT)
        wait_answer(CNT)
        address(CNT, 0, CNT_IP + "/24")
    must(cli("plug", obj, LAN), "plug %s" % obj)
    ping(CNT, far)
    print("      %s carries: %s pings %s through it" % (obj, CNT, far))


def across_a2b(obj, far):
    """the macvlan has the mac of the guest on the other side of its a2b"""
    if not far:
        return
    must(cli("unplug", obj, LAN), "unplug %s" % obj)
    must(cli("add", "a2b", WAN), "add a2b %s" % WAN)
    must(cli("plug", WAN, "B", LAN2), "plug %s B" % WAN)
    must(cli("plug", WAN, "A", LAN), "plug %s A" % WAN)
    must(cli("plug", obj, LAN2), "plug %s" % obj)
    ping(CNT, far)
    add_cnt(CNT2, "v")
    must(cli("plug", CNT2, "eth0", LAN3), "plug %s" % CNT2)
    wait_answer(CNT2)
    address(CNT2, 0, CNT2_IP + "/24")
    ping(CNT, far)
    print("      macvlan: %s pings through an a2b, a guest plugged on another "
          "lan changes nothing" % CNT)
    must(cli("add", "a2b", WAN2), "add a2b %s" % WAN2)
    must(cli("plug", WAN2, "A", LAN3), "plug %s A" % WAN2)
    must(cli("unplug", CNT, "eth0", LAN), "unplug %s" % CNT)
    must(cli("plug", CNT2, "eth0", LAN), "plug %s" % CNT2)
    ping(CNT2, far)
    print("      macvlan: %s in the place of %s, through the same a2b"
          % (CNT2, CNT))
    delete(CNT2)
    for a2b in (WAN, WAN2):
        delete(a2b)
    must(cli("plug", CNT, "eth0", LAN), "plug %s" % CNT)


def beside_c2c(obj, far):
    """a c2c has no place on the lan of a macvlan, which goes on"""
    if not far:
        return
    must(cli("add", "c2c", C2C, PEER), "add c2c")
    t0 = time.time()
    r = cli("plug", C2C, LAN)
    said = (r.stdout + r.stderr).strip()
    if r.returncode == 0 or "has a macvlan phy" not in said:
        raise Fail("plug %s %s beside %s: exit %d: %s"
                   % (C2C, LAN, obj, r.returncode, said))
    t0 = time.time() - t0
    ping(CNT, far)
    delete(C2C)
    # plugged before its peer is there, its lan taken by the macvlan since
    must(cli("unplug", obj, LAN), "unplug %s" % obj)
    must(cli("add", "c2c", C2C, PEER), "add c2c")
    must(cli("plug", C2C, LAN), "plug %s" % C2C)
    late = cli("plug", obj, LAN).returncode == 0
    if late:
        end = time.time() + 30
        while not c2c_peered(C2C, NET) and time.time() < end:
            time.sleep(0.2)
        time.sleep(2)
        for _ in range(3):
            cli("unplug", C2C, LAN)
            cli("plug", C2C, LAN)
        ping(CNT, far)
    delete(C2C)
    if not late:
        must(cli("plug", obj, LAN), "plug %s" % obj)
    ping(CNT, far)
    print("      macvlan: a c2c refused on its lan in %.1f s%s, %s pings still"
          % (t0, ", and once its peer came" if late else "", CNT))


def test_macvlan(iface):
    obj = iface + "_1"
    if not added(iface, obj, "--macvlan"):
        return
    try:
        wait_topo(obj, True)
        if not host_has_if(iface):
            raise Fail("macvlan of %s must leave it on the host, but it is gone"
                       % iface)
        print("      macvlan: %s stays on the host, %s is in the net"
              % (iface, obj))
        crosses(obj, iface)
        beside_c2c(obj, phy_far(iface))
        across_a2b(obj, phy_far(iface))
        # sniffed, it stays a macvlan: dump commands adds it back as one
        must(cli("cnf", obj, "sniff=on", ack=60), "cnf %s sniff=on" % obj)
        listed = dump_list()
        for line in ("add phy %s --macvlan" % iface, "cnf %s sniff=on" % obj):
            if "cloonix cli %s %s" % (NET, line) not in listed:
                raise Fail("%s sniffed: '%s' missing from dump commands:\n%s"
                           % (obj, line, listed))
        must(cli("cnf", obj, "sniff=off", ack=60), "cnf %s sniff=off" % obj)
        if "add phy %s --macvlan" % iface not in dump_list():
            raise Fail("%s no longer sniffed is no longer a macvlan in dump "
                       "commands" % obj)
        print("      macvlan: sniffed and not, still a macvlan")
        must(cli("del", obj), "del %s" % obj)
        wait_topo(obj, False)
    finally:
        clean(obj)


def test_absorb(iface):
    obj = iface + "_0"
    was = host_if(iface)
    if not added(iface, obj):
        return
    try:
        ok = False
        for _ in range(15):
            if in_topo(obj) and not host_has_if(iface):
                ok = True
                break
            time.sleep(1)
        if not ok:
            raise Fail("after 'add phy %s': in the net=%s, still on the "
                       "host=%s -- not absorbed"
                       % (iface, in_topo(obj), host_has_if(iface)))
        print("      absorb: %s left the host, %s is in the net" % (iface, obj))
        crosses(obj, iface)
        must(cli("del", obj), "del %s" % obj)
        wait_topo(obj, False)
        back = False
        for _ in range(10):
            if host_has_if(iface):
                back = True
                break
            time.sleep(1)
        if not back and phy_far(iface):
            raise Fail("%s not back on the host 10 s after del %s"
                       % (iface, obj))
        if back and host_if(iface) != was:
            raise Fail("%s is back on the host with (mac, up) %s, it had %s"
                       % (iface, host_if(iface), was))
        print("      released: %s %s" % (iface, "is back on the host as it was"
              if back else "did not return (spare, harmless)"))
    finally:
        clean(obj)


def sub_phy():
    clean(CNT, CNT2, WAN, WAN2, C2C)
    try:
        for env, what, test in (("TESTITALL_PHY", "macvlan", test_macvlan),
                                ("TESTITALL_PHY_ABSORB", "absorb",
                                 test_absorb)):
            iface = spare_if(env, what)
            # what is at the far end of a spare is not known: a veth too
            for one in (iface, iface and not phy_far(iface) and
                        ti.veth_port(ti.VETH_IF[env], what)):
                if one:
                    try:
                        test(one)
                    finally:
                        spare_done(one)
    finally:
        clean(CNT, CNT2, WAN, WAN2, C2C)


if __name__ == "__main__":
    run("phy", sub_phy)
