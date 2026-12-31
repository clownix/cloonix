#!/usr/bin/env python3
"""sub_trace_events - the trace subscriptions the gui lives on: box and
nspace report a container as it is created, kvm reports a kvm, json_cli
reports every message; lan reports a plug made and an unplug, after a ctrl-c in
another trace of lan, snf a capture started again, c2c a c2c created, its
udp traffic entered, its lan and its end; trace probe walks the pipe to a guest and finds it whole. A plug and an
unplug of a c2c with its peer there are answered once its port is in and
out of the lan.
"""
import signal
import subprocess
import threading
import time
from sublib import *

C, K = "tisubTc", "tisubTk"
L, LC = "tisubTl", "tisubTlc"
C2C = "%s2%s" % (NET, PEER)


class Trace:
    def __init__(self, kind):
        show("cloonix cli %s trace %s" % (NET, kind))
        self.kind = kind
        self.p = subprocess.Popen(CLOONIX + ["cli", NET, "trace", kind],
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True,
                                  preexec_fn=lambda: signal.signal(
                                      signal.SIGINT, signal.SIG_DFL))
        self.out = []
        self.live = threading.Event()
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        for line in self.p.stdout:
            if line.startswith("# waiting"):
                self.live.set()
            self.out.append(line.rstrip("\n"))
        self.live.set()

    def start(self):
        self.live.wait(15)
        if self.p.poll() is not None:
            raise Fail("trace %s did not stay: %s"
                       % (self.kind, self.p.stderr.read()))
        return self

    def saw(self, name, words="", timeout=60):
        """A block "<kind> <name>", or a line "<time> <kind> <name>: ...",
        holding words."""
        head = "%s %s" % (self.kind, name)
        end = time.time() + timeout
        while time.time() < end:
            if any((l.startswith(head) or (" %s:" % head) in l) and words in l
                   for l in self.out):
                return True
            time.sleep(0.2)
        return False

    def holds(self, words, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            if any(words in l for l in self.out):
                return True
            time.sleep(0.2)
        return False

    def stop(self):
        self.p.terminate()
        self.p.wait(5)

    def ctrl_c(self):
        self.p.send_signal(signal.SIGINT)
        self.p.wait(10)


def c2c_cabled(on):
    """The answer of the plug or unplug just made holds in the lan."""
    ports = ti.lan_ports(LC)
    if bool(ports) != on:
        raise Fail("%s %s %s answered ok, the ports of %s: %s"
                   % ("plug" if on else "unplug", C2C, LC, LC, ports))


def lan_snf_c2c():
    first, lan, snf = [Trace(k).start() for k in ("lan", "lan", "snf")]
    first.ctrl_c()
    must(cli("plug", C, "eth0", L), "plug")
    if not lan.saw(L, "plug of %s 0 made" % C):
        raise Fail("trace lan did not report the plug of %s on %s:\n%s"
                   % (C, L, "\n".join(lan.out[-10:])))
    must(cli("cnf", C, "eth0", "sniff=off"), "sniff=off")
    must(cli("cnf", C, "eth0", "sniff=on"), "sniff=on")
    if not snf.holds("snf %s 0: up" % C):
        raise Fail("trace snf did not report the capture of %s eth0 started "
                   "again:\n%s" % (C, "\n".join(snf.out[-10:])))
    must(cli("unplug", C, "eth0", L), "unplug")
    if not (lan.saw(L, "unplug of %s 0 made" % C) and lan.saw(L, "gone")):
        raise Fail("trace lan did not report the unplug of %s and %s gone:"
                   "\n%s" % (C, L, "\n".join(lan.out[-10:])))
    snf.stop()
    lan.stop()
    c2c = Trace("c2c").start()
    must(cli("add", "c2c", C2C, PEER), "add c2c")
    end = time.time() + 60
    while not (in_topo(C2C) and ti.c2c_peered(C2C, NET)):
        if time.time() > end:
            raise Fail("%s is not peered in 60s\n%s"
                       % (C2C, "\n".join(c2c.out[-15:])))
        time.sleep(0.2)
    must(cli("plug", C2C, LC), "plug c2c")
    c2c_cabled(True)
    for words in ("created, master toward %s" % PEER, "tcp to the peer up",
                  "udp traffic entered", "on lan %s" % LC):
        if not c2c.saw(C2C, words):
            raise Fail("trace c2c did not report '%s' of %s:\n%s"
                       % (words, C2C, "\n".join(c2c.out[-15:])))
    must(cli("unplug", C2C, LC), "unplug c2c")
    c2c_cabled(False)
    if not c2c.saw(C2C, "off lan %s" % LC):
        raise Fail("trace c2c did not report %s off %s:\n%s"
                   % (C2C, LC, "\n".join(c2c.out[-15:])))
    must(cli("plug", C2C, LC), "plug c2c again")
    c2c_cabled(True)
    delete(C2C)
    if not c2c.saw(C2C, "freed, as asked"):
        raise Fail("trace c2c did not report %s freed:\n%s"
                   % (C2C, "\n".join(c2c.out[-15:])))
    c2c.stop()


def sub_trace_events():
    clean(C, K, C2C)
    try:
        traces = [Trace(k).start() for k in ("box", "nspace", "json_cli")]
        add_cnt(C, "s")
        wait_answer(C)
        for t in traces[:2]:
            if not t.saw(C):
                raise Fail("trace %s never reported %s" % (t.kind, C))
        if not any("cnt_add" in l and C in l for l in traces[2].out):
            raise Fail("trace json_cli did not carry the cnt_add of %s" % C)
        for t in traces:
            t.stop()
        lan_snf_c2c()
        kvm_too = not no_kvm("the trace kvm and the probe of a kvm")
        if kvm_too:
            t = Trace("kvm").start()
            must(cli("add", "kvm", K, "ram=1024", "cpu=1", "eth=1",
                     KVM_ROOTFS), "add kvm")
            if not t.saw(K):
                raise Fail("trace kvm never reported %s" % K)
            t.stop()
        show("cloonix cli %s trace probe %s" % (NET, C))
        r = subprocess.run(CLOONIX + ["cli", NET, "trace", "probe", C],
                           capture_output=True, text=True, timeout=60)
        if r.returncode or "whole end to end" not in r.stdout:
            raise Fail("trace probe %s: rc %d\n%s%s"
                       % (C, r.returncode, r.stdout, r.stderr))
        if kvm_too:
            wait_answer(K, timeout=BOOT)
            r = subprocess.run(CLOONIX + ["cli", NET, "trace", "probe", K],
                               capture_output=True, text=True, timeout=60)
            if r.returncode or "whole end to end" not in r.stdout:
                raise Fail("trace probe %s: rc %d\n%s%s"
                           % (K, r.returncode, r.stdout, r.stderr))
            delete(K)
        delete(C)
    finally:
        clean(C, K, C2C)


if __name__ == "__main__":
    run("trace events and probe", sub_trace_events)
