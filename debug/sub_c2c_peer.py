#!/usr/bin/env python3
"""sub_c2c_peer - a c2c whose peer or whose path is not what it was.

  five    a net serves five c2c: the sixth refused, with the words; the place
          of one deleted is taken at once
  passwd  the peer net has another password than the one written here: the c2c
          is gone in a minute, the syslog of this side says why; made again
          it has as many tries; with the right one the same name works
  narrow  a path of 1300 bytes, as behind a vpn or a dsl box, then of 1100 in
          the middle of the use: pings of 1500 bytes that may not be cut, and a
          tcp both ways, whole; the smaller path is said (sudo, two routes of
          the loopback)
  frozen  every program of the peer net stopped 8 s, a machine that swaps or
          sleeps: the same cable carries again; then 28 s, more than the 20 s
          after which the cable is taken down: made again on the same lans
  gone    the peer net stopped and started again, empty: the c2c is back on it
          by itself, and on the lan of this side; its peer stopped, the c2c is
          deleted at once

The last two on a third net of this machine, skipped in a toy and without
sudo.
"""
import json
import re
import time

from sublib import *
from sub_daemon_lost import programs
from sub_net_stop import cloonix, free_net

A, B, W = "tisubCpA", "tisubCpB", "tisubCpw"
LA, LB = "tisubCpa", "tisubCpb"
MANY = ["tisubCp%d" % i for i in range(1, 7)]
NEAR, AWAY = "127.0.6.2", "127.0.6.1"
Z = None


def peered(name, net):
    return in_topo(name, net) and ti.c2c_peered(name, NET) and \
        ti.c2c_peered(name, net)


def wait_peered(name, net, secs=60):
    if not until(lambda: peered(name, net), secs):
        raise Fail("the c2c %s to %s is not peered in %d s" % (name, net,
                                                               secs))


def crosses(secs, what):
    """A reaches B again within secs"""
    end = time.time() + secs
    while not ping(A, "10.6.6.2", 1, check=False):
        if time.time() > end:
            raise Fail("%s: no ping crosses the c2c after %d s" % (what, secs))
        time.sleep(0.5)


def guests(net):
    add_cnt(B, "v", net=net)
    must(cli("plug", B, "eth0", LB, net=net), "plug %s" % B)
    wait_answer(B, net)
    address(B, 0, "10.6.6.2/24", net=net)
    if not in_topo(A):
        add_cnt(A, "v")
        must(cli("plug", A, "eth0", LA), "plug %s" % A)
        wait_answer(A)
        address(A, 0, "10.6.6.1/24")


def t_five():
    try:
        for name in MANY[:5]:
            must(cli("add", "c2c", name, PEER), "add c2c")
        r = cli("add", "c2c", MANY[5], PEER)
        if r.returncode != 1 or "a net serves 5 c2c at a time" not in r.stderr:
            raise Fail("a sixth c2c: exit %d, %s" % (r.returncode, r.stderr))
        for name in MANY[:5]:
            wait_peered(name, PEER)
        delete(MANY[0])
        must(cli("add", "c2c", MANY[5], PEER), "add c2c")
        wait_peered(MANY[5], PEER)
        for net in (NET, PEER):
            if in_topo(MANY[0], net):
                raise Fail("%s deleted is still on %s" % (MANY[0], net))
    finally:
        clean(*MANY)
        for name in MANY:
            wait_topo(name, False, net=PEER)


def c2c_message():
    """the message of add c2c W, to be changed, and the module it is of"""
    client, = client_modules("client")
    nets, _ = client.load_config(os.environ.get("TESTITALL_CFG") or None)
    return client, client.build_c2c_add(W, PEER, nets, NET)


def t_passwd():
    _, msg = c2c_message()
    msg["passwd"] = "tisub_not_it"
    tries = []
    try:
        for _ in range(2):
            mark = ti.syslog_mark()
            must(cli("rpc", json.dumps(msg), ack=30), "rpc c2c_add")
            kerr(mark, "a c2c with a wrong password", "cloonix_passwd of %s in "
                 "the cloonix.cfg here is not its password" % PEER, timeout=60)
            wait_topo(W, False)
            tries += re.findall(rb"%s restarted (\d+) times" % W.encode(),
                                ti.syslog_after(mark))
        if len(tries) != 2 or tries[0] != tries[1]:
            raise Fail("the c2c made again counts the restarts of the one "
                       "before it: %s" % tries)
        if in_topo(W, PEER):
            raise Fail("%s has a c2c made with a wrong password" % PEER)
        must(cli("add", "c2c", W, PEER), "add c2c")
        wait_peered(W, PEER)
    finally:
        clean(W)
        wait_topo(W, False, net=PEER)


def paths(verb, mtu=None):
    """the two ways of the loopback between NEAR and AWAY"""
    for to, src in ((AWAY, NEAR), (NEAR, AWAY)):
        r = sudo("ip", "route", verb, "local", to, "dev", "lo", "table",
                 "local", "src", src, *(["mtu", str(mtu)] if mtu else []))
        if r.returncode and mtu:
            raise Skip("ip route %s: %s" % (verb, r.stderr.strip()))


