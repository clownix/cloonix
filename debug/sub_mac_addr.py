#!/usr/bin/env python3
"""sub_mac_addr - mac_addr=eth<n>:<mac> on a cnt and on a kvm: ip link in
the guest shows it, the other interface keeps a random one, dump commands echoes
the forced one only. The macs of many makers begin with 00: such a one is kept
too, and its interface plugged. One of all zeros, a multicast one, one of an
interface not asked for, five bytes: refused.
"""
from sublib import *

C, K = "tisubMc", "tisubMk"
MACS = ("02:11:22:33:44:55", "00:1b:21:33:44:55")
L = "tisubMl"


def check(node, mac):
    must(cli("plug", node, "eth1", L), "plug of the mac %s" % mac)
    got = ssh(node, "cat /sys/class/net/eth1/address").strip()
    if got != mac:
        raise Fail("%s eth1 is %s, asked %s" % (node, got, mac))
    other = ssh(node, "cat /sys/class/net/eth0/address").strip()
    if other == mac:
        raise Fail("%s eth0 got the forced mac too" % node)
    lst = dump_list()
    if "mac_addr=eth1:%s" % mac not in lst:
        raise Fail("dump commands does not echo the mac of %s" % node)
    if "mac_addr=eth0:" in lst:
        raise Fail("dump commands echoes a mac for the random eth0 of %s" % node)


def wrong(case):
    spec, words = case
    r = cli("add", "cnt", C, "eth=1", "mac_addr=" + spec, CNT_ROOTFS)
    if r.returncode != 2 or words not in r.stderr:
        raise Fail("mac_addr=%s: exit 2 and '%s' wanted, exit %d: %s"
                   % (spec, words, r.returncode, r.stderr.strip()))


def sub_mac_addr():
    clean(C, K)
    try:
        each("macs", (("eth0:00:00:00:00:00:00", "not all zero"),
                      ("eth0:01:00:5e:00:00:01", "is a multicast"),
                      ("eth0:ff:ff:ff:ff:ff:ff", "is a multicast"),
                      ("eth1:02:00:00:00:00:01", "has not got"),
                      ("eth0:02:00:00:00:01", "wants 6 bytes")), wrong)
        for mac in MACS:
            add_cnt(C, "ss", ("mac_addr=eth1:" + mac,))
            wait_answer(C)
            check(C, mac)
            delete(C)
        if no_kvm("mac_addr on a kvm"):
            return
        kvm(K, "mac_addr=eth1:" + MACS[1], eth="sv")
        check(K, MACS[1])
        delete(K)
    finally:
        clean(C, K)


if __name__ == "__main__":
    run("mac_addr", sub_mac_addr)
