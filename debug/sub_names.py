#!/usr/bin/env python3
r"""sub_names - one name, one item: every kind refuses a name that another
kind holds, says which kind holds it, and the name is free again once its
holder is deleted.

    ./sub_names.py [net] [peer]          defaults: nemo mito

  the holders   a cnt, a kvm (not waited for), a tap, a nat, an a2b, a sat,
                an lte, an nr, a c2c to the peer, a lan (the cable of the
                cnt), an
                air (the radio of the cnt, mac80211_hwsim loaded or loaded
                here with sudo), a phy (a macvlan of TESTITALL_PHY or its
                veth stand-in, on a bundle only)
  each add      add cnt, kvm, tap, nat, a2b, sat, lte, nr and c2c of the
                name of each holder: refused, the reason "<name> is a
                <kind>"
  the cables    an eth plugged onto the name of an item or of an air, a
                radio onto the name of an item or of a lan, an air plugged
                as if it were an item: refused, saying what the name is
  reserved      all bulk cloonix lan cntwifi kvmwifi refused to every add;
                eth0 wlan0 A B gw1 st28 pdn4 dn4 ue1 refused as a lan by the
                client (exit 2) and by the server (the rpc of the plug, past
                the client); gw5 st29 pdn5 dn5 ue29 st01 taken as lans
  del           a lan and an air are refused with the way each goes away
  freed         the name of a deleted tap, nat, a2b, sat, lte and nr is
                taken at once by the next kind of that list
"""
import json
import re
from sublib import *

C, K = "tisubNmC", "tisubNmK"
T, N, A, S, E, R, X = ("tisubNmT", "tisubNmN", "tisubNmA", "tisubNmS",
                       "tisubNmE", "tisubNmR", "tisubNmX")
LAN, AIR = "tisubNmLan", "tisubNmAir"
PHY_IF = phy_name("TESTITALL_PHY")
PHY = PHY_IF + "_1"
WLAN_NUM_BASE = 256

# the words of holder(), cfg_store.c, for each kind
SAYS = {C: "a container", K: "a kvm", T: "a tap", N: "a nat", A: "an a2b",
        S: "a sat", E: "an lte", R: "an nr", X: "a c2c", LAN: "a lan",
        AIR: "an air",
        PHY: "a phy"}
RESERVED = ("all", "bulk", "cloonix", "lan", "cntwifi", "kvmwifi")
IFACE_WORDS = ("eth0", "wlan0", "A", "B", "gw1", "st28", "pdn4", "dn4", "ue1")
NOT_IFACE = ("gw5", "st29", "pdn5", "dn5", "ue29", "st01")


def add_args(kind, name):
    """the add of kind under name, the smallest each takes"""
    return {"cnt": ("add", "cnt", name, "eth=1", CNT_ROOTFS),
            "kvm": ("add", "kvm", name, "ram=1024", "cpu=1", "eth=1",
                    KVM_ROOTFS),
            "tap": ("add", "tap", name),
            "nat": ("add", "nat", name),
            "a2b": ("add", "a2b", name),
            "sat": ("add", "sat", name),
            "lte": ("add", "lte", name),
            "nr": ("add", "nr", name),
            "c2c": ("add", "c2c", name, PEER)}[kind]


def refused(args, rc, words, net=None):
    """args refused with the exit code rc, its fault matching words"""
    r = cli(*args, net=net)
    said = " ".join((r.stdout + r.stderr).split())
    if r.returncode != rc or not re.search(words, said):
        raise Fail("%s: exit %d and '%s' wanted, exit %d: %s"
                   % (" ".join(args), rc, words, r.returncode, said))


def rpc_plug(name, num, lan):
    """the plug past the checks of the client: 0 when the server took it"""
    return cli("rpc", json.dumps({"fctident": "add_lan_endp", "tid": 0,
                                  "name": name, "num": num, "lan": lan}),
               ack=5).returncode


def cleanup(phy):
    clean(C, K, T, N, A, S, E, R, X, PHY if phy else C)
    if in_topo(X, PEER):
        cli("del", X, net=PEER, quiet=True)
        wait_topo(X, False, net=PEER, timeout=60)


