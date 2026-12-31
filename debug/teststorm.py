#!/usr/bin/env python3
r"""teststorm - flows on a moving target: iperf3 never stops while the
topology around it and under it is torn and rebuilt at random, by several
hands at once, with no pause: the machine has no cpu left to give.

    ./teststorm.py [net] [peer]          defaults: nemo mito

Two nets up and the image flow_trixie in bulk (vm_create/cnt_kvm_demo/
cnt_flow_trixie.sh); trixie for the bystanders, trixie.qcow2 for the one kvm
(skipped without it); in a toy run self_rootfs for all and no kvm. Both nets
are erased first. TESTSTORM_SECS (240) is the
length of the storm, TESTSTORM_SEED the dice (printed, so a run repeats),
TESTSTORM_HANDS (a hand a cpu, 2 to 6) the hands beside the first,
TESTSTORM_BURST (6) the most containers one creates at once.

The standing flows, each an iperf3 client that reconnects every 10 s until
the storm is over and counts what got through:

  A -> B    tcp over the lan, sniffed ports
  C -> D    udp 100 Mbit/s over the same lan
  A -> B    tcp over a second lan on not sniffed ports
  A -> P    tcp across the c2c to the peer net

The tcp comes by tides of TIDE seconds: as fast as it goes, the machine all
in the frames, then at 50 Mbit/s, the machine left to the hands: the most
frames and the most changes are not reached together.

The first hand, the only one that touches those flows, throws its dice
until the time is up, one of:

  sniff read      a sniff read a few seconds on any of the flowing ports,
                  a random filter, delivered and missing counted; one that
                  matches a flow crossing the port must deliver, unless a
                  throw on the path of that flow or a failed run of it
                  falls in the sniff
  sniff unread    a sniff whose client never reads, killed after a while
  sniff=off       the not sniffed port of a flow: capture off, a sniff arms it,
                  capture back on
  unplug          one end of a flow unplugged from its lan (a cnt, the c2c,
                  the peer), plugged back after a few seconds
  a2b in path     an a2b inserted under the udp flow, delay, loss or rate
                  set, then taken out and the lan restored
  bystander       a cnt added on the flow lan and a lan of its own, pinged,
                  kept for a while (up to three), deleted later
  tap, nat        added on the flow lan, deleted
  c2c rebuilt     the c2c deleted and added again, peered, cabled both sides
  kvm             once: a kvm cabled on the flow lan, booted, pinged, deleted
  dumps           topo, json, commands, pid, namespaces, lans
  positions       cnf x= y= and angle= of random items

The other hands, each on items and lans of its own, no pause either, one of:

  burst           2 to TESTSTORM_BURST containers created at once, cabled at
                  once, each pinged by the one before, flooded by ping -f,
                  a cable cut and put back under it, then deleted at once,
                  the flood still running one time in two
  chain           a cnt, an a2b, a cnt: pinged across, flooded, its loss
                  and delay changed, the a2b deleted under the flood
  items           three to five of nat, tap, a2b, sat, lte, nr, bt created at
                  once, placed on the canvas, deleted at once
  cables          the cable of a cnt taken out and put back ten times in a
                  row, then a ping
  clients         8 to 16 dumps asked at once, each answered within 20 s

Every ten throws of the first: dump commands within 10 s, every daemon's rss bounded, the
snf count (one process per capturable port) bounded by what the hands
hold, every lan of ftopo a bridge with ports. A trace json_cli
subscriber lives through the whole storm, and trace c2c and trace lan of
both nets beside it: their lines go with a failure that names a c2c or a
lan, and with a failed flow run no throw explains; the c2c lines and the
time cloonix-lan took for each plug are summed up at the end.

A cable put back carries a ping within 30 s, a c2c built again within 30 s
of its peering; both times are printed, the c2c's with when each side
entered the udp traffic and its lan by the traces. A plug is answered once its port is
in the lan, so a first ping lost after it prints the steps since the unplug.

After the storm: every flow reports how many of its runs got through (half
at least), and its failed runs by what iperf3 said, against the throws on
its path, those no throw explains by time; every path pinged with no loss;
tcp on each path at half its pre-storm rate at least; a fresh sniff counts;
no snf, no process and no bridge left for what was deleted; ftopo holds
exactly the standing topology; rss bounded; the nets erased and nothing of
theirs left running.

Standard library only; the helpers come from testitall.py and testbigflows.py
beside this file.
"""
import atexit
import os
import random
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import testitall as ti
from testitall import (Fail, cli, must, ssh, wait_answer, wait_topo, topo_names,
                       ftopo, in_topo, erase, add_cnt, address, ping,
                       ping_stats, Sniff, show, iperf_server, iperf_run,
                       mbits, c2c_peered, c2c_evidence,
                       lans_made, lan_ports)
from testbigflows import (rss_table, rss_check, answers_in, snf_count,
                          DAEMONS, RSS_BOUND_MB)
from trace_tail import TraceTail, merged
from many_clients import Clients

NET, PEER = ti.NET, ti.PEER
FLOW_ROOTFS = ti.FLOW_ROOTFS
CNT_ROOTFS = ti.CNT_ROOTFS
KVM_ROOTFS = ti.KVM_ROOTFS
SECS = int(os.environ.get("TESTSTORM_SECS", "240"))
SEED = int(os.environ.get("TESTSTORM_SEED", str(int(time.time()) % 100000)))
BOOT = int(os.environ.get("TESTITALL_BOOT", "240"))

A, B, C, D, P = "stA", "stB", "stC", "stD", "stP"
LAN, LANV, LANP, LAND = "stlan", "stlanv", "stlanp", "stlanD"
C2C = "%s2%s" % (NET, PEER)
A2B, TAP, NAT, KVM = "sta2b", "sttap", "stnat", "stK"
PORT2 = 5202

