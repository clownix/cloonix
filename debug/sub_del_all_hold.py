#!/usr/bin/env python3
"""sub_del_all_hold - the objects asked for while a del all runs are made
once it ends, in the order asked, none refused: a kvm and containers make
the del all last, 4, then 8, 16 and 32 of them until it lasts enough to be
met; during it the page posts a tap, a nat and an a2b,
and the command line asks a tap and a container then its plug. When the
del all answers ok, each new object is there, the container on its lan, the
old ones gone; the syslog says the requests were held and played after the
del all, and has no "a del all is running" refusal. In a toy run, which
makes no kvm, a cnt stands for the kvm.
Then kvms deleted while they are made, their image looked at, their disk
made, their launch: a del of each some ms behind its add, then a del all
behind the adds of 4. Every request answered, nothing there once the delete
says ok, no process of them left.
"""
import json
import shlex
import subprocess
import time
from sublib import *

OLD_K = "tisubYk"
OLD = ["tisubY%d" % i for i in range(32)]
W_TAP, W_NAT, W_A2B = "tisubYwt", "tisubYwn", "tisubYwa"
C_TAP, C_CNT, C_LAN = "tisubYct", "tisubYcc", "tisubYcl"
NEW = (W_TAP, W_NAT, W_A2B, C_TAP, C_CNT)


def popen(*lines):
    """the cloonix lines one after the other, the next if the last went
    well, in the background"""
    cl = " ".join(shlex.quote(x) for x in CLOONIX)
    for line in lines:
        show("cloonix " + line)
    return subprocess.Popen(" && ".join("%s %s" % (cl, l) for l in lines),
                            shell=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True,
                            stdin=subprocess.DEVNULL)


def names():
    """every name of an object of the net, in one dump"""
    t = ftopo()
    return set(o.get("name") for k in ("cnt", "kvm", "tap", "nat", "a2b")
               for o in (t.get(k) or []))


def answered(p, what, timeout=180):
    try:
        out, _ = p.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.kill()
        raise Fail("%s: no end in %ds" % (what, timeout))
    if p.returncode:
        raise Fail("%s: exit %d\n  %s" % (what, p.returncode,
                                          out.strip().replace("\n", "\n  ")))


def met(web, mark, olds):
    """One del all of those containers and of OLD_K, if there, the new
    objects asked during it. False when it ended before all were asked."""
    d = popen("cli %s del all" % NET)
    # running: its client waits for the end, and the first object is gone
    end = time.time() + 30
    while d.poll() is None and set(olds) <= names():
        if time.time() > end:
            raise Fail("del all: no object gone in 30s")
    if d.poll() is not None:
        answered(d, "del all")
        return False
    origin = "https://" + web.host
    t = popen("cli %s add tap %s" % (NET, C_TAP))
    c = popen("cli %s add cnt %s eth=1 %s" % (NET, C_CNT, CNT_ROOTFS),
              "cli %s plug %s eth0 %s" % (NET, C_CNT, C_LAN))
    for route, name in (("add-tap", W_TAP), ("add-nat", W_NAT),
                        ("add-a2b", W_A2B)):
        st, out = web.request("POST", "/ctl/" + route,
                              json.dumps({"name": name}), origin)
        if st != 200:
            raise Fail("POST /ctl/%s during the del all: %d %s"
                       % (route, st, out.strip()))
    answered(d, "del all")
    answered(t, "add tap %s during the del all" % C_TAP)
    answered(c, "add cnt %s then its plug, during the del all" % C_CNT)
    for n in NEW:
        wait_topo(n, True, timeout=60)
    for n in [OLD_K] + olds:
        if in_topo(n):
            raise Fail("%s survived the del all" % n)
    if "%s eth0" % C_CNT not in topo():
        raise Fail("%s eth0 is not on %s:\n%s" % (C_CNT, C_LAN, topo()))
    return ti.syslog_after(mark).count(b"played after it") > 0


def del_all_hold():
    clean(OLD_K, *OLD, *NEW)
    kvm_or_cnt(OLD_K)
    web = Web()
    mark = ti.syslog_mark()
    try:
        for nb in (4, 8, 16, 32):
            for n in OLD[:nb]:
                add_cnt(n, "v")
            held = met(web, mark, OLD[:nb])
            if held:
                break
            print("      the del all of %d containers was over first" % nb)
            clean(*NEW)
        if not held:
            # the cpus taken by others: nothing to judge
            raise Skip("a del all of %d containers never met by a request: "
                       "nothing was held" % nb)
        kerr(mark, "the requests of the del all", "played after it",
             where=("recv_from_client.c",))
        late = [l for l in ti.syslog_after(mark).splitlines()
                if b"a del all is running" in l]
        if late:
            raise Fail("refused during the del all:\n  %s"
                       % b"\n  ".join(late).decode(errors="replace"))
        print("      objects asked during the del all, made after it, "
              "the container on its lan")
    finally:
        clean(OLD_K, *OLD, *NEW)


BORN = ["tisubYb%d" % i for i in range(4)]


def kvms_there():
    """the kvms of BORN in the net, then their processes"""
    return sorted(set(BORN) & names()) + [
        cmdline(p) for p in pgrep("cloonix-kvm|cloonix-dtach")
        if set(BORN) & set(cmdline(p).split())]


def kvm_being_made():
    if no_kvm("kvms deleted while they are made"):
        return
    client, = client_modules("client")
    ip, port, passwd = client.resolve(NET, client.load_config()[0])
    adds, dels = [client.Doorways(ip, port, passwd) for _ in range(2)]
    said, tid = {}, 0

    def ask(door, *words):
        nonlocal tid
        tid += 1
        door.send_json(dict(client.to_json(list(words)), tid=tid))
        return tid

    def told(door, nb):
        """ok or ko of the request nb, those of others kept"""
        while nb not in said:
            got = door.recv_json()
            if got is None:
                raise Fail("no answer to the request %d in 15 s, or the "
                           "server gone" % nb)
            if "status" in got.get("fctident", ""):
                said[got["tid"]] = got["fctident"]
        return said[nb]

    def add(name):
        return ask(adds, "add", "kvm", name, "ram=256", "cpu=1", "eth=1",
                   KVM_ROOTFS)

    show("40 add kvm %s, each deleted 0 to 39 ms behind; 20 del all behind "
         "the adds of 4" % BORN[0])
    try:
        for ms in range(40):
            asked = add(BORN[0])
            time.sleep(ms / 1000)
            end = time.time() + 20
            # the add not at the server yet
            while told(dels, ask(dels, "del", BORN[0])) != "status_ok":
                if time.time() > end:
                    raise Fail("%s not deleted %d ms behind its add"
                               % (BORN[0], ms))
            told(adds, asked)
            if BORN[0] in names():
                raise Fail("%s there after the ok of its del" % BORN[0])
        for ms in range(0, 60, 3):
            asked = [add(n) for n in BORN]
            time.sleep(ms / 1000)
            told(dels, ask(dels, "del", "all"))
            for nb in asked:
                told(adds, nb)
            told(dels, ask(dels, "del", "all"))
        end = time.time() + 5
        while kvms_there():
            if time.time() > end:
                raise Fail("left of kvms deleted while they were made:\n  %s"
                           % "\n  ".join(kvms_there()))
            time.sleep(0.1)
    finally:
        adds.close()
        dels.close()
    print("      kvms deleted while they are made: all answered, none left")


if __name__ == "__main__":
    run("objects asked during a del all",
        lambda: steps(("del all", del_all_hold), ("being made", kvm_being_made)))
