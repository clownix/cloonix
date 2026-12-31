#!/usr/bin/env python3
"""flowprof - the cpu every process and thread of this machine took while a
flow ran, to say what bounds it: a thread near a whole core is the bound,
or all the cpus of the machine together; neither, the bound is elsewhere, a
window, a queue, a guest or the wire, and the counters of the a2b, c2c, nat, snf and kvm on the path say
which.

    snap = flowprof.snap()
    ... the flow ...
    print(flowprof.text(snap))

A cloonix-kvm is named by its kvm, the vhost threads of the kernel by the kvm
they serve, a process by the name of its program. Standard library only.

    ./flowprof.py SECS      the cpu of this machine over SECS seconds
"""
import glob
import os
import sys
import time

HZ = os.sysconf("SC_CLK_TCK")
BOUND = 90.0
SHOWN = 10.0
# where the time of a thread that carries frames goes
STEPS = ("wait", "read", "work", "lock", "write")


def _name(cmd):
    """The name of a process: its program, a cloonix-kvm by its kvm."""
    if not cmd or not cmd[0]:
        return None
    prog = os.path.basename(cmd[0].decode(errors="replace"))
    if prog == "cloonix-kvm" and len(cmd) > 1:
        return "kvm " + cmd[1].decode(errors="replace")
    return prog


def _stat(path):
    """(ticks of user and system, comm) of a /proc stat file."""
    with open(path) as fd:
        st = fd.read()
    r = st.rindex(")")
    f = st[r + 2:].split()
    return int(f[11]) + int(f[12]), st[st.index("(") + 1:r]


def _cpu_line():
    """(total, idle, softirq, steal) ticks of all cpus, and their number."""
    nb, line = 0, None
    with open("/proc/stat") as fd:
        for ln in fd:
            if ln.startswith("cpu "):
                line = [int(v) for v in ln.split()[1:]]
            elif ln.startswith("cpu"):
                nb += 1
    if not line:
        return None
    return (sum(line[:8]), line[3] + line[4], line[6],
            line[7] if len(line) > 7 else 0, nb)


def snap():
    """The ticks of every thread now: {tid: (ticks, process, thread)}, the
    time, the counters of all cpus, those of the items of the nets."""
    threads, kvm_of = {}, {}
    try:
        pids = [p for p in os.listdir("/proc") if p.isdigit()]
    except OSError:
        return None
    for pid in pids:
        try:
            with open("/proc/%s/cmdline" % pid, "rb") as fd:
                cmd = fd.read().split(b"\0")
            tids = os.listdir("/proc/%s/task" % pid)
        except OSError:
            continue
        name = _name(cmd)
        if name and name.startswith("kvm "):
            kvm_of[pid] = name
        for tid in tids:
            try:
                ticks, comm = _stat("/proc/%s/task/%s/stat" % (pid, tid))
            except (OSError, ValueError, IndexError):
                continue
            threads[tid] = (ticks, name, comm)
    # the vhost threads of the kernel carry the pid of their kvm
    for tid, (ticks, name, comm) in list(threads.items()):
        if name is None and comm.startswith("vhost-"):
            owner = kvm_of.get(comm[len("vhost-"):])
            threads[tid] = (ticks, "vhost of " + owner[4:] if owner
                            else comm, comm)
    try:
        cpus = _cpu_line()
    except OSError:
        cpus = None
    return {"t": time.time(), "threads": threads, "cpus": cpus,
            "counts": counts(), "relays": relays(), "kvms": kvms()}


def busiest(before, after=None):
    """[(process, % of a core, [(thread, %)])] busiest first, and (busy %,
    softirq %, steal %, cpus) of the whole machine, between two snaps."""
    after = after or snap()
    if not before or not after:
        return [], None
    secs = max(after["t"] - before["t"], 0.01)
    procs = {}
    for tid, (ticks, name, comm) in after["threads"].items():
        old = before["threads"].get(tid)
        if not old or old[1] != name:
            continue
        pct = 100.0 * (ticks - old[0]) / (HZ * secs)
        if pct < 1:
            continue
        key = name or "[%s]" % comm
        p = procs.setdefault(key, [0.0, []])
        p[0] += pct
        p[1].append((comm, pct))
    out = sorted(((k, v[0], sorted(v[1], key=lambda x: -x[1]))
                  for k, v in procs.items()), key=lambda x: -x[1])
    whole = None
    if before.get("cpus") and after.get("cpus"):
        d = [n - o for o, n in zip(before["cpus"], after["cpus"])]
        idle, soft, steal = (100.0 * v / max(d[0], 1) for v in d[1:4])
        whole = (100.0 - idle, soft, steal, after["cpus"][4])
    return out, whole


def net_files(rest):
    """The files <rest> of the work directory of every net here: those of the
    bundle, and of the toys, whose root is a directory of the host."""
    toy = os.environ.get("TESTITALL_TOY")
    got = glob.glob("/var/lib/cloonix/*/" + rest)
    if toy:
        got += glob.glob("%s/*/rootfs/cloonix/cloonfs/var/lib/cloonix/*/%s"
                         % (toy, rest))
    return got


