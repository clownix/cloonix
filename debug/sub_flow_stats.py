#!/usr/bin/env python3
"""sub_flow_stats - the test points of what carries frames: the a2b, the two
ends of a c2c, the nat and the snf write what their threads count in
<name>.stats, read by flowprof.py.

A container, an a2b, a container, sniffed; a c2c to a container of the peer
net; a nat. Pings cross each: the frames read and written by the threads are at
least those of the pings, and no thread was refused a write. How many files are
written again at rest is said. Then a file for the container of the peer net,
from the host by the nat and the c2c, its tcp asking for segments of 108 bytes:
the c2c cuts some 600 frames from each it reads, more than the kernel takes in one
send; the file is whole, and the frames leave by tens. Files across the a2b:
its large segments wait whole under a delay alone, are cut under a loss, and
those that wait when a rate is set leave. A file across a sat: the frames that
leave in a beat are joined, and the one who receives them sees none above the
mtu. Each file of counters goes with its item.
"""
import glob
import hashlib
import os
import socket
import threading
import time

import flowprof
from sublib import *

A, B, P = "tisubFSa", "tisubFSb", "tisubFSp"
CABLE, LINK, NAT = "tisubFSx", "tisubFSy", "tisubFSn"
LAN_A, LAN_B, LAN_S = "tisubFSla", "tisubFSlb", "tisubFSls"
SAT, D = "tisubFSs", "tisubFSd"
PINGS = 100


def files():
    """{path of a stats file of this test: when it was written}"""
    got = {}
    for net in (NET, PEER):
        for path in glob.glob(lib_cloonix(net) + "/*/tisubFS*.stats"):
            got[path] = os.stat(path).st_mtime_ns
    return got


def total(counts, key):
    return sum(c[key] for who, c in counts.items() if who != "all")


def host_file(data, nb):
    """The port of the host that gives data to nb connections in turn."""
    srv = socket.socket()
    srv.bind(("127.0.0.1", host_port_free()))
    srv.listen(1)
    srv.settimeout(60)

    def give():
        try:
            for _ in range(nb):
                c, _ = srv.accept()
                with c:
                    c.sendall(data)
        except OSError as err:
            print("      the host gave no file: %s" % err)
        srv.close()
    threading.Thread(target=give, daemon=True).start()
    return srv.getsockname()[1]


def fetch(node, port, data, net=None):
    """The file of the host in node, by the nat."""
    out = ssh(node, "exec 3<>/dev/tcp/10.117.0.1/%d; md5sum <&3" % port,
              net=net, timeout=60)
    if out.split()[0] != hashlib.md5(data).hexdigest():
        raise Fail("the file of the host came changed in %s: %s" % (node, out))


def small_segments():
    """A file of 2 MB for P, in segments of 108 bytes, across the c2c."""
    data = os.urandom(1 << 21)
    port = host_file(data, 1)
    ssh(P, "ip route replace 10.117.0.0/24 dev eth0 src 10.117.0.13 "
           "advmss 120", net=PEER)
    item = "c2c %s of %s" % (LINK, NET)
    before = flowprof.counts()[item]
    fetch(P, port, data, net=PEER)
    time.sleep(2)
    after = flowprof.counts()[item]
    sent, sends, cut = (sum(c[k] - before[who][k] for who, c in after.items()
                            if who.startswith("to"))
                        for k in ("out", "writes", "cut"))
    print("      %d frames of small segments, cut from %d, in %d sends"
          % (sent, cut, sends))
    if sent < 15000 or sent < 10 * sends:
        raise Fail("%d frames in %d sends, 10 in each at least" % (sent, sends))


def held_segments():
    """A file for B across the a2b: with a delay its large segments wait
    whole, a loss cuts them, a rate set while they wait stops nothing."""
    data = os.urandom(1 << 25)
    port = host_file(data, 3)
    item = "a2b %s of %s" % (CABLE, NET)

    def large(*settings):
        must(cli("cnf", CABLE, "A2B", *settings), "cnf %s" % CABLE)
        before = flowprof.counts()[item]
        t0 = time.time()
        if settings[0] == "delay=50":
            timer = threading.Timer(0.3, cli, ("cnf", CABLE, "A2B",
                                               "rate=30000"))
            timer.start()
        fetch(B, port, data)
        secs = time.time() - t0
        time.sleep(2)
        after = flowprof.counts()[item]
        big, cut = (sum(c[k] - before[who][k] for who, c in after.items()
                        if who.startswith("A2B")) for k in ("big", "cut"))
        print("      a file across the a2b, %s: %d large segments, %d cut, "
              "%.1f s" % (" ".join(settings), big, cut, secs))
        return big, cut
    big, cut = large("delay=5")
    if big < 100 or cut:
        raise Fail("%d of %d large segments cut by a delay alone" % (cut, big))
    big, cut = large("delay=5", "loss=1")
    if cut != big:
        raise Fail("%d of %d large segments cut under a loss" % (cut, big))
    big, cut = large("delay=50", "loss=0")
    if not 0 < cut < big:
        raise Fail("%d of %d large segments cut by a rate set on the way"
                   % (cut, big))
    must(cli("cnf", CABLE, "A2B", "delay=0", "rate=0"), "cnf %s" % CABLE)