T0 = time.time()
DICE = random.Random(SEED)
BASE = {}
BYSTANDERS = []       # (name, lan) alive now
DELETED = set()       # every name that was created and deleted
KVM_DONE = [False]
COUNT = [0]           # bystanders created
CPUS = os.cpu_count() or 2
NB_HANDS = int(os.environ.get("TESTSTORM_HANDS", str(min(6, max(2, CPUS)))))
BURST = max(2, int(os.environ.get("TESTSTORM_BURST", "6")))
HANDS = []            # the hands beside the first
CALM = threading.Event()   # the time is up, or a hand found a fault
CLIENTS = []               # what gives their commands, many_clients.py
LOG = []              # (t, what) of every throw, the last on a failure
FLOWS = []            # the standing flows, for the sniffs that judge them
READS = []            # (t0, t1, what, delivered, flows it must see) of a sniff
TRACES = []           # trace c2c and trace lan of both nets
TIDE = 30             # s of a tide of the tcp flows, high then low
WINDOW = 30           # s a throw on its path may still hold a flow run back


def traces_start():
    atexit.register(traces_stop)
    for net, kind in ((NET, "c2c"), (PEER, "c2c"), (NET, "lan"),
                      (PEER, "lan")):
        show("cloonix cli %s trace %s &" % (net, kind))
        t = TraceTail(ti.CLOONIX, net, kind).start()
        if t.alive():
            TRACES.append(t)
        else:
            print("      (trace %s of %s not kept: %s)"
                  % (kind, net, " ".join(l for _, l in t.lines)[:200]
                     or "it ended at once"))


def traces_stop():
    for t in TRACES:
        t.stop()


def steps_of(word, since, until=None, most=12):
    """The lines of the traces naming word, for a report."""
    lines = merged(TRACES, word, since, until, most)
    if not lines:
        return "\n  the traces name no %s since %.0fs" % (word, since - T0)
    return ("\n  the traces name %s:\n    " % word) + "\n    ".join(lines)


def stamp(what):
    LOG.append((time.time() - T0, what))
    del LOG[:-2000]
    print("      [%4.0fs] %s" % (time.time() - T0, what))


# ------------------------------------------------------------------ flows

class Flow:
    """One iperf3 client run again and again inside a guest until the end,
    each run 10 s; the guest counts the runs that reported a receiver."""

    def __init__(self, label, node, target, path, watch, ports, extra="",
                 net=None, port=5201):
        self.label, self.node, self.net = label, node, net or NET
        self.target, self.extra, self.port = target, extra, port
        self.ports = ports    # (node, num, net) of the eths it crosses
        self.proto = "udp" if "-u" in extra else "tcp"
        self.path = path      # the throws that cut it: their stamp prefixes
        self.watch = watch    # its lan or c2c, in the trace lines
        self.runs = self.ok = None
        self.bad = []         # (start, end, why) of each failed run, T0 on
        self.last_ok = False
        self.proc = None

    def start(self, secs):
        script = ("end=$(( $(date +%%s) + %d )); n=0; ok=0; last=0; bad=; "
                  "while [ $(date +%%s) -lt $end ]; do n=$((n+1)); "
                  "t=$(date +%%s); r=%s; "
                  "o=$(timeout -s KILL 40 iperf3 -c %s -p %d -t 10 -f m %s $r "
                  "2>&1); rc=$?; "
                  "case $o in *receiver*) ok=$((ok+1)); last=1;; "
                  "*) last=0; w=rc$rc; "
                  "case $o in *busy*) w=busy;; *results*) w=results;; "
                  "*refused*) w=refused;; *'No route'*) w=noroute;; "
                  "*nreachable*) w=unreachable;; *'timed out'*) w=timedout;; "
                  "*reset*) w=reset;; *closed*) w=closed;; esac; "
                  "[ $rc -eq 137 ] && w=killed40s; "
                  "bad=$bad,$t-$(date +%%s)-$w;; esac; sleep 1; done; "
                  "echo STORM $n $ok $last; echo STORMBAD $bad"
                  % (secs, "" if self.proto == "udp" else
                     "; [ $((t / %d %% 2)) -eq 1 ] && r='-b 50M'" % TIDE,
                     self.target, self.port, self.extra))
        show('cloonix cli %s ssh %s "%s" &' % (self.net, self.node, script))
        self.proc = subprocess.Popen(ti.CLOONIX + ["cli", self.net, "ssh",
                                                   self.node, script],
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, text=True,
                                     stdin=subprocess.DEVNULL)
        return self

    def collect(self, timeout):
        try:
            out, _ = self.proc.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            raise Fail("flow %s: its ssh never came back" % self.label)
        for line in out.splitlines():
            w = line.split()
            if len(w) == 4 and w[0] == "STORM":
                self.runs, self.ok = int(w[1]), int(w[2])
                self.last_ok = w[3] == "1"
            elif w and w[0] == "STORMBAD":
                for run in "".join(w[1:]).split(","):
                    a, b, why = (run.split("-", 2) + ["", ""])[:3]
                    if a.isdigit() and b.isdigit():
                        self.bad.append((int(a) - T0, int(b) - T0, why))
        if self.runs is None:
            raise Fail("flow %s reported nothing:\n%s" % (self.label,
                                                          out[-800:]))

    def kill(self):
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
        ssh(self.node, "pkill -f '[i]perf3 -c'; true", net=self.net,
            check=False, quiet=True)


def flows_start(secs):
    FLOWS[:] = [
        Flow("A->B tcp lan", A, "10.8.8.2", ("unplug %s 0 " % B,), LAN,
             ((A, 0, NET), (B, 0, NET)), "-P 2").start(secs),
        Flow("C->D udp lan", C, "10.8.8.4",
             ("unplug %s 0 " % D, "a2b under the udp flow"), LAN,
             ((C, 0, NET), (D, 0, NET)), "-u -b 100M -l 1400").start(secs),
        Flow("A->B tcp vhost lan", A, "10.27.7.2",
             ("unplug %s 1 " % B, "cnf %s eth1 " % A, "cnf %s eth1 " % B),
             LANV, ((A, 1, NET), (B, 1, NET)), port=PORT2).start(secs),
        Flow("A->P tcp c2c", A, "10.8.8.9",
             ("unplug %s 0 " % C2C, "unplug %s 0 " % P,
              "c2c %s deleted" % C2C), C2C,
             ((A, 0, NET), (P, 0, PEER))).start(secs)]
    return FLOWS


