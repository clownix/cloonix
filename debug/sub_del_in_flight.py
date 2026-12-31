#!/usr/bin/env python3
"""sub_del_in_flight - a delete thrown at an item right behind a plug of its
own: a cnt, a tap, a kvm, a nat, an a2b and a c2c with its peer there
deleted while their plug may still be in flight. Both commands must be
answered, ok or ko, never with the client's NO ANSWER; the delete succeeds;
neither the item nor the lan stays; no plug reaches cloonix-lan after the
process of its item was stopped (its "No such device").
Where the delete lands in the plug is a matter of milliseconds, so each kind
is tried with the delay swept over the plug's round trip:

    DEL_TRIES_CNT, DEL_TRIES_TAP, DEL_TRIES_KVM   (default 10, 10, 3)
    DEL_TRIES_NAT, DEL_TRIES_A2B, DEL_TRIES_C2C   (default 10, 10, 3)

Then a cnt deleted behind its own add, DEL_TRIES_ADD times (default 10), the
delay swept over the create: the delete lands in one of its steps (the
overlay mounted by a child of suid-power, the box, the eths) or after
it. The add is answered, ok or ko "deleted"; the delete ok once the cnt is
gone, never ko for a step it stopped; no ERROR names the cnt but an early
"del refused: nothing named" (the add not at the server yet), no mount of
an earlier one found busy; the first name added again is taken at once.

Then a cnt deleted right behind a cnf of its cpu, on one connection: the
answer of the cnf is no answer for the delete, whose ok means that the name is
free, added again at once.

Last a kvm deleted and added again under its name while the 30 s pass after
which the server looks whether the first one started: it judged the new one,
not yet there, and ended it.
"""
import re
import subprocess
import time
from sublib import *

L = "tisubDl"


TRIES = {"cnt": env_i("DEL_TRIES_CNT", 10), "tap": env_i("DEL_TRIES_TAP", 10),
         "kvm": env_i("DEL_TRIES_KVM", 3), "nat": env_i("DEL_TRIES_NAT", 10),
         "a2b": env_i("DEL_TRIES_A2B", 10), "c2c": env_i("DEL_TRIES_C2C", 3),
         "add": env_i("DEL_TRIES_ADD", 10), "cnf": env_i("DEL_TRIES_CNF", 5)}
# what the plug names after the item
ITF = {"cnt": ["eth0"], "tap": [], "kvm": ["eth0"], "nat": [], "a2b": ["A"],
       "c2c": []}
# the letter of its names
KEY = {"cnt": "c", "tap": "t", "kvm": "k", "nat": "n", "a2b": "a", "c2c": "x",
       "add": "e", "cnf": "s"}
NAMES = ["tisubD%s%d" % (KEY[k], i) for k in TRIES for i in range(TRIES[k])]


def lan_left():
    return re.search(r"(?<![A-Za-z0-9_])%s(?![A-Za-z0-9_])" % L, dump_list())


def race(name, itf, delay):
    """The plug in the background, the delete delay seconds behind it."""
    show("cloonix cli %s plug %s %s &" % (NET, " ".join([name] + itf), L))
    plug = subprocess.Popen(CLOONIX + ["cli", NET, "plug", name] + itf + [L],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            text=True, stdin=subprocess.DEVNULL)
    time.sleep(delay)
    must(cli("del", name), "del %s %.0f ms behind its plug" % (name, delay * 1000))
    try:
        out, err = plug.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        plug.kill()
        raise Fail("the plug of %s never came back" % name)
    if "NO ANSWER" in err:
        raise Fail("the plug of %s was never answered:\n%s" % (name, err.strip()))
    if plug.returncode not in (0, 1):
        raise Fail("the plug of %s exited %d: %s"
                   % (name, plug.returncode, (err + out).strip()))
    wait_topo(name, False, timeout=60)
    end = time.time() + 30
    while lan_left():
        if time.time() > end:
            raise Fail("lan %s stayed after %s was deleted" % (L, name))
        time.sleep(0.2)
    return plug.returncode == 0


def race_add(name, delay):
    """The add of a cnt in the background, its delete delay seconds behind."""
    args = ["add", "cnt", name, "eth=1", CNT_ROOTFS]
    show("cloonix cli %s %s &" % (NET, " ".join(args)))
    add = subprocess.Popen(CLOONIX + ["cli", NET] + args,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           text=True, stdin=subprocess.DEVNULL)
    time.sleep(delay)
    # the add not at the server yet, or parked while its tar.gz is extracted
    end = time.time() + 60
    r = cli("del", name)
    while (r.returncode and "nothing has that name" in r.stdout + r.stderr
           and time.time() < end):
        time.sleep(0.2)
        r = cli("del", name, quiet=True)
    try:
        out, err = add.communicate(timeout=120)
    except subprocess.TimeoutExpired:
        add.kill()
        raise Fail("the add of %s never came back" % name)
    if r.returncode:
        raise Fail("del %s %.0f ms behind its add: %s\nthe add said: %s"
                   % (name, delay * 1000, (r.stderr + r.stdout).strip(),
                      (err + out).strip() or "nothing"))
    if "NO ANSWER" in err:
        raise Fail("the add of %s was never answered:\n%s" % (name, err.strip()))
    if add.returncode not in (0, 1) or \
       (add.returncode == 1 and "reason: deleted" not in err):
        raise Fail("the add of %s exited %d: %s"
                   % (name, add.returncode, (err + out).strip()))
    wait_topo(name, False, timeout=60)
    return add.returncode == 0