def joined_frames():
    """A file of the host for D, across a sat."""
    data = os.urandom(1 << 22)
    port = host_file(data, 1)
    add_cnt(D, "s")
    must(cli("add", "sat", SAT), "add sat")
    for what in ((SAT, "gw1", LAN_A), (SAT, "st1", LAN_S), (D, "eth0", LAN_S)):
        must(cli("plug", *what), "plug %s" % what[0])
    wait_answer(D)
    address(D, 0, "10.117.0.14/24")
    ping(D, "10.117.0.1", 3)
    item = "a2b %s of %s" % (SAT, NET)
    time.sleep(1.5)
    before, over = flowprof.counts()[item], Sniff(D, 0, "greater 1515").start()
    fetch(D, port, data)
    time.sleep(2)
    after, seen = flowprof.counts()[item], over.stop()
    out, writes = (total(after, k) - total(before, k) for k in ("out", "writes"))
    print("      a file across a sat: %d frames in %d writes" % (out, writes))
    # the acks go one by one
    if out < 3000 or 10 * writes > 9 * out:
        raise Fail("%d frames of a sat in %d writes: none joined"
                   % (out, writes))
    if over.count:
        raise Fail("%s saw %d frames above the mtu, %s" % (D, over.count, seen))


def sub_flow_stats():
    clean(A, B, CABLE, LINK, NAT, SAT, D)
    if in_topo(P, PEER):
        cli("del", P, net=PEER)
    try:
        add_cnt(A, "s")
        add_cnt(B, "s")
        add_cnt(P, "s", net=PEER)
        must(cli("add", "a2b", CABLE), "add a2b")
        must(cli("add", "nat", NAT), "add nat")
        ti.add_c2c(LINK, LAN_A, LAN_A)
        for what in ((A, "eth0", LAN_A), (CABLE, "A", LAN_A),
                     (CABLE, "B", LAN_B), (B, "eth0", LAN_B), (NAT, LAN_A)):
            must(cli("plug", *what), "plug %s" % what[0])
        must(cli("plug", P, "eth0", LAN_A, net=PEER), "plug %s" % P)
        for node, net, ip in ((A, NET, "10.117.0.11"), (B, NET, "10.117.0.12"),
                              (P, PEER, "10.117.0.13")):
            wait_answer(node, net=net)
            address(node, 0, ip + "/24", net=net)
        sniff = Sniff(B, 0, "icmp").start()
        for ip in ("10.117.0.12", "10.117.0.13", "10.117.0.1"):
            ping(A, ip, 3)
        time.sleep(1.5)
        before = flowprof.counts()
        for ip in ("10.117.0.12", "10.117.0.13", "10.117.0.1"):
            ssh(A, "ping -q -i 0.01 -c %d %s" % (PINGS, ip))
        time.sleep(2.5)
        after = flowprof.counts()
        sniff.stop()
        for item in ("a2b %s of %s" % (CABLE, NET), "c2c %s of %s" % (LINK, NET),
                     "c2c %s of %s" % (LINK, PEER), "nat %s of %s" % (NAT, NET),
                     "snf %s_0 of %s" % (B, NET)):
            if item not in after:
                raise Fail("no counters of the %s: %s"
                           % (item, ", ".join(sorted(after)) or "none"))
            was = before.get(item, {})
            got = {k: total(after[item], k) - (total(was, k) if was else 0)
                   for k in ("in", "out", "full", "turns")}
            print("      %-28s %d frames read, %d written, %d turns"
                  % (item, got["in"], got["out"], got["turns"]))
            # the nat answers itself: a ping in, its answer out
            want = PINGS if item.startswith("nat") else 2 * PINGS
            if got["in"] < want or got["out"] < want:
                raise Fail("the %s counted %d frames read and %d written for "
                           "%d pings, %d of each at least"
                           % (item, got["in"], got["out"], PINGS, want))
            if got["full"]:
                raise Fail("the %s: %d refused" % (item, got["full"]))
        text = flowprof.paths_text(before, after, 0.01)
        if " reads of " not in text:
            raise Fail("flowprof.py says nothing of the threads: %s" % text)
        written = files()
        time.sleep(3)
        again = [p for p, at in files().items() if at > written.get(p, 0)]
        print("      %d files, %d written again in 3 s at rest"
              % (len(written), len(again)))
        small_segments()
        held_segments()
        joined_frames()
    finally:
        clean(A, B, CABLE, LINK, NAT, SAT, D)
        cli("del", P, net=PEER)
    if not until(lambda: not files(), 10):
        raise Fail("still there once their items are deleted: %s"
                   % " ".join(files()))


if __name__ == "__main__":
    run("the counters of the a2b, c2c, nat and snf", sub_flow_stats)
