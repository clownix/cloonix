#!/usr/bin/env python3
r"""sub_snf_items - the capture of every item that is not a machine, a tap, a
nat, a side of an a2b, a gateway of a sat, a pdn of an lte, a dn of an nr,
a c2c: it follows its item through a plug, an unplug, a sniff=off and a
del, and an item of the same name made at once has its own.

    ./sub_snf_items.py [net] [peer]          defaults: nemo mito

  sniffed first   sniff=on before the plug: once plugged, the arp of a cnt
                  of the lan pinging nobody is captured
  replugged       unplug then plug again: it is captured again
  off and on      sniff=off, acknowledged once its snf has gone, then
                  sniff=on: the new one captures
  one each        one snf for each <name>_<num>
  del, same name  del of all of them, the same names added, plugged and
                  sniffed at once, the old captures still going (the c2c
                  once peered): each new capture waits for its old one, then
                  captures, one snf each
  del, nothing    del of all of them: within 20 s no snf of theirs is left
  no KERR         of the snf nor of its receivers

The processes are seen in /proc: on a host that hides them the counts are
skipped, said once.
"""
import time
from sublib import *

C, L = "tisubKc", "tisubKl"
IP_C, IP_NOBODY = "10.63.0.1/24", "10.63.0.99"
# the item, its kind, the words of its add after the name, its interface
ITEMS = (("tisubKt", "tap", (), ""),
         ("tisubKn", "nat", (), ""),
         ("tisubKa", "a2b", (), "A"),
         ("tisubKs", "sat", ("gateways=1", "terminals=1"), "gw1"),
         ("tisubKe", "lte", ("enbs=1", "pdns=1", "ues=1"), "pdn1"),
         ("tisubKr", "nr", ("gnbs=1", "dns=1", "ues=1"), "dn1"),
         ("tisubKx", "c2c", (PEER,), ""))
NAMES = [i[0] for i in ITEMS]


def words(name, itf, *more):
    return (name,) + ((itf,) if itf else ()) + more


def add_all():
    for name, kind, extra, _ in ITEMS:
        must(cli("add", kind, name, *extra), "add %s %s" % (kind, name))


def peered():
    end = time.time() + 60
    while not (in_topo("tisubKx", PEER) and ti.c2c_peered("tisubKx", NET)):
        if time.time() > end:
            raise Fail("the c2c is not peered in 60 s\n"
                       + ti.c2c_evidence("tisubKx"))
        time.sleep(0.2)


def plug_all(items=ITEMS):
    for name, _, _, itf in items:
        must(cli("plug", *words(name, itf, L)), "plug %s" % name)


def sniff_all(val, items=ITEMS):
    for name, _, _, itf in items:
        must(cli("cnf", *words(name, itf, "sniff=%s" % val), ack=60),
             "cnf %s sniff=%s" % (name, val))


def captured(what):
    """the arp of the cnt, pinging an address nobody holds, in the capture
    of each item"""
    for name, _, _, itf in ITEMS:
        s = Sniff(name, itf, "arp").start()
        ssh(C, "ip neigh flush dev eth0")
        ping(C, IP_NOBODY, 3, check=False)
        expect_count(s, 1, what="%s: the arp of %s on %s" % (what, C, L))
    print("      %s: the arp of %s captured by the %d items"
          % (what, C, len(ITEMS)))


def said(caps):
    return "\n  ".join("%s: %s" % (nn, " ".join(map(str, pids)))
                       for nn, pids in sorted(caps.items()))


def one_each(seen):
    """one snf per <name>_<num>; False when /proc shows none at all, the
    check skipped"""
    caps = {}
    for name in NAMES:
        caps.update(captures_of(name))
    if not caps:
        if seen:
            raise Fail("no snf of the items in /proc, there were before")
        print("      (no snf seen in /proc from here: the process counts "
              "skipped)")
        return False
    if len(caps) != len(ITEMS) or any(len(p) != 1 for p in caps.values()):
        raise Fail("%d captures for %d items, one snf each wanted:\n  %s"
                   % (len(caps), len(ITEMS), said(caps)))
    print("      one snf for each of the %d captures" % len(caps))
    return True


def del_all():
    """the c2c first, gone from the peer before it is added again; the
    others at the end, their captures still going when they come back"""
    must(cli("del", "tisubKx"), "del tisubKx")
    wait_topo("tisubKx", False, net=PEER, timeout=60)
    for name in NAMES[:-1]:
        must(cli("del", name), "del %s" % name)


def none_left():
    end = time.time() + 20
    while True:
        left = {}
        for name in NAMES:
            left.update(captures_of(name))
        if not left:
            break
        if time.time() > end:
            raise Fail("20 s after their del, the captures of the items "
                       "still run:\n  %s" % said(left))
        time.sleep(0.2)
    print("      del: no snf of the items left")


def sub_snf_items():
    clean(C, *NAMES)
    if in_topo("tisubKx", PEER):
        cli("del", "tisubKx", net=PEER, quiet=True)
        wait_topo("tisubKx", False, net=PEER, timeout=60)
    mark = ti.syslog_mark()
    try:
        add_cnt(C, "v")
        must(cli("plug", C, "eth0", L), "plug %s" % C)
        wait_answer(C)
        address(C, 0, IP_C)

        add_all()
        peered()
        sniff_all("on")
        plug_all()
        captured("sniffed before the plug")
        for name, _, _, itf in ITEMS:
            must(cli("unplug", *words(name, itf, L)), "unplug %s" % name)
        plug_all()
        captured("unplugged and plugged again")
        sniff_all("off")
        sniff_all("on")
        captured("sniff=off then sniff=on")
        seen = one_each(False)

        del_all()
        add_all()
        plug_all(ITEMS[:-1])
        sniff_all("on", ITEMS[:-1])
        peered()
        plug_all(ITEMS[-1:])
        sniff_all("on", ITEMS[-1:])
        captured("deleted and made again under the same names")
        if seen:
            one_each(seen)

        del_all()
        if seen:
            none_left()
        item_kerr_none(mark, "the captures of the items", "snf")
    finally:
        clean(C, *NAMES)
        if in_topo("tisubKx", PEER):
            cli("del", "tisubKx", net=PEER, quiet=True)


if __name__ == "__main__":
    run("the capture of the items", sub_snf_items)