def counts():
    """The test points of the items of every net here (flow_stat.h), files
    their loop writes each second: {item: {thread: {counter: value}}}, those
    of no thread under "all"."""
    got = {}
    for path in net_files("*/*.stats"):
        net, kind, name = path.split("/")[-3:]
        try:
            with open(path) as fd:
                lines = [ln.split() for ln in fd]
            got["%s %s of %s" % (kind[:3], name[:-6], net)] = {
                w[0]: {w[i]: int(w[i + 1]) for i in range(1, len(w) - 1, 2)}
                for w in lines}
        except (OSError, ValueError, IndexError):
            continue
    return got


def _thread_text(who, c, secs):
    """What a thread did: its cpu, what a read and a write carry, the shares
    of its time by step, waits included."""
    line = "%s %.0f%%" % (who, c["cpu_ms"] / (10.0 * secs))
    if c["reads"]:
        line += ": %d reads of %.1f kB" % (c["reads"],
                                           c["bytes"] / c["reads"] / 1e3)
        if c["in"]:
            line += ", %.1f frames" % (c["in"] / c["reads"])
    if c["writes"]:
        line += ", %d writes" % c["writes"]
        if c["out"]:
            line += " of %.1f frames" % (c["out"] / c["writes"])
    for key in ("cut", "full"):
        if c[key]:
            line += ", %d %s" % (c[key], key)
    line += ", %d turns, %d empty, %d sleeps" % (c["turns"], c["empty"],
                                                 c["sleeps"])
    ns = max(sum(c[s + "_ns"] for s in STEPS), 1)
    return line + ", " + " ".join("%s %.0f%%" % (s, 100.0 * c[s + "_ns"] / ns)
                                  for s in STEPS if c[s + "_ns"] * 50 >= ns)


def paths_text(before, after, secs):
    """The items that carried frames between two counts, their busiest
    threads, then what moved among the counters of no thread."""
    parts = []
    for item, now in sorted(after.items()):
        old = before.get(item, {})
        d = {who: {k: v - old.get(who, {}).get(k, 0) for k, v in c.items()}
             for who, c in now.items()}
        rest = d.pop("all", {})
        busy = sorted(((c["cpu_ms"], who) for who, c in d.items()
                       if c["cpu_ms"] >= 50 * secs), reverse=True)[:4]
        if not busy:
            continue
        line = ["%s: %s" % (item, _thread_text(who, d[who], secs))
                if n == 0 else _thread_text(who, d[who], secs)
                for n, (_, who) in enumerate(busy)]
        for way in ("A2B", "B2A"):
            looks = rest.pop(way + "_looks", 0)
            waits = rest.pop(way + "_waits", 0)
            if looks:
                line.append("%s %.0f frames wait" % (way, waits / looks))
        line += ["%s %d" % kv for kv in rest.items() if kv[1] > 0]
        parts.append("; ".join(line))
    return " | ".join(parts)


def relays():
    """The test points of proxymous and doorways, the relays of ssh, scp, the
    cli and the web (relay_stat.h): {"proxymous of nemo": {way: {counter:
    value}}}, "loop" the whole process."""
    got = {}
    for path in net_files("log/doorways.relay") + \
            glob.glob("/dev/shm/cloonix_*/proxymous.relay"):
        who = path.split("/")[-1]
        net = path.split("/")[-2 if who == "proxymous.relay" else -3]
        net = net.replace("cloonix_", "", 1)
        try:
            with open(path) as fd:
                got["%s of %s" % (who[:-6], net)] = {
                    w[0]: {k: int(v) for k, v in zip(w[1::2], w[2::2])}
                    for w in (ln.split() for ln in fd)}
        except (OSError, ValueError, IndexError):
            continue
    return got


def relays_text(before, after):
    """What went by the relays: the size of a read and of a write, the ways
    that carried a MB, how long the side they write to was behind."""
    parts = []
    for who, now in sorted(after.items()):
        d = {way: {k: v - before.get(who, {}).get(way, {}).get(k, 0)
                   for k, v in c.items()} for way, c in now.items()}
        p = d.pop("loop")
        ways = ["%s %.0f MB, full %d times %d ms" % (
            way, c["bytes"] / 1e6, c["full"], c["full_ms"])
            for way, c in d.items() if c["bytes"] >= 1e6]
        if ways:
            parts.append("%s: cpu %d ms, a read of %.0f kB, a write of %.0f "
                         "kB, %d sleeps; %s" % (
                             who, p["cpu_ms"],
                             p["bytes"] / max(p["reads"], 1) / 1e3,
                             p["out"] / max(p["writes"], 1) / 1e3,
                             p["sleeps"], "; ".join(ways)))
    return " | ".join(parts)


def kvm_counts(path):
    """A file of counters: {who: {counter: value}}, a line for each."""
    with open(path) as fd:
        return {w[0]: {k: int(v) for k, v in zip(w[1::2], w[2::2])}
                for w in (ln.split() for ln in fd) if w}