def sub_names():
    radio = module_loaded()
    phy = bool(spare_if("TESTITALL_PHY", "the phy"))
    cleanup(phy)
    try:
        kvm_too = not no_kvm("the kvm holder and the add of a kvm")
        holders = [C, T, N, A, S, E, R, X, LAN] + ([K] if kvm_too else [])
        kinds = ("cnt", "tap", "nat", "a2b", "sat", "lte", "nr", "c2c") + \
                (("kvm",) if kvm_too else ())
        # eth0 on the lan, eth1 free: a plug of a cabled eth moves it
        add_cnt(C, "ss", ("wlan=1",) if radio else ())
        if kvm_too:
            must(cli(*add_args("kvm", K)), "add kvm")
        for kind, name in (("tap", T), ("nat", N), ("a2b", A), ("sat", S),
                           ("lte", E), ("nr", R), ("c2c", X)):
            must(cli(*add_args(kind, name)), "add %s" % kind)
        must(cli("plug", C, "eth0", LAN), "plug the lan")
        if radio:
            must(cli("plug", C, "wlan0", AIR), "plug the radio onto an air")
            holders.append(AIR)
        if phy:
            must(cli("add", "phy", PHY_IF, "--macvlan"), "add phy")
            wait_topo(PHY, True)
            holders.append(PHY)

        print("      every add of the name of every holder")
        for h in holders:
            for kind in kinds:
                refused(add_args(kind, h), 1,
                        "the name %s is taken, by %s" % (h, SAYS[h]))
        print("      %d holders, %d kinds of add each: refused, the holder "
              "named" % (len(holders), len(kinds)))

        print("      the cables")
        # the name of an item is a cable to it, by a lan of the name of both;
        # the server refuses it as the name of a lan
        for h in (T, X):
            if rpc_plug(C, 1, h) == 0:
                raise Fail("the server took %s as the name of a lan" % h)
            must(cli("plug", C, "eth1", h), "a cable to %s" % h)
            must(cli("unplug", C, "eth1", "%s-%s" % (C, h)), "unplug")
            must(cli("unplug", h), "unplug")
        refused(("plug", C, "eth1", S), 1, "%s is a sat: which of" % S)
        if radio:
            refused(("plug", C, "eth1", AIR), 1, "is an air of wlans")
            refused(("plug", C, "wlan0", LAN), 1, "is a lan of eths")
            refused(("plug", C, "wlan0", N), 1, "%s is a nat" % N)
            refused(("plug", AIR, LAN + "2"), 1, "%s is an air" % AIR)
            refused(("del", AIR), 1, "goes away with the unplug of its last "
                                     "radio")
        refused(("del", LAN), 1, "goes away with the unplug of its last "
                                 "cable")

        print("      the reserved names")
        for name in RESERVED:
            for kind in ("cnt", "tap", "nat", "a2b", "sat", "lte", "nr",
                         "c2c"):
                refused(add_args(kind, name), 1,
                        "is for system use|is the air of the")
        for word in IFACE_WORDS:
            refused(("plug", C, "eth0", word), 2, "word of an interface")
            if rpc_plug(C, 0, word) == 0:
                raise Fail("the server took %s as the name of a lan" % word)
            if radio and rpc_plug(C, WLAN_NUM_BASE, word) == 0:
                raise Fail("the server took %s as the name of an air" % word)
        must(cli("unplug", C, "eth0"), "unplug")
        for word in NOT_IFACE:
            must(cli("plug", C, "eth0", word), "plug onto the lan %s" % word)
            must(cli("unplug", C, "eth0", word), "unplug %s" % word)
        print("      %s refused as lans and airs, %s taken"
              % (" ".join(IFACE_WORDS), " ".join(NOT_IFACE)))

        print("      a name freed by its del is taken by another kind")
        order = (("tap", T), ("nat", N), ("a2b", A), ("sat", S), ("lte", E),
                 ("nr", R))
        for i, (kind, name) in enumerate(order):
            delete(name)
            nxt = order[(i + 1) % len(order)][0]
            must(cli(*add_args(nxt, name)), "add %s %s, freed by the del of "
                                            "a %s" % (nxt, name, kind))
            delete(name)
        if kvm_too:
            delete(K)
        delete(X)
        wait_topo(X, False, net=PEER, timeout=60)
        if phy:
            delete(PHY)
            must(cli("add", "tap", PHY), "add tap %s, freed" % PHY)
            delete(PHY)
        delete(C)
    finally:
        cleanup(phy)


if __name__ == "__main__":
    run("one name, one item", sub_names)