def failed_runs(f):
    """The failed runs of a flow, counted by what iperf3 said, each against
    the throws on its path: the ones no throw explains are given by time,
    to be found in the syslog."""
    whys = {}
    for _, _, why in f.bad:
        whys[why] = whys.get(why, 0) + 1
    alone = [(s, e, why) for s, e, why in f.bad
             if not any(t <= e and t + WINDOW >= s and what.startswith(f.path)
                        for t, what in LOG)]
    loose = ["[%.0fs] %s %s" % (s, time.strftime("%H:%M:%S",
                                                   time.localtime(T0 + s)), why)
             for s, e, why in alone]
    told = "; ".join(loose[:12]) + ("; %d more" % (len(loose) - 12)
                                    if len(loose) > 12 else "")
    print("      flow %-22s %3d runs failed (%s), %d with no throw on its "
          "path%s" % (f.label, len(f.bad),
                      ", ".join("%s %d" % kv for kv in sorted(whys.items())),
                      len(loose), (": " + told) if loose else ""))
    for s, e, why in alone[:5]:
        lines = merged(TRACES, f.watch, T0 + s - 10, T0 + e, 8)
        print("        [%.0fs] %s, the traces of %s from 10 s before:%s"
              % (s, why, f.watch, " none" if not lines else ""))
        for line in lines:
            print("          %s" % line)


# ------------------------------------------------------------------ pieces

def itf(item, num):
    """The words that name an interface: eth<i> of a guest, A or B of the
    a2b, none for the one interface of the c2c, tap or nat."""
    if item == A2B:
        return ["AB"[num]]
    return [] if item in (C2C, TAP, NAT) else ["eth%d" % num]


def lan_add(item, num, lan, net=None):
    must(cli("plug", item, *(itf(item, num) + [lan]), net=net),
         " ".join(["plug", item] + itf(item, num) + [lan]))


def lan_del(item, num, lan, net=None):
    must(cli("unplug", item, *(itf(item, num) + [lan]), net=net),
         " ".join(["unplug", item] + itf(item, num) + [lan]))


def item_del(name, net=None, timeout=60):
    must(cli("del", name, net=net), "del %s" % name)
    wait_topo(name, False, net=net, timeout=timeout)
    DELETED.add(name)


def c2c_marks(t0):
    """When each side entered the udp traffic and its lan, by the traces."""
    out = []
    for t in TRACES:
        if t.kind != "c2c":
            continue
        hits = t.naming(C2C, t0, None, 500)
        at = []
        for what, key in (("udp", "udp traffic entered"), ("lan", " on lan ")):
            first = [s for s, l in hits if key in l]
            at.append("%s %s" % (what, "%.1fs" % (first[0] - t0) if first
                                 else "-"))
        out.append("%s %s" % (t.net, " ".join(at)))
    return " (%s)" % "; ".join(out) if out else ""


def c2c_build():
    t0 = time.time()
    must(cli("add", "c2c", C2C, PEER), "add c2c")
    end = time.time() + 90
    while time.time() < end:
        if in_topo(C2C) and in_topo(C2C, PEER) and c2c_peered(C2C, NET):
            break
        time.sleep(1)
    else:
        raise Fail("the c2c is not peered within 90s\n" + c2c_evidence(C2C)
                   + steps_of(C2C, t0))
    peered = time.time() - t0
    lan_add(C2C, 0, LAN)
    lan_add(C2C, 0, LANP, net=PEER)
    end = time.time() + 30
    while not ping(A, "10.8.8.9", 1, check=False):
        if time.time() > end:
            raise Fail("nothing crosses the c2c\n" + c2c_evidence(C2C)
                       + steps_of(C2C, t0))
        time.sleep(1)
    print("      c2c %s peered after %.1fs, crossed by a ping after %.1fs%s"
          % (C2C, peered, time.time() - t0, c2c_marks(t0)))


# the guest that pings across a cable, and what it pings, by (item, num)
ACROSS = {(B, 0): (A, "10.8.8.2"), (D, 0): (C, "10.8.8.4"),
          (B, 1): (A, "10.27.7.2"), (C2C, 0): (A, "10.8.8.9"),
          (P, 0): (A, "10.8.8.9")}


def back_after(item, num, since, limit=30):
    """How long the path through a cable put back takes to carry a ping:
    past limit it is broken, not slow. The plug is answered once the port is
    in the lan, so a first ping lost prints the steps since the unplug."""
    node, ip = ACROSS[(item, num)]
    t0 = time.time()
    while not ping(node, ip, 1, check=False):
        if time.time() - t0 > limit:
            raise Fail("%s does not reach %s %ds after %s %d was plugged back"
                       "%s%s" % (node, ip, limit, item, num,
                                 ("\n" + c2c_evidence(C2C))
                                 if ip == "10.8.8.9" else "",
                                 steps_of(item, since)))
        time.sleep(0.5)
    took = time.time() - t0
    print("      %s reaches %s %.1fs after the plug back%s"
          % (node, ip, took, steps_of(item, since) if took > 1 else ""))


def flow_ports():
    """(node, num, net) of every port a flow crosses."""
    return [(A, 0, NET), (B, 0, NET), (C, 0, NET), (D, 0, NET),
            (A, 1, NET), (B, 1, NET), (P, 0, PEER)]


# ------------------------------------------------------------------ throws

def throw_sniff_read():
    node, num, net = DICE.choice(flow_ports())
    filt = DICE.choice(("", "tcp", "udp", "icmp", "port", "arp"))
    crossing = [f for f in FLOWS if (node, num, net) in f.ports]
    if filt == "port":
        filt = "port %d" % (crossing[0].port if crossing else 5201)
    secs = DICE.randint(2, 6)
    stamp("sniff read %s %d '%s' for %ds" % (node, num, filt, secs))
    t0 = time.time() - T0
    s = Sniff(node, num, filt, net=net).start()
    time.sleep(secs)
    n = s.stop()
    t1 = time.time() - T0
    stamp("sniff read %s %d: %d delivered, %d missing" % (node, num, n, s.gaps))
    # the flows it must see: of this port, of this filter, no throw on their
    # path in the window; their failed runs are known at the end
    seen = [f for f in crossing if filt in ("", f.proto, "port %d" % f.port)
            and not any(t0 - WINDOW <= t <= t1 and what.startswith(f.path)
                        for t, what in LOG)]
    if seen:
        READS.append((t0, t1, "%s %d '%s'" % (node, num, filt), n, seen))