def kvms():
    """The test points of the kvm of every net here (stats.c of cloonix-kvm,
    written each second): {kvm: {who: {counter: value}}}."""
    got = {}
    for path in net_files("sock/vm*_stats"):
        try:
            c = kvm_counts(path)
            got["%s of %s" % (*c.pop("kvm"), path.split("/")[-3])] = c
        except (OSError, ValueError, KeyError):
            continue
    return got


def _queue_text(who, c):
    """What a queue did: chains a turn, bytes a chain, interrupts a chain."""
    n, kb = c["chains"], (c["to_guest"] + c["from_guest"]) / 1e3
    line = "%s %.1f MB, %d chains of %.1f kB, %.1f a turn, %d kicks, %.2f " \
           "interrupts a chain" % (who, kb / 1e3, n, kb / n,
                                   n / max(c["turns"], 1), c["kicks"],
                                   c["irqs"] / n)
    if c["busy_us"]:
        line += ", %.0f us each" % (c["busy_us"] / n)
    return line + (", found full %d times" % c["full"] if c["full"] else "")


def kvms_text(before, after):
    """What moved in the kvm: the exits of their cpus a second, the time of
    one out of the guest, the queues that carried something, the pieces of
    their agent. The queues of an eth are in the kernel: nothing of them."""
    parts = []
    for kvm, now in sorted(after.items()):
        d = {who: {k: v - before.get(kvm, {}).get(who, {}).get(k, 0)
                   for k, v in c.items()} for who, c in now.items()}
        secs = max(d["all"]["at_ms"] / 1e3, 0.01)
        cpus = [c for who, c in d.items() if who.startswith("cpu")]
        exits = {k: sum(c[k] for c in cpus) for k in cpus[0]} if cpus else {}
        said = [_queue_text(who, c) for who, c in sorted(d.items())
                if "_q" in who and c["chains"] > 100 * secs]
        said += ["%s %d reads, %d sends, its socket full %d times, no buffer "
                 "%d" % (who, c["reads"], c["sends"], c["full"], c["no_room"])
                 for who, c in sorted(d.items()) if "reads" in c
                 and c["reads"] + c["sends"] > 100 * secs]
        nb = sum(exits.get(k, 0) for k in ("io", "mmio", "other"))
        if nb > 100 * secs:
            said.append("exits a second: %d io, %d mmio, %d signal, %.1f us "
                        "each" % (exits["io"] / secs, exits["mmio"] / secs,
                                  exits["intr"] / secs, exits["timed_us"]
                                  / max(exits["timed"], 1)))
        if said:
            parts.append("kvm %s: %s" % (kvm, "; ".join(said)))
    return " | ".join(parts)


def boots_text():
    """The steps of the start of each kvm, in ms from that of its program."""
    return "; ".join("kvm %s: %s" % (kvm, ", ".join(
        "%s %d" % (k[:-3], v) for k, v in c.get("boot", {}).items()))
        for kvm, c in sorted(kvms().items()))


def text(before, after=None):
    """One line: the bound if a thread was near a whole core, or all the cpus
    together, the processes of SHOWN% of a core or more, their busiest
    threads, how busy the machine, its softirq and steal; then the items on
    the path."""
    after = after or snap()
    procs, whole = busiest(before, after)
    if not procs and not whole:
        return ""
    parts, bound = [], []
    for name, pct, threads in procs:
        for comm, tp in threads:
            if tp >= BOUND:
                bound.append("%s %s %.0f%%" % (name, comm, tp))
        if pct < SHOWN:
            continue
        top = ", ".join("%s %.0f%%" % (c, p) for c, p in threads[:3]
                        if p >= SHOWN)
        parts.append("%s %.0f%%%s" % (name, pct, " [%s]" % top if top and
                                      len(threads) > 1 else ""))
    line = "; ".join(parts[:8]) or "nothing of %.0f%% of a core" % SHOWN
    if whole:
        line += "; busy %.0f%%, softirq %.0f%%, steal %.0f%% of %d cpus" \
                % whole
    if bound:
        line = "the bound, a thread near a whole core: %s | %s" \
               % (", ".join(bound[:3]), line)
    elif whole and whole[0] >= BOUND:
        line = "the bound, all the cpus of the machine | " + line
    else:
        line = "no thread near a whole core | " + line
    if not before:
        return line
    secs = max(after["t"] - before["t"], 0.01)
    for what, said in (
            ("counts", lambda b, a: paths_text(b, a, secs)),
            ("relays", relays_text), ("kvms", kvms_text)):
        # a counter not understood never fails the test that measures
        try:
            path = said(before[what], after[what])
        except (KeyError, TypeError, ValueError, IndexError) as err:
            path = "the %s not read: %r" % (what, err)
        line += " | " + path if path else ""
    return line


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 5.0
    s = snap()
    time.sleep(secs)
    print(text(s))
    return 0


if __name__ == "__main__":
    sys.exit(main())