def whole(frm, frm_net, to, to_net, ip):
    """2 MB of tcp of a guest to the other, by perl"""
    ssh(to, "rm -f /tmp/w.out; (timeout 60 perl -MSocket -e '"
            "socket(L, PF_INET, SOCK_STREAM, 0); setsockopt(L, SOL_SOCKET, "
            "SO_REUSEADDR, 1); bind(L, sockaddr_in(7100, INADDR_ANY)); "
            "listen(L, 1); accept(C, L); while (sysread(C, $b, 65536)) "
            "{ syswrite(STDOUT, $b); }' | md5sum > /tmp/w.out) "
            "> /dev/null 2>&1 < /dev/null &", net=to_net, quiet=True)
    if not until(lambda: ":1BBC" in ssh(to, "cat /proc/net/tcp", net=to_net,
                                        quiet=True), 20):
        raise Fail("no listener in %s" % to)
    want = ssh(frm, "head -c 2000000 /dev/urandom > /tmp/w; timeout 60 "
                    "bash -c 'cat /tmp/w > /dev/tcp/%s/7100'; md5sum < /tmp/w"
               % ip, net=frm_net, timeout=90).split()[0]
    got = lambda: ssh(to, "cat /tmp/w.out", net=to_net, quiet=True)
    if not until(lambda: want in got(), 30):
        raise Fail("2 MB of %s to %s: %r, %s wanted" % (frm, to, got(), want))


def t_narrow():
    if not sudo_ok():
        raise Skip("no passwordless sudo for the routes of a narrow path")
    client, msg = c2c_message()
    paths("add", 1300)
    try:
        # as add c2c, with the addresses of that path
        msg["local_udp_ip"] = client.ip_to_int(NEAR)
        msg["udp_ip"] = client.ip_to_int(AWAY)
        must(cli("rpc", json.dumps(msg), ack=30), "rpc c2c_add")
        wait_peered(W, PEER)
        must(cli("plug", W, LA), "plug c2c")
        must(cli("plug", W, LB, net=PEER), "plug c2c peer")
        guests(PEER)
        need_in(A, "perl")
        crosses(20, "a path of 1300 bytes")
        for mtu in (1300, 1100):
            mark = ti.syslog_mark()
            if mtu < 1300:
                paths("change", mtu)
            for size in (56, 1200, 1472):
                loss, _ = ping_stats(A, "-M do -s %d 10.6.6.2" % size, 5)
                if loss:
                    raise Fail("a path of %d bytes, ping -s %d: %s %% lost"
                               % (mtu, size, loss))
            whole(A, NET, B, PEER, "10.6.6.2")
            whole(B, PEER, A, NET, "10.6.6.1")
            if mtu < 1300:
                kerr(mark, "a path that shrinks", "path mtu to the peer down "
                     "from 1300 to 1100", timeout=30)
            print("      a path of %d bytes: 1500 bytes cross, 2 MB each way"
                  % mtu)
    finally:
        clean(W, A)
        cli("del", B, net=PEER, quiet=True)
        wait_topo(B, False, net=PEER)
        paths("del")


def frozen(secs):
    pids = programs(net=Z)
    show("sudo kill -STOP the %d programs of %s, -CONT %d s after"
         % (len(pids), Z, secs))
    sudo("kill", "-STOP", *map(str, pids), quiet=True)
    try:
        time.sleep(secs)
    finally:
        sudo("kill", "-CONT", *map(str, pids), quiet=True)


def t_frozen():
    must(cli("add", "c2c", W, Z), "add c2c")
    wait_peered(W, Z)
    must(cli("plug", W, LA), "plug c2c")
    must(cli("plug", W, LB, net=Z), "plug c2c peer")
    guests(Z)
    crosses(20, "the c2c to %s" % Z)
    was = programs("c2c %s .*%s" % (NET, W), NET)
    frozen(8)
    crosses(20, "the peer net frozen 8 s")
    if programs("c2c %s .*%s" % (NET, W), NET) != was:
        raise Fail("8 s without the peer: the c2c was made again")
    frozen(28)
    crosses(60, "the peer net frozen 28 s")
    print("      frozen 8 s the same cable, 28 s one made again, on the same "
          "lans")


def t_gone():
    cloonix("stop", Z)
    if not until(lambda: not any(c.get("tcp_connection") for c in
                                 ftopo(NET).get("c2c") or []), 40):
        raise Fail("%s stopped, %s still says the c2c works" % (Z, NET))
    rc, out = cloonix("start", Z)
    if rc:
        raise Fail("cloonix start %s: %s" % (Z, out[-400:]))
    wait_peered(W, Z)
    must(cli("plug", W, LB, net=Z), "plug c2c peer")
    guests(Z)
    crosses(20, "the peer net started again")
    cloonix("stop", Z)
    t0 = time.time()
    delete(W)
    if time.time() - t0 > 20:
        raise Fail("a c2c without its peer: deleted in %.0f s"
                   % (time.time() - t0))


def third_net():
    global Z
    if TOY:
        raise Skip("a toy is started and stopped by its own command")
    if not sudo_ok():
        raise Skip("no passwordless sudo to stop the programs of a net")
    Z = free_net()
    rc, out = cloonix("start", Z)
    if rc:
        raise Fail("cloonix start %s: %s" % (Z, out[-400:]))
    try:
        steps(t_frozen, t_gone)
    finally:
        clean(W, A)
        cloonix("stop", Z)


def sub_c2c_peer():
    clean(W, A, *MANY)
    if in_topo(B, PEER):
        cli("del", B, net=PEER)
    steps(t_five, t_passwd, t_narrow, ("a third net", third_net))


if __name__ == "__main__":
    run("the peer of a c2c", sub_c2c_peer)
