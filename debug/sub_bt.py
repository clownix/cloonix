#!/usr/bin/env python3
"""sub_bt - a bt, a Bluetooth air, through the server:

  add        add bt: in dump json and dump commands, its show of no kvm,
             env indoor, capture off; the name taken a second time refused
  keys       env=open: in its show and in dump commands; refusals in the
             words of the air: env=space, a place given by the air instead
             of the map, a key of nothing, bt= of a bt that does not exist,
             bt= of a container
  sniff      sniff=on: sky=1 in dump json, the line in dump commands, the
             header of link type 256 on the sniff; sniff=off
  kvm        a kvm, cnf <kvm> bt=<bt> answered once its kernel drives the
             controller: hci0 in the guest and the kvm in the show at the
             answer; in dump json and dump commands, no timeout nor failure
             of its kernel's init in dmesg; its place on the map in the
             show of the air; bt=off answered off the air, hci0 gone
  del        del: the bt out of dump json and dump commands, its kvm left
             with no bt

    ./sub_bt.py [net] [peer]          defaults: nemo mito
"""
import struct
import subprocess
import time
from sublib import *

BT = "tisubbt"
CNT = "tisubbtc"
KVM = "tisubbtk"


def show():
    return must(cli("cnf", BT, "show"), "cnf %s show" % BT)


def bt_of_topo():
    for b in ftopo().get("bt", []) or []:
        if b.get("name") == BT:
            return b
    return None


def refused(args, words):
    r = cli("cnf", *args)
    out = (r.stdout + r.stderr).strip()
    if r.returncode == 0 or words not in out:
        raise Fail("cnf %s: %s expected refused with %r, got %s"
                   % (" ".join(args), "it was" if r.returncode else "taken",
                      words, out))


def until(what, test, secs):
    end = time.time() + secs
    while time.time() < end:
        if test():
            return
        time.sleep(0.2)
    raise Fail("%s not in %d s" % (what, secs))


def t_add():
    must(cli("add", "bt", BT), "add bt %s" % BT)
    if not bt_of_topo():
        raise Fail("%s not in the bt of dump json" % BT)
    if "add bt %s" % BT not in dump_list():
        raise Fail("dump commands lacks add bt %s" % BT)
    s = show()
    for words in ("bt %s: 0 kvm on the air" % BT, "env indoor",
                  "capture off"):
        if words not in s:
            raise Fail("the show of %s lacks %r:\n%s" % (BT, words, s))
    r = cli("add", "bt", BT)
    if r.returncode == 0:
        raise Fail("add bt %s taken twice" % BT)


def t_keys():
    must(cli("cnf", BT, "env=open"), "cnf %s env=open" % BT)
    if "env open" not in show():
        raise Fail("env=open not in the show of %s" % BT)
    if "cnf %s env=open" % BT not in dump_list():
        raise Fail("dump commands lacks cnf %s env=open" % BT)
    refused([BT, "env=space"], "env=space: indoor, open or free")
    refused([BT, "kvm1", "x=3"], "not a setting cloonix knows")
    refused([BT, "kvm1", "tx=40"], "tx in dBm -20..20")
    refused(["tisubbtnone", "bt=nobt"], "no machine and no air of that name")
    add_cnt(CNT, "v")
    wait_answer(CNT)
    refused([CNT, "bt=nobt"], "bt=nobt: no bt of that name")
    refused([CNT, "bt=%s" % BT], "a container has no Bluetooth")
    delete(CNT)