def reads_judged():
    """Each sniff of a port a flow crosses, with a filter of that flow, no
    throw on its path and no failed run of it in the sniff: some delivered.
    A capture that took nothing while its flow went through is the fault."""
    judged = 0
    said = []
    for t0, t1, what, n, flows in READS:
        running = [f for f in flows
                   if not any(s <= t1 and e + 2 >= t0 for s, e, _ in f.bad)]
        if not running:
            continue
        judged += 1
        if n == 0:
            said.append("[%.0fs] %s, %s running" % (
                t0, what, " and ".join(f.label for f in running)))
    if said:
        raise Fail("sniff read of a flowing port delivered nothing: %s"
                   % "; ".join(said))
    print("      sniff read: %d of a port and a filter of a flow running "
          "through it, each delivered" % judged)


def throw_sniff_unread():
    node, num, net = DICE.choice(flow_ports())
    secs = DICE.randint(3, 15)
    stamp("sniff unread %s %d for %ds" % (node, num, secs))
    show("cloonix cli %s sniff %s eth%d --bytes   (stdout never read)"
         % (net, node, num))
    p = subprocess.Popen(ti.CLOONIX + ["cli", net, "sniff", node, "eth%d" % num,
                                       "--bytes"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    time.sleep(secs)
    p.kill()
    p.wait()


def throw_cnf_eth():
    node = DICE.choice((A, B))
    stamp("cnf %s eth1 sniff=off: capture off, a sniff arms it again" % node)
    must(cli("cnf", node, "eth1", "sniff=off"), "cnf <n> eth1 sniff=off")
    time.sleep(1)
    s = Sniff(node, 1, "").start()
    time.sleep(2)
    s.stop()


def throw_unplug():
    item, num, lan, net = DICE.choice(((B, 0, LAN, NET), (D, 0, LAN, NET),
                                       (B, 1, LANV, NET), (C2C, 0, LAN, NET),
                                       (P, 0, LANP, PEER)))
    secs = DICE.randint(1, 4)
    stamp("unplug %s %d from %s for %ds" % (item, num, lan, secs))
    since = time.time()
    lan_del(item, num, lan, net=net)
    time.sleep(secs)
    lan_add(item, num, lan, net=net)
    back_after(item, num, since)


def throw_a2b():
    knob = DICE.choice(("A2B delay=50", "B2A delay=50",
                        "A2B loss=1000", "A2B rate=2000",
                        "B2A rate=2000"))
    secs = DICE.randint(4, 10)
    stamp("a2b under the udp flow: %s for %ds" % (knob, secs))
    must(cli("add", "a2b", A2B), "add a2b")
    wait_topo(A2B, True)
    lan_del(D, 0, LAN)
    lan_add(A2B, 0, LAN)
    lan_add(A2B, 1, LAND)
    lan_add(D, 0, LAND)
    must(cli("cnf", A2B, knob), "cnf <a2b>")
    time.sleep(secs)
    must(cli("cnf", A2B, knob.rsplit("=", 1)[0] + "=0"), "cnf 0")
    item_del(A2B)
    lan_del(D, 0, LAND)
    lan_add(D, 0, LAN)


def throw_bystander():
    COUNT[0] += 1
    n = COUNT[0]
    name, lan = "stX%d" % n, "stbl%d" % n
    stamp("bystander %s on %s and %s" % (name, LAN, lan))
    add_cnt(name, "ss", rootfs=CNT_ROOTFS)
    lan_add(name, 0, LAN)
    lan_add(name, 1, lan)
    wait_answer(name, timeout=180)
    address(name, 0, "10.8.8.%d/24" % (100 + n % 100))
    ping(name, "10.8.8.2", 3)
    BYSTANDERS.append((name, lan))
    if len(BYSTANDERS) > 3:
        throw_bystander_del()


def throw_bystander_del():
    if not BYSTANDERS:
        return throw_bystander()
    name, lan = BYSTANDERS.pop(DICE.randrange(len(BYSTANDERS)))
    stamp("bystander %s deleted" % name)
    item_del(name)


def throw_tap_nat():
    kind = DICE.choice(("tap", "nat"))
    name = TAP if kind == "tap" else NAT
    stamp("%s %s added on %s, deleted" % (kind, name, LAN))
    must(cli("add", kind, name), "add %s" % kind)
    wait_topo(name, True)
    lan_add(name, 0, LAN)
    time.sleep(DICE.randint(1, 3))
    item_del(name)


def throw_c2c_rebuild():
    stamp("c2c %s deleted and built again" % C2C)
    item_del(C2C)
    wait_topo(C2C, False, net=PEER)
    c2c_build()


def throw_kvm():
    if KVM_DONE[0] or not ti.in_bulk(KVM_ROOTFS, BASE["images"]):
        return throw_bystander()
    if time.time() - BASE["t_storm"] > SECS - BOOT:
        return throw_bystander()
    KVM_DONE[0] = True
    stamp("kvm %s booted on %s in the storm" % (KVM, LAN))
    must(cli("add", "kvm", KVM, "ram=1024", "cpu=1", "eth=1", KVM_ROOTFS),
         "add kvm")
    lan_add(KVM, 0, LAN)
    wait_answer(KVM, timeout=BOOT)
    address(KVM, 0, "10.8.8.200/24")
    ping(KVM, "10.8.8.2", 3)
    stamp("kvm %s answered and pinged, deleted" % KVM)
    item_del(KVM, timeout=90)


def throw_dumps():
    what = DICE.choice((("topo",), ("json",), ("commands",), ("pid",),
                        ("namespaces",),
                        ("lans",),
                        ("topo",), ("commands",)))
    net = DICE.choice((NET, NET, PEER))
    t = time.time()
    r = cli("dump", *what, net=net, timeout=10)
    if r.returncode:
        raise Fail("dump %s on %s in the storm: %s"
                   % (" ".join(what), net, (r.stderr + r.stdout).strip()))
    stamp("dump %s on %s in %.2fs" % (" ".join(what), net, time.time() - t))


# ------------------------------------------------------- the other hands

def together(*jobs):
    """The jobs at once, a thread each; the first fault of one raised."""
    faults = []

    def one(job):
        try:
            job()
        except Exception as err:
            faults.append(err)
    threads = [threading.Thread(target=one, args=(j,)) for j in jobs]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    if faults:
        raise faults[0]


class Hand(threading.Thread):
    """A hand of its own dice, items stH<k>n<i> and lans stH<k>l<i>."""

    def __init__(self, k):
        threading.Thread.__init__(self, daemon=True)
        self.k, self.dice = k, random.Random(SEED + 1000 * k)
        self.net = PEER if k % 3 == 0 else NET
        self.nb = self.rounds = 0
        self.made = {}        # items made, by kind
        self.took = {}        # seconds of each kind of answer
        self.last = []        # its last commands
        self.held = [0, 0]    # capturable ports of this round, of the last
        self.err = None

    def run(self):
        while not CALM.is_set():
            fn = self.dice.choices((self.burst, self.chain, self.items,
                                    self.cables, self.clients),
                                   (6, 3, 3, 2, 2))[0]
            try:
                fn()
            except Exception as err:
                self.err = Fail("hand %d of the storm, %s, on %s: %s\n  its last "
                                "commands:\n  %s" % (self.k, fn.__name__, self.net,
                                                     err, "\n  ".join(self.last)))
                CALM.set()
                return
            self.rounds += 1
            self.held = [0, self.held[0]]

    def new(self, what="n"):
        self.nb += 1
        return "stH%d%s%d" % (self.k, what, self.nb)

    def do(self, *args):
        self.last.append("cloonix cli %s %s" % (self.net, " ".join(args)))
        del self.last[:-12]
        return must(CLIENTS[0].run("cli", self.net, *args), " ".join(args))

    def ssh(self, node, cmd, check=True):
        r = CLIENTS[0].run("cli", self.net, "ssh", node, cmd)
        if check and r.returncode:
            raise Fail("%s: %s\n  -> %s" % (node, cmd,
                                            (r.stderr + r.stdout).strip()))
        return r.stdout

    def timed(self, what, *jobs):
        t = time.time()
        together(*jobs)
        self.took.setdefault(what, []).append(time.time() - t)

    def note(self, what):
        LOG.append((time.time() - T0, "hand %d: %s" % (self.k, what)))

    def up(self, names, lans, base):
        """Containers created at once, eth0 of names[i] on lans[i], at
        base.<i + 1>, answering."""
        self.held[0] += len(names)
        self.made["cnt"] = self.made.get("cnt", 0) + len(names)
        self.timed("%d cnt added at once" % len(names) if len(names) > 2 else
                   "cnt added",
                   *[lambda n=n: self.do("add", "cnt", n, "eth=1", CNT_ROOTFS)
                     for n in names])
        self.timed("cables", *[lambda n=n, l=l: self.do("plug", n, "eth0", l)
                               for n, l in zip(names, lans)])

        def ready(i, n):
            end, tries = time.time() + 180, []
            while True:
                t = time.time()
                r = CLIENTS[0].run("cli", self.net, "ssh", n,
                                   "ip addr add %s.%d/24 dev eth0 && "
                                   "ip link set dev eth0 up && echo up"
                                   % (base, i + 1))
                if "up" in r.stdout.split():
                    return
                said = (r.stdout + r.stderr).strip()
                tries.append("%.2f s, exit %d: %s" % (
                    time.time() - t, r.returncode, said[-200:] or "no word"))
                # the address is there: one of the tries ran to its end
                lost = "File exists" in said or "already assigned" in said
                if lost or time.time() > end:
                    why = CLIENTS[0].run("cli", self.net, "why", n)
                    raise Fail("%s %s, its answers:\n    %s\n  why %s:\n    %s"
                               % (n, "ran an ssh whose answer was lost" if lost
                                  else "never answered in 180 s",
                                  "\n    ".join(tries[-6:]), n,
                                  why.stdout.strip().replace("\n", "\n    ")))
                time.sleep(0.05)
        self.timed("up", *[lambda i=i, n=n: ready(i, n)
                           for i, n in enumerate(names)])

    def reach(self, node, ip):
        """A ping within 20 s: the machine has no cpu left to give."""
        end = time.time() + 20
        while True:
            out = self.ssh(node, "ping -c 2 -i 0.2 -W 2 %s" % ip, check=False)
            if " 0 received" not in out and "received" in out:
                return
            if time.time() > end:
                raise Fail("%s does not reach %s in 20 s:\n%s" % (node, ip, out))

    def flood(self, node, ip, secs):
        return subprocess.Popen(
            ti.CLOONIX + ["cli", self.net, "ssh", node,
                          "timeout %d ping -f -s 1400 %s > /dev/null 2>&1; true"
                          % (secs, ip)],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL)

    def gone(self, names):
        self.timed("deleted", *[lambda n=n: self.do("del", n) for n in names])
        end = time.time() + 60
        while True:
            topo = self.do("dump", "json")
            left = [n for n in names if '"%s"' % n in topo]
            if not left:
                break
            if time.time() > end:
                raise Fail("still in the topology 60 s after their del: %s"
                           % " ".join(left))
            time.sleep(0.1)
        DELETED.update(names)

    def burst(self):
        nb = self.dice.randint(2, BURST)
        names, lan = [self.new() for _ in range(nb)], self.new("l")
        self.note("a burst of %d cnt on %s" % (nb, lan))
        base = "10.%d.1" % (40 + self.k)
        self.up(names, [lan] * nb, base)
        together(*[lambda i=i: self.reach(names[i], "%s.%d"
                                          % (base, (i + 1) % nb + 1))
                   for i in range(nb)])
        self.do("cnf", names[0], "eth0", "sniff=on")
        floods = [self.flood(n, "%s.%d" % (base, (i + 1) % nb + 1), 4)
                  for i, n in enumerate(names)]
        self.do("unplug", names[-1], "eth0", lan)
        self.do("plug", names[-1], "eth0", lan)
        self.reach(names[-1], base + ".1")
        if self.dice.random() < 0.5:
            for p in floods:
                p.wait()
        self.gone(names)
        for p in floods:
            p.wait()

    def chain(self):
        a, b, m = self.new(), self.new(), self.new("m")
        la, lb = self.new("l"), self.new("l")
        self.note("a chain %s %s %s" % (a, m, b))
        base = "10.%d.2" % (40 + self.k)
        self.held[0] += 2
        self.made["a2b"] = self.made.get("a2b", 0) + 1
        together(lambda: self.up([a, b], [la, lb], base),
                 lambda: self.do("add", "a2b", m))
        self.do("plug", m, "A", la)
        self.do("plug", m, "B", lb)
        self.reach(a, base + ".2")
        floods = [self.flood(a, base + ".2", 3), self.flood(b, base + ".1", 3)]
        self.do("cnf", m, self.dice.choice(("A2B delay=20", "B2A loss=2000",
                                            "A2B rate=5000")))
        self.gone([m])
        self.gone([a, b])
        for p in floods:
            p.wait()

    def items(self):
        kinds = self.dice.sample(("nat", "tap", "a2b", "sat", "lte", "nr", "bt"),
                                 self.dice.randint(3, 5))
        names = [self.new("i") for _ in kinds]
        self.note("%s at once" % " ".join(kinds))
        self.held[0] += 10 * len(kinds)
        for kind in kinds:
            self.made[kind] = self.made.get(kind, 0) + 1
        self.timed("items added at once",
                   *[lambda k=k, n=n: self.do("add", k, n)
                     for k, n in zip(kinds, names)])
        lan = self.new("l")
        for kind, name in zip(kinds, names):
            self.do("cnf", name, "x=%d" % self.dice.randint(-300, 300),
                    "y=%d" % self.dice.randint(-300, 300))
            if kind in ("nat", "tap"):
                self.do("plug", name, lan)
        self.gone(names)

    def cables(self):
        a, b, lan = self.new(), self.new(), self.new("l")
        self.note("ten cables in a row on %s" % lan)
        base = "10.%d.3" % (40 + self.k)
        self.up([a, b], [lan, lan], base)
        for _ in range(10):
            self.do("unplug", a, "eth0", lan)
            self.do("plug", a, "eth0", lan)
        self.reach(a, base + ".2")
        self.gone([a, b])

    def clients(self):
        nb = self.dice.randint(8, 16)
        self.note("%d dumps at once" % nb)

        def ask(what):
            r = CLIENTS[0].run("cli", self.net, "dump", what, timeout=20)
            if r.returncode:
                raise Fail("dump %s: %s" % (what, (r.stderr + r.stdout).strip()))
        self.timed("dumps at once",
                   *[lambda w=self.dice.choice(("topo", "json", "commands", "pid",
                                                "lans")): ask(w)
                     for _ in range(nb)])


def cpu_ticks():
    """Those of all the cpus: busy, all, taken by the host for others."""
    with open("/proc/stat") as f:
        v = [int(x) for x in f.readline().split()[1:9]]
    return sum(v) - v[3] - v[4], sum(v), v[7]


def hands_told(ticks):
    """What the hands did, what each kind of answer took, the cpu."""
    made, took = {}, {}
    for h in HANDS:
        for kind, nb in h.made.items():
            made[kind] = made.get(kind, 0) + nb
        for what, secs in h.took.items():
            took.setdefault("cnt added at once" if "cnt added at" in what
                            else what, []).extend(secs)
    print("      %d hands beside the first: %d rounds, made and deleted: %s"
          % (len(HANDS), sum(h.rounds for h in HANDS),
             ", ".join("%d %s" % (n, k) for k, n in
                       sorted(made.items(), key=lambda kv: -kv[1]))))
    for what, secs in sorted(took.items()):
        secs.sort()
        print("      STORM %-22s %5d times, median %6.2f s, 99%% under %6.2f, "
              "worst %6.2f" % (what, len(secs), secs[len(secs) // 2],
                               secs[min(len(secs) - 1, len(secs) * 99 // 100)],
                               secs[-1]))
    busy, total, _ = (b - a for a, b in zip(ticks, cpu_ticks()))
    print("      STORM the %d cpus of this machine %d%% busy"
          % (CPUS, 100 * busy // max(total, 1)))


def throw_positions():
    item = DICE.choice((A, B, C, D) + tuple(n for n, _ in BYSTANDERS))
    stamp("cnf %s x= y=, cnf %s eth0 angle=" % (item, item))
    must(cli("cnf", item, "x=%d" % DICE.randint(-300, 300),
             "y=%d" % DICE.randint(-300, 300)), "cnf x= y=")
    must(cli("cnf", item, "eth0", "angle=%d" % DICE.randint(0, 359)),
         "cnf angle=")


THROWS = ((throw_sniff_read, 6), (throw_sniff_unread, 2), (throw_cnf_eth, 1),
          (throw_unplug, 5), (throw_a2b, 2), (throw_bystander, 4),
          (throw_bystander_del, 2), (throw_tap_nat, 2), (throw_c2c_rebuild, 1),
          (throw_kvm, 1), (throw_dumps, 3), (throw_positions, 2))


# ------------------------------------------------------------------ checks

def lans_in_ftopo(net=None):
    out = set()
    for e in ftopo(net).get("endp", []) or []:
        for lan in e.get("lans", []) or []:
            out.add(lan)
    return out


def check_lans(where, net=None):
    """Each lan of ftopo a bridge with ports. The hands make and delete lans
    between two answers: a fault is one seen on the same lan at 8 looks."""
    lasting = None
    for look in range(8):
        lans = lans_in_ftopo(net)
        made = lans_made(net)
        faults = {(l, "has no bridge") for l in lans if l not in made}
        faults |= {(l, "has no port") for l in lans
                   if l in made and not lan_ports(l, net)}
        lasting = faults if lasting is None else lasting & faults
        if not lasting:
            return
        time.sleep(0.5)
    raise Fail("%s: ftopo cables %s" % (where, ", ".join(
        "%s, it %s" % f for f in sorted(lasting))))


def check_health(where):
    dt = answers_in(10, where)
    held = sum(sum(h.held) for h in HANDS)
    now = rss_table()
    # the daemons are summed by kind: those of the items the hands hold too
    bound = RSS_BOUND_MB + 15 * held
    grown = [(d, BASE["rss"][d], now[d]) for d in DAEMONS
             if now[d] - BASE["rss"][d] > bound]
    if grown:
        raise Fail("%s: memory climbed past %d MB: %s"
                   % (where, bound, ", ".join("%s %.0f->%.0f" % g
                                              for g in grown)))
    snf = snf_count()
    # the throws add capturable ports of their own: two per bystander, two
    # for the a2b, one for a tap, a nat or the kvm, one while the c2c
    # restarts, those of the hands
    if snf > BASE["snf"] + 2 * len(BYSTANDERS) + 5 + held:
        raise Fail("%s: %d cloonix-snf for %d standing ports, %d "
                   "bystanders and %d ports of the hands"
                   % (where, snf, BASE["snf"], len(BYSTANDERS), held))
    check_lans(where)
    stamp("%s: dump commands %.2fs, %d snf, rss ok" % (where, dt, snf))


def check_left_behind():
    # a name deleted and built again in the storm (the c2c) is alive now:
    # its processes are not leftovers
    alive = topo_names(NET) | topo_names(PEER)
    gone = [n for n in DELETED if n not in alive]
    r = subprocess.run(["pgrep", "-af", "cloonix"], capture_output=True,
                       text=True)
    left = []
    for line in r.stdout.splitlines():
        if " %s" % NET not in line and " %s" % PEER not in line:
            continue
        for name in gone:
            if (" %s " % name) in line + " " or ("_%s_" % name) in line:
                left.append(line.strip())
    if left:
        raise Fail("processes of deleted objects:\n  " + "\n  ".join(left))
    stale = [l for l in lans_made() if l.startswith("st") and
             l not in (LAN, LANV)]
    if stale:
        raise Fail("lans left after the storm: %s" % stale)


# ------------------------------------------------------------------ steps

def t_setup():
    print("      seed %d, %ds of storm" % (SEED, SECS))
    traces_start()
    for net in (NET, PEER):
        must(cli("dump", "commands", net=net), "dump commands on %s" % net)
    BASE["images"] = must(cli("dump", "images"), "dump images").split()
    if not ti.in_bulk(FLOW_ROOTFS, BASE["images"]):
        raise Fail("%s is not in bulk: cd vm_create/cnt_kvm_demo && "
                   "./cnt_flow_trixie.sh" % FLOW_ROOTFS)
    if not ti.no_kvm("the kvm thrown into the storm") and \
            not ti.in_bulk(KVM_ROOTFS, BASE["images"]):
        print("      (no %s: the kvm throw is skipped)" % KVM_ROOTFS)
    for net in (NET, PEER):
        erase(net)
    for name in (A, B, C, D):
        add_cnt(name, "sv", rootfs=FLOW_ROOTFS)
    add_cnt(P, "s", net=PEER, rootfs=FLOW_ROOTFS)
    for name in (A, B, C, D):
        lan_add(name, 0, LAN)
    for name in (A, B):
        lan_add(name, 1, LANV)
    lan_add(P, 0, LANP, net=PEER)
    for i, name in enumerate((A, B, C, D)):
        wait_answer(name)
        address(name, 0, "10.8.8.%d/24" % (i + 1))
    for i, name in enumerate((A, B)):
        address(name, 1, "10.27.7.%d/24" % (i + 1))
        must(cli("cnf", name, "eth1", "sniff=on"), "cnf <n> eth1 sniff=on")
    wait_answer(P, PEER)
    address(P, 0, "10.8.8.9/24", net=PEER)
    for name in (B, D):
        iperf_server(name)
    ssh(B, "iperf3 -s -p %d -D >/dev/null 2>&1" % PORT2)
    # the c2c may be away for longer than a run is given
    iperf_server(P, net=PEER, idle=20)
    c2c_build()
    ping(A, "10.27.7.2", 3)
    ping(C, "10.8.8.4", 3)
    # every sniffed port carries one cloonix-snf of its own from the day
    # it is up: the standing topology is the reference, not the empty net
    time.sleep(3)
    BASE["rss"] = rss_table()
    BASE["snf"] = snf_count()
    print("      standing topology: %d cloonix-snf, one per capturable port"
          % BASE["snf"])
    BASE["tcp"] = {}
    for label, node, target, port in (("A->B lan", A, "10.8.8.2", 5201),
                                      ("A->B vhost lan", A, "10.27.7.2", PORT2),
                                      ("A->P c2c", A, "10.8.8.9", 5201)):
        snd, rcv, _ = iperf_run(node, target, secs=4, port=port)
        mbits("before the storm, %s" % label, snd, rcv)
        if rcv is None or rcv < 5:
            raise Fail("tcp %s before the storm: %s Mbit/s" % (label, rcv))
        BASE["tcp"][label] = rcv


def t_storm():
    BASE["t_storm"] = time.time()
    show("cloonix cli %s trace json_cli" % NET)
    trace = subprocess.Popen(ti.CLOONIX + ["cli", NET, "trace", "json_cli"],
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             text=True)
    seen = [0]

    def drain():
        for _ in trace.stdout:
            seen[0] += 1
    threading.Thread(target=drain, daemon=True).start()
    flows = flows_start(SECS + 20)
    time.sleep(12)
    end = BASE["t_storm"] + SECS
    throws = 0
    ticks = cpu_ticks()
    CLIENTS[:] = [Clients(ti.CLOONIX)]
    HANDS[:] = [Hand(k) for k in range(1, NB_HANDS + 1)]
    for h in HANDS:
        h.start()
    try:
        while time.time() < end and not CALM.is_set():
            fn = DICE.choices([f for f, _ in THROWS],
                              [w for _, w in THROWS])[0]
            fn()
            throws += 1
            if throws % 10 == 0:
                check_health("after %d throws" % throws)
        CALM.set()
        for h in HANDS:
            h.join(240)
            if h.is_alive():
                raise Fail("hand %d of the storm still at its last throw 4 "
                           "minutes after the end:\n  %s"
                           % (h.k, "\n  ".join(h.last)))
        for h in HANDS:
            if h.err:
                raise h.err
    except Exception:
        CALM.set()
        for h in HANDS:
            h.join(60)
        hands_told(ticks)
        for f in flows:
            f.kill()
        trace.kill()
        raise
    hands_told(ticks)
    stamp("%d throws, the dice are put down; the flows finish" % throws)
    for f in flows:
        f.collect(60)
    if trace.poll() is not None:
        raise Fail("the trace json_cli subscriber died in the storm")
    trace.kill()
    if seen[0] < throws:
        raise Fail("trace json_cli reported %d lines for %d throws"
                   % (seen[0], throws))
    print("      trace json_cli: %d lines, alive to the end" % seen[0])
    for t in TRACES:
        if not t.alive():
            raise Fail("the trace %s subscriber of %s died in the storm"
                       % (t.kind, t.net))
    c2c = [t for t in TRACES if t.kind == "c2c"]
    print("      trace c2c: %d created as master, %d restarted, %d destroys "
          "on the two nets, udp probes silent %d time(s), peer pings silent "
          "%d time(s)"
          % (sum(t.count("created, master") for t in c2c),
             sum(t.count("restarted as master") for t in c2c),
             sum(t.count(": destroy in") for t in c2c),
             sum(t.count("no udp probe answered") for t in c2c),
             sum(t.count("no ping of the peer") for t in c2c)))
    made = [n for t in TRACES if t.kind == "lan"
            for n in t.numbers(r"plug of \S+ \d+ made after (\d+) ms")]
    if made:
        print("      trace lan: %d plugs made, median %d ms, the "
              "slowest %d ms" % (len(made), sorted(made)[len(made) // 2],
                                 max(made)))
    for f in flows:
        print("      flow %-22s %3d runs, %3d got through, last %s"
              % (f.label, f.runs, f.ok, "ok" if f.last_ok else "FAILED"))
    for f in flows:
        if f.bad:
            failed_runs(f)
    reads_judged()
    for f in flows:
        if f.runs < 3 or f.ok * 2 < f.runs:
            raise Fail("flow %s: %d of %d runs got through" % (f.label, f.ok,
                                                                f.runs))


def tcp_again(label, node, target, port):
    """A tcp flow at half at least of what it did before the storm. One that
    is low is measured again, two times; low still on a machine whose host
    takes its cpus for others, that is said and not judged."""
    for _ in range(3):
        ticks = cpu_ticks()
        snd, rcv, _ = iperf_run(node, target, secs=4, port=port)
        _, total, taken = (b - a for a, b in zip(ticks, cpu_ticks()))
        mbits("after the storm, %s" % label, snd, rcv)
        if rcv is not None and rcv >= 0.5 * BASE["tcp"][label]:
            return
        print("      low, the host takes %d%% of the cpus of this machine"
              % (100 * taken // total))
        time.sleep(5)
    said = "tcp %s after the storm: %s Mbit/s, was %.1f" % (
        label, rcv, BASE["tcp"][label])
    if rcv is None or taken * 10 < total:
        raise Fail(said)
    print("      SKIP  %s: not judged, the host is short of cpus" % said)


def t_after():
    for name, _ in list(BYSTANDERS):
        item_del(name)
    del BYSTANDERS[:]
    for name in (A2B, TAP, NAT, KVM):
        if in_topo(name):
            item_del(name, timeout=90)
    time.sleep(5)
    if not c2c_peered(C2C, NET):
        raise Fail("the c2c is not peered after the storm\n" + c2c_evidence(C2C))
    for node, target, net in ((A, "10.8.8.2", NET), (C, "10.8.8.4", NET),
                              (A, "10.27.7.2", NET), (A, "10.8.8.9", NET),
                              (P, "10.8.8.1", PEER)):
        loss, rtt = ping_stats(node, target, 10, net=net)
        if loss:
            raise Fail("after the storm: %s -> %s %d%% loss" % (node, target,
                                                                 loss))
        print("      after the storm: %s -> %s rtt %.1f ms" % (node, target,
                                                                rtt))
    for label, node, target, port in (("A->B lan", A, "10.8.8.2", 5201),
                                      ("A->B vhost lan", A, "10.27.7.2", PORT2),
                                      ("A->P c2c", A, "10.8.8.9", 5201)):
        tcp_again(label, node, target, port)
    s = Sniff(A, 0, "icmp").start()
    ping(A, "10.8.8.2", 3)
    if s.stop() < 6:
        raise Fail("a fresh sniff after the storm counts nothing")
    s = Sniff(A, 1, "icmp").start()
    ping(A, "10.27.7.2", 3)
    if s.stop() < 6:
        raise Fail("a fresh sniff on the not sniffed port after the storm counts "
                   "nothing")
    time.sleep(3)
    snf = snf_count()
    if snf > BASE["snf"] + 3:
        raise Fail("%d cloonix-snf before the storm, %d after"
                   % (BASE["snf"], snf))
    check_lans("after the storm")
    check_lans("after the storm", net=PEER)
    if lans_in_ftopo() != {LAN, LANV}:
        raise Fail("lans of ftopo after the storm: %s" % sorted(lans_in_ftopo()))
    check_left_behind()
    rss_check(BASE["rss"], "the storm")


def t_end():
    item_del(C2C)
    wait_topo(C2C, False, net=PEER)
    for net in (NET, PEER):
        erase(net)
    DELETED.update((A, B, C, D, P))
    traces_stop()
    time.sleep(5)
    check_left_behind()


STEPS = (("setup", t_setup), ("storm", t_storm), ("after", t_after),
         ("end", t_end))


def main():
    print("teststorm: flows on a moving target, %s with peer %s" % (NET, PEER))
    failed = ti.checks_played(STEPS, "storm ", lambda: (
        ["seed %d; the last throws:" % SEED] +
        ["  [%4.0fs] %s" % (t, what) for t, what in LOG[-15:]]))
    if failed:
        traces_stop()
        ti.failures_said(failed, len(STEPS), "step(s)")
        sys.exit(1)
    print()
    print("THE FLOWS HELD ON A MOVING TARGET in %.0fs, seed %d"
          % (time.time() - T0, SEED))


if __name__ == "__main__":
    main()
