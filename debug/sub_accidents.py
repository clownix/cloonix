#!/usr/bin/env python3
"""sub_accidents - several clients at random on the same few names, while the
programs of the net are killed at random too, each at any step of its birth,
of its life and of its end. On a third net of this machine, its log in a
socket of the test, as sub_daemon_lost; skipped in a toy and without sudo.

  storm     ACCIDENTS_SECS (40) of add, plug, unplug, cnf, sniff, dump, del of
            containers, taps, nats, a2bs, sats and ltes by four clients: each
            request is answered, a refusal says why, no traceback; meanwhile
            the first process of a container, the program of an item, a child
            of suid_power are killed by kill -9, four a second. Then del all:
            no process, namespace, mount, cgroup nor tap is left
  after     a container added, cabled, reached, on that same net
  stop      the net stopped under the same storm: nothing of it is left

ACCIDENTS_SEED plays the same dice again: it is printed.
"""
import random
import tempfile
from sublib import *
import sub_daemon_lost as lost
from sub_net_stop import cloonix, free_net
from many_clients import Clients

NAMES = ["tisubK%d" % i for i in range(6)]
SECS = env_i("ACCIDENTS_SECS", 40)
SEED = env_i("ACCIDENTS_SEED", int(time.time()) % 100000)
CALM = threading.Event()
WRONG = []

# as root: <net> <pid of its suid_power> <seed>, until its stdin ends
KILLER = r'''
import os, random, select, sys
net, suid, dice = sys.argv[1], sys.argv[2], random.Random(int(sys.argv[3]))
nb = 0
while not select.select([0], [], [], dice.random() / 2)[0]:
    some = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            line = open("/proc/%s/cmdline" % p).read().replace("\0", " ")
            boss = open("/proc/%s/stat" % p).read().rsplit(")", 1)[1].split()[1]
            group = open("/proc/%s/cgroup" % p).read()
        except OSError:
            continue
        if "/cloonix_%s/" % net in group or \
           boss == suid and "-air" not in line or \
           " %s " % net in line and any(
               "/cloonix-%s " % k in line for k in
               ("a2b", "nat", "snf", "sat", "lte")):
            some.append(int(p))
    if some:
        try:
            os.kill(dice.choice(some), 9)
            nb += 1
        except OSError:
            pass
print(nb)
'''


def hand(clients, dice):
    sniffs = []
    while not CALM.is_set():
        name, lan = dice.choice(NAMES), "tisubKl%d" % dice.randrange(4)
        itf = dice.choice(("eth0", "eth1", "A", "B", "", "st1", "ue1"))
        kind = dice.choice((("cnt", "eth=2", CNT_ROOTFS),) * 4 + (
            ("tap",), ("nat",), ("a2b",), ("sat",), ("lte",)))
        words = dice.choice((
            ("add", kind[0], name) + kind[1:],) * 4 + (
            ("plug", name, itf, lan),) * 4 + (
            ("unplug", name, itf), ("cnf", name, "eth0", "sniff=on"),
            ("cnf", name, "A2B", "delay=3"), ("cnf", name, "note=here"),
            ("dump", "commands"), ("dump", "json"), ("sniff",)) + (
            ("del",) + tuple(dice.sample(NAMES, dice.choice((1, 1, 2)))),) * 4)
        words = [w for w in words if w]
        if words == ["sniff"]:
            sniffs.append(subprocess.Popen(
                CLOONIX + ["cli", lost.X, "sniff", name, "eth0"],
                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL))
            if len(sniffs) > 2:
                sniffs[0].kill()
                sniffs.pop(0).wait()
            continue
        r = clients.run("cli", lost.X, *words)
        said = (r.stderr + r.stdout).strip()
        if r.returncode and (not said or "itself broke" in said or
                             "Traceback" in said or r.returncode < 0):
            WRONG.append("cloonix cli %s %s: exit %d %s" % (
                lost.X, " ".join(words), r.returncode, said[-300:]))
    for p in sniffs:
        p.kill()
        p.wait()


def storm(secs, at_end):
    """at_end() played while it lasts, its last act"""
    CALM.clear()
    pid = [p for p in lost.programs("suid-power")
           if "-air" not in cmdline(p)][0]
    clients = Clients(CLOONIX)
    killer = subprocess.Popen(["sudo", "-n", sys.executable, "-c", KILLER,
                               lost.X, str(pid), str(SEED)], text=True,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    hands = [threading.Thread(target=hand, args=(
        clients, random.Random(SEED + k))) for k in range(4)]
    for h in hands:
        h.start()
    time.sleep(secs)
    try:
        at_end()
    finally:
        CALM.set()
        for h in hands:
            h.join()
        nb = killer.communicate("")[0].strip()
        clients.close()
    print("      %d requests, %s programs killed" % (clients.nb, nb))


def items_left():
    return [x for x in lost.left() if "tisubK" in x] + [
        "tap " + n for n in NAMES if os.path.exists("/sys/class/net/" + n)]


def t_storm():
    storm(SECS, lambda: None)
    must(cli("del", "all", net=lost.X), "del all")
    lost.soon("nothing left of what was deleted", lambda: not items_left(), 60)
    if WRONG:
        raise Fail("\n".join(WRONG[:8]))


def t_after():
    must(cli("add", "cnt", NAMES[0], "eth=1", CNT_ROOTFS, net=lost.X), "add")
    must(cli("plug", NAMES[0], "eth0", "tisubKl", net=lost.X), "plug")
    wait_answer(NAMES[0], lost.X)
    must(cli("del", NAMES[0], net=lost.X), "del")


def t_stop():
    def stop():
        rc, said = cloonix("stop", lost.X)
        if rc:
            raise Fail("cloonix stop %s: %s" % (lost.X, said))
    storm(SECS // 4, stop)
    lost.nothing_left("the net stopped under the storm", 30)


def accidents():
    need_bulk()
    if TOY:
        raise Skip("a toy is one net, started by its own command")
    if not sudo_ok():
        raise Skip("no passwordless sudo to kill what runs as root")
    lost.X = free_net()
    print("      ACCIDENTS_SEED=%d" % SEED)
    with tempfile.TemporaryDirectory() as where:
        lost.log_here(where)
        try:
            lost.started()
            steps(t_storm, t_after, t_stop)
        except Fail:
            print("      what was left: %s" % items_left()[:12])
            print("      the last lines of the log of %s:" % lost.X)
            for line in [x for x in lost.SAID if " TRACE " not in x][-40:]:
                print("        " + line[:300])
            raise
        finally:
            if lost.programs():
                cloonix("stop", lost.X)
            del os.environ["CLOONIX_LOG_SOCKET"]


if __name__ == "__main__":
    run("accidents under a crowd", accidents)