def t_sniff():
    must(cli("cnf", BT, "sniff=on"), "cnf %s sniff=on" % BT)
    if (bt_of_topo() or {}).get("sky") != 1:
        raise Fail("sniff=on, the bt of dump json: %s" % bt_of_topo())
    if "cnf %s sniff=on" % BT not in dump_list():
        raise Fail("dump commands lacks cnf %s sniff=on" % BT)
    p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff", BT, "--line"],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, stdin=subprocess.DEVNULL)
    hdr = ""
    try:
        end = time.time() + 15
        while time.time() < end and not hdr:
            line = p.stdout.readline()
            if line.startswith("hdr "):
                hdr = line.split()[1]
            elif not line:
                break
    finally:
        p.terminate()
        p.wait(timeout=10)
    if len(hdr) != 48 or struct.unpack("<I",
                                       bytes.fromhex(hdr)[20:24])[0] != 256:
        raise Fail("the sniff of %s gave no pcap header of link type 256: "
                   "%r" % (BT, hdr))
    must(cli("cnf", BT, "sniff=off"), "cnf %s sniff=off" % BT)
    if (bt_of_topo() or {}).get("sky"):
        raise Fail("sniff=off, the bt still captured: %s" % bt_of_topo())


def hci0(present):
    out = ssh(KVM, "ls /sys/class/bluetooth 2>/dev/null; true", quiet=True)
    return ("hci0" in out) == present


def t_kvm():
    need_kvm()
    kvm(KVM, eth="v")
    t0 = time.time()
    must(cli("cnf", KVM, "bt=%s" % BT), "cnf %s bt=%s" % (KVM, BT))
    # ok only once the kernel of the kvm drives its controller on the air
    print("      cnf %s bt=%s answered in %.1fs" % (KVM, BT, time.time() - t0))
    if not hci0(True):
        raise Fail("cnf %s bt=%s answered ok, no hci0 in %s" % (KVM, BT, KVM))
    if " %s " % KVM not in show():
        raise Fail("cnf %s bt=%s answered ok, not in the show:\n%s"
                   % (KVM, BT, show()))
    time.sleep(5)
    bad = ssh(KVM, "dmesg | grep -iE 'hci0.*(timeout|fail|error)'; true")
    if bad.strip():
        raise Fail("the init of the controller in the kernel of %s:\n%s"
                   % (KVM, bad))
    until("%s on the air" % KVM,
          lambda: "1 kvm on the air" in show() and " %s " % KVM in show(),
          20)
    if (bt_of_topo() or {}).get("kvms") != KVM:
        raise Fail("dump json: the kvms of %s: %s" % (BT, bt_of_topo()))
    if "cnf %s bt=%s" % (KVM, BT) not in dump_list():
        raise Fail("dump commands lacks cnf %s bt=%s" % (KVM, BT))
    must(cli("cnf", KVM, "map", "x=40", "y=-3"), "cnf %s map x=40" % KVM)
    until("x=40 in the show", lambda: "x=40.0 y=-3.0" in show(), 10)
    print("      %s" % [l for l in show().splitlines() if KVM in l][0])
    must(cli("cnf", KVM, "bt=off"), "cnf %s bt=off" % KVM)
    if "0 kvm on the air" not in show():
        raise Fail("cnf %s bt=off answered ok, still on the air:\n%s"
                   % (KVM, show()))
    until("hci0 gone from %s" % KVM, lambda: hci0(False), 5)
    if "cnf %s bt=" % KVM in dump_list():
        raise Fail("bt=off, dump commands still has cnf %s bt=" % KVM)
    must(cli("cnf", KVM, "bt=%s" % BT), "cnf %s bt=%s again" % (KVM, BT))
    if not hci0(True):
        raise Fail("cnf %s bt=%s again answered ok, no hci0" % (KVM, BT))


def t_del():
    delete(BT)
    if bt_of_topo():
        raise Fail("%s deleted, still in dump json" % BT)
    body = dump_list()
    if "add bt %s" % BT in body or "bt=%s" % BT in body:
        raise Fail("%s deleted, still in dump commands:\n%s" % (BT, body))
    if KVM_ROOTFS:
        until("hci0 gone from %s with its air" % KVM, lambda: hci0(False),
              30)
        delete(KVM)


def sub_bt():
    steps(t_add, t_keys, t_sniff, t_kvm, t_del)


if __name__ == "__main__":
    run("bt", sub_bt)