def adds_raced():
    """A cnt deleted behind its own add, the delay swept over the create."""
    names = ["tisubDe%d" % i for i in range(TRIES["add"])]
    if not names:
        return
    mark = ti.syslog_mark()
    ok = 0
    for i, name in enumerate(names):
        ok += race_add(name, 0.1 * i)
    print("      add: %d done before the delete, %d stopped by it, all "
          "answered, every delete ok" % (ok, len(names) - ok))
    must(cli("add", "cnt", names[0], "eth=1", CNT_ROOTFS),
         "add cnt %s again" % names[0])
    delete(names[0])
    bad = [ln for ln in ti.syslog_after(mark).decode(
           "utf-8", "replace").splitlines()
           if re.search(r"KERR: %s .*tisubDe\d" % re.escape(NET), ln)
           and (("ERROR" in ln and "del refused: nothing named" not in ln)
                or "busy, its old mounts" in ln)]
    if bad:
        raise Fail("%d KERR line(s) of the raced adds, the first:\n%s"
                   % (len(bad), bad[0]))
    print("      %s added again at once, no ERROR of the raced adds"
          % names[0])


def asked(door, client, tid, *words):
    show("cloonix cli %s %s" % (NET, " ".join(words)))
    door.send_json(dict(client.to_json(list(words)), tid=tid))


def answered(door, tid):
    """(True for an ok, what it says) of the request tid"""
    while True:
        got = door.recv_json()
        if got is None:
            raise Fail("no answer to the request %d in 15 s" % tid)
        if got.get("tid") == tid and "status" in got.get("fctident", ""):
            return got["fctident"] == "status_ok", got


def cnf_raced():
    """cnf, then del, not waiting for the answer of the first; then add"""
    client, = client_modules("client")
    ip, port, passwd = client.resolve(NET, client.load_config()[0])
    name = "tisubDs0"
    for i in range(TRIES["cnf"]):
        door = client.Doorways(ip, port, passwd)
        try:
            for step, words in enumerate((
                    ("add", "cnt", name, "eth=1", CNT_ROOTFS),
                    ("cnf", name, "cpu=50"), ("del", name),
                    ("add", "cnt", name, "eth=1", CNT_ROOTFS),
                    ("del", name))):
                asked(door, client, step + 1, *words)
                if words[0] == "cnf":
                    continue
                ok, got = answered(door, step + 1)
                if not ok:
                    raise Fail("%s, a cnf just before its del: %s"
                               % (" ".join(words), got))
        finally:
            door.close()
    print("      cnf: %d cnt(s) deleted behind a cnf, each added again at "
          "once" % TRIES["cnf"])


AGAIN = "tisubDagain"


def kvm_again():
    if no_kvm("a kvm made again 30 s after the first of its name"):
        return
    add = ["add", "kvm", AGAIN, "ram=1024", "cpu=1", "eth=1", KVM_ROOTFS]
    must(cli(*add), "add kvm %s" % AGAIN)
    t0, nb = time.time(), 0
    time.sleep(27)
    while time.time() < t0 + 32:
        must(cli("del", AGAIN), "del %s" % AGAIN)
        must(cli(*add), "add kvm %s again" % AGAIN)
        nb += 1
    delete(AGAIN)
    print("      kvm: %d times deleted and added again 30 s after the first, "
          "each one started" % nb)


def c2c_peered(name):
    """A c2c to the peer net, its tcp and udp up: its plug goes to cloonix-lan."""
    must(cli("add", "c2c", name, PEER), "add c2c %s" % name)
    end = time.time() + 60
    while not (in_topo(name) and ti.c2c_peered(name, NET)):
        if time.time() > end:
            raise Fail("c2c %s is not peered in 60s" % name)
        time.sleep(0.2)


def sub_del_in_flight():
    clean(AGAIN, *NAMES)
    mark = ti.syslog_mark()
    try:
        for kind in ("cnt", "tap", "kvm", "nat", "a2b", "c2c"):
            if kind == "kvm" and no_kvm("a kvm deleted behind its plug"):
                continue
            ok = 0
            for i in range(TRIES[kind]):
                name = "tisubD%s%d" % (KEY[kind], i)
                if kind == "cnt":
                    add_cnt(name, "v")
                elif kind == "kvm":
                    kvm(name, eth="v")
                elif kind == "c2c":
                    c2c_peered(name)
                else:
                    must(cli("add", kind, name), "add %s %s" % (kind, name))
                    wait_topo(name, True)
                delay = {"kvm": 0.03, "c2c": 0.25}.get(kind, 0.01) * i
                ok += race(name, ITF[kind], delay)
            print("      %s: %d plug(s) done before the delete, %d refused by "
                  "it, all answered" % (kind, ok, TRIES[kind] - ok))
        late = [ln for ln in ti.syslog_after(mark).decode(
                "utf-8", "replace").splitlines()
                if re.search(r"cloonix-lan\S*: KERR: %s .*No such device"
                             % re.escape(NET), ln)]
        if late:
            raise Fail("%d plug(s) reached cloonix-lan after their item was "
                       "stopped, the first:\n%s" % (len(late), late[0]))
        adds_raced()
        cnf_raced()
        kvm_again()
    finally:
        clean(AGAIN, *NAMES)


if __name__ == "__main__":
    run("delete behind a plug in flight", sub_del_in_flight)
