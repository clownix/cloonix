#!/usr/bin/env python3
"""sub_sniff_at_ok - a capture is open to a sniff the moment cnf sniff=on
says ok: the ok waits for its socket to listen, not for the one of a capture
stopped a moment before under the same path; and it is off the moment cnf
sniff=off says ok: its snf has ended. For an eth on
a lan, then for an air of a container radio just plugged: on, a sniff at
once that is neither refused nor arms the capture itself, off, its snf gone
from /proc, and on again with no pause, ROUNDS times; no KERR of the
capture code naming them but refusals, an off ending its subscribers as a
nominal path. The air is skipped without mac80211_hwsim (sub_cntwifi
loads it when sudo can). Between them, an on right behind an off, on a bt
whose process is held: no ok of the on before that process answered it.

    SNIFF_ROUNDS   rounds on each   (default 5)
"""
import os
import re
import subprocess
import threading
import time
from sublib import *

A, C, L, AIR = "tisubSoa", "tisubSoc", "tisubSol", "tisubSoair"
BTA = "tisubSob"
ROUNDS = int(os.environ.get("SNIFF_ROUNDS", "5"))


def at_once(name, itf):
    """A sniff started as the ok came: its '# waiting' line, no refusal and
    no 'was not sniffed, done now' of its own."""
    words = [name] + ([itf] if itf else [])
    show("cloonix cli %s sniff %s --count" % (NET, " ".join(words)))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff"] + words + ["--count"],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         text=True, stdin=subprocess.DEVNULL)
    live = threading.Event()
    said = []

    def drain():
        for line in p.stdout:
            if line.startswith("# waiting"):
                said.append(line)
                live.set()
        live.set()
    threading.Thread(target=drain, daemon=True).start()
    live.wait(15)
    p.terminate()
    try:
        p.wait(5)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait(5)
    err = (p.stderr.read() or "").strip()
    if not said:
        raise Fail("sniff %s just after the ok of cnf sniff=on: %s"
                   % (" ".join(words), err[-300:] or "no answer in 15 s"))
    if "done now" in err:
        raise Fail("the ok of cnf %s sniff=on left it not sniffed, the sniff "
                   "armed it itself: %s" % (" ".join(words), err[-300:]))


def snfs(name):
    """the pids of the snf of <name>_0 in /proc; an air has none"""
    return captures_of(name).get(name + "_0", [])


def rounds(name, itf):
    words = [name] + ([itf] if itf else [])
    line = "cnf %s" % " ".join(words)
    seen = 0
    for i in range(ROUNDS):
        must(cli("cnf", *(words + ["sniff=on"])), line + " sniff=on")
        at_once(name, itf)
        on = snfs(name)
        seen += len(on)
        must(cli("cnf", *(words + ["sniff=off"])), line + " sniff=off")
        left = [pid for pid in snfs(name) if pid in on]
        if left:
            raise Fail("the ok of %s sniff=off came with its snf %s still "
                       "there" % (line, left))
    print("      %s: %d rounds of on, a sniff at once, off%s" % (line[4:],
          ROUNDS, ", its snf gone at each ok" if seen else ""))


CAPTURE_SRC = re.compile(rb" (?:snf|pcap_relay|wifi_air|pcap_fan|port_ring)\.c:")


def capture_kerr_none(mark, names):
    """no KERR of the capture code naming them since mark, refusals aside"""
    stamp = ("KERR: %s " % NET).encode()
    word = re.compile(rb"\b(?:%s)\b" % b"|".join(re.escape(n.encode())
                                                 for n in names))
    got = [l[l.find(b"KERR"):].decode(errors="replace")
           for l in ti.syslog_after(mark).splitlines()
           if stamp in l and CAPTURE_SRC.search(l) and word.search(l)
           and b"refused" not in l]
    if got:
        raise Fail("%d KERR of the capture code for %s, none wanted:\n  %s"
                   % (len(got), " ".join(names), "\n  ".join(got[:10])))
    print("      no KERR of the capture code for %s" % " ".join(names))


def asked(name, val):
    show("cloonix cli %s cnf %s sniff=%s &" % (NET, name, val))
    return subprocess.Popen(CLOONIX + ["cli", NET, "cnf", name,
                                       "sniff=" + val],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, stdin=subprocess.DEVNULL)


def crossed(name):
    """An on right behind an off, of another client, their answers late: the
    state of before the off is not that of the on."""
    must(cli("cnf", name, "sniff=on"), "cnf %s sniff=on" % name)
    pids = [str(p) for p in pgrep("cloonix-bt-air %s .* %s( |$)"
                                  % (NET, name))]
    if not pids:
        raise Fail("no process of the bt %s" % name)
    sudo("kill", "-STOP", *pids)
    try:
        off = asked(name, "off")
        end = time.time() + 5
        while "cnf %s sniff=on" % name in dump_list() and time.time() < end:
            time.sleep(0.05)
        on = asked(name, "on")
        time.sleep(1)
        early = on.poll()
    finally:
        sudo("kill", "-CONT", *pids)
    said = on.communicate(timeout=30)[0].strip()
    off.communicate(timeout=30)
    if early is not None:
        raise Fail("the on of bt %s answered %d with its process held: %s"
                   % (name, early, said))
    if on.returncode:
        raise Fail("the on of bt %s behind an off: %s" % (name, said))
    at_once(name, "")
    must(cli("cnf", name, "sniff=off"), "cnf %s sniff=off" % name)
    print("      bt: an on behind an off answered by its process alone")


def sub_sniff_at_ok():
    clean(A, C, BTA)
    mark = ti.syslog_mark()
    names = [A]
    try:
        add_cnt(A, "v")
        must(cli("plug", A, "eth0", L), "plug %s eth0 %s" % (A, L))
        wait_answer(A)
        rounds(A, "eth0")
        delete(A)
        must(cli("add", "bt", BTA), "add bt")
        crossed(BTA)
        delete(BTA)
        if module_loaded():
            add_cnt(C, "v", ("wlan=1",))
            wait_answer(C)
            # suid_power has the air within a beat of the plug: the ok of
            # sniff=on waits for it
            must(cli("plug", C, "wlan0", AIR), "plug %s wlan0 %s" % (C, AIR))
            rounds(AIR, "")
            names.append(AIR)
            delete(C)
        time.sleep(1)
        capture_kerr_none(mark, names)
    finally:
        clean(A, C, BTA)


if __name__ == "__main__":
    run("sniff=on ok, a sniff at once", sub_sniff_at_ok)
