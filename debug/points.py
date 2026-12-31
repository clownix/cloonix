#!/usr/bin/env python3
"""points - the test points of the programs of every net here, bundle or toy:
what each did by name, how many times, the time it took, the longest
(points.h, flow_stat.h, relay_stat.h, stats.c of cloonix-kvm: files that a
program writes each second when something moved).

    ./points.py             since the start of each program
    ./points.py SECS        over SECS seconds

A run of tests, by steps.sh, DIR in /tmp:
    points.py --watch DIR             a look each second, along the run: an
                                      item takes its files with it when it goes
    points.py --table DIR SUITE       at its end: the table TEST POINTS, whole
                                      in /tmp/points_SUITE.txt; against the
                                      runs before, points_SUITE.hist of
                                      ~/.cache/cloonix: a mean DEARER, the
                                      memory of a program BIGGER, a file of
                                      the bundle GROWN
DIR/step is the step that plays, DIR/check_<net> its check on that net,
DIR/client the time each command took, a line each (testitall.py). An item
that lives less than two seconds may write nothing.
A time is of the loop of its program, or a wait: of a command (cmd, cli), of
what is born or ends (cnt, boot...), of a tick that comes late, of who writes
too fast (held). Standard library only.
"""
import glob
import json
import os
import shutil
import signal
import sys
import time

DIRS = "/dev/shm/cloonix_*/"
FILES = [DIRS + f for f in ("proxymous.points", "proxymous.relay",
                            "*/*.points", "*/*.stats", "*/*.relay",
                            "sock/vm*_stats")]
# what waits, beside what holds a loop
WAITS = ("cmd", "cli", "cli_ko", "cnt", "net", "boot", "held", "tick",
         "wait")
# what is no time: what a queue held, what was sent
SIZES = ("queue", "bytes")
SHOWN = 10
HIST_KEEP, HIST_MIN = 10, 3
# a mean is DEARER past TOL more than its usual, used ENOUGH times, and
# WORTH ms more in the run
TOL, ENOUGH, WORTH = 0.5, 20, 100
CACHE = os.path.expanduser("~/.cache/cloonix")
# that of the run whose test this is
DIR = os.environ.get("TESTITALL_POINTS")


def told(name, how, line):
    """In a file of DIR, for who looks; nothing without a DIR."""
    try:
        if DIR:
            with open("%s/%s" % (DIR, name), how) as fd:
                fd.write(line)
    except (OSError, ValueError):
        pass


def check(name, *nets):
    """The check of the step that plays on those nets."""
    for net in nets:
        told("check_" + net, "w", name)


def felt(net, a, t):
    """The time since t that the command a took, as its user felt it: add_cnt,
    dump_topo, cnf_ip, del_all."""
    more = a[1:2] if a[:1] in (["add"], ["dump"]) or a[1:2] == ["all"] else []
    if a[:1] == ["cnf"]:
        more = [x.split("=")[0] for x in a[1:] if "=" in x]
    told("client", "a", "%s %s %d\n" % (net, "_".join(a[:1] + more[:1]),
                                        (time.time() - t) * 1e6))


def usual(past, tol):
    """(median, band) of past values: the band 2.5 median deviations, tol at
    least, so that what is noisy gets a wide one."""
    s, n = sorted(past), len(past)
    med = s[n // 2] if n % 2 else (s[n // 2 - 1] + s[n // 2]) / 2
    dev = sorted(abs(v - med) for v in s)[n // 2]
    return med, (max(tol, 2.5 * dev / med) if med else 1.0)


def program(net, path):
    """The program that wrote a file: that of its name, or its directory; in
    a2b/, a2b sat lte nr bt, that of the process of the item."""
    where, name = path.split("/")[-2:]
    name = name.rsplit(".", 1)[0]
    if where in ("log", "sock") or where.startswith("cloonix_"):
        return "kvm" if name.endswith("_stats") else name
    for path in glob.glob("/proc/[0-9]*/cmdline") if where == "a2b" else ():
        try:
            with open(path, "rb") as fd:
                w = fd.read().decode().split("\0")
        except (OSError, ValueError):
            continue
        prog = os.path.basename(w[0])
        if name in w and net in w and prog.startswith("cloonix-"):
            return "nr" if w[1] == "nr" else prog.split("-")[1]
    return "air" if name == "air" else where.replace("nat_m", "nat")


def kvm_points(who, c):
    """{point: [nb, us, longest us]} of a line of the counters of a kvm."""
    if who == "boot":
        return {"boot:" + k[:-3]: [1, v * 1000, v * 1000]
                for k, v in c.items()}
    if "timed" in c:
        return {"exit:sampled": [c["timed"], c["timed_us"], 0]}
    if "chains" in c:
        return {"chain:" + who: [c["chains"], c["busy_us"], 0]}
    return {}


def read(path):
    """({point: [nb, us, longest us]}, the counters of the process)."""
    got, proc = {}, {}
    with open(path) as fd:
        for w in (line.split() for line in fd):
            if not w or w[0] in ("all", "kvm"):
                continue
            c = {k: int(v) for k, v in zip(w[1::2], w[2::2])}
            if path.endswith("_stats"):
                new = kvm_points(w[0], c)
            elif w[0] == "process":
                proc, new = c, {}
            elif path.endswith(".points"):
                new = {w[0]: [c["nb"], c["us"], c["max_us"]]}
            elif path.endswith(".stats"):
                new = {"thread:" + w[0].rstrip("0123456789"):
                       [c["in"] or c["reads"], c["cpu_ms"] * 1000, 0]}
            elif c.get("full"):
                new = {"held:" + w[0]: [c["full"], c["full_ms"] * 1000, 0]}
            else:
                new = {}
            for k, v in new.items():
                old = got.get(k, [0, 0, 0])
                got[k] = [old[0] + v[0], old[1] + v[1], max(old[2], v[2])]
    return got, proc


def said(path):
    try:
        with open(path) as fd:
            return fd.read().strip()
    except OSError:
        return ""


class Run:
    """What the looks add up to: the points {"program point": [nb, us, the
    longest, its step]}, the programs {name: [how many, cpu ms, kB at most]}."""

    def __init__(self, base=False):
        self.points, self.progs = {}, {}
        self.seen, self.client, self.label = {}, 0, {}
        self.t0 = time.time()
        if base:
            self.look()
            self.points, self.progs = {}, {}

    def step(self, where, net):
        """The step of the look before: a program writes a second late."""
        now = said(where + "/step")
        playing = said("%s/check_%s" % (where, net))
        if playing and playing not in now:
            now += ", " + playing
        before, self.label[net] = self.label.get(net, now), now
        return before

    def add(self, key, nb, us, longest, step):
        p = self.points.setdefault(key, [0, 0, 0, ""])
        p[0] += nb
        p[1] += us
        if longest > p[2]:
            p[2:] = [longest, step]

    def look(self, where=""):
        steps = {}
        paths = [p for f in FILES for p in glob.glob(f)]
        self.seen = {p: v for p, v in self.seen.items() if p in paths}
        for path in paths:
            net = path.split("/")[3][len("cloonix_"):]
            if net not in steps:
                steps[net] = self.step(where, net)
            try:
                st = os.stat(path)
                old = self.seen.get(path)
                if old and old[0] == (st.st_ino, st.st_mtime_ns):
                    continue
                now, proc = read(path)
            except (OSError, ValueError, KeyError):
                continue
            # another program took the name of the one before
            if old and (old[0][0] != st.st_ino or
                        any(now.get(k, [0])[0] < v[0]
                            for k, v in old[1].items())):
                old = None
            prog = old[3] if old else program(net, path)
            was, cpu = (old[1], old[2]) if old else ({}, 0)
            self.seen[path] = ((st.st_ino, st.st_mtime_ns), now,
                               proc.get("cpu_ms", 0), prog)
            for k, v in now.items():
                o = was.get(k, [0, 0, 0])
                if v[0] > o[0]:
                    self.add(prog + " " + k, v[0] - o[0], v[1] - o[1],
                             v[2] if v[2] > o[2] else 0, steps[net])
            p = self.progs.setdefault(prog, [0, 0, 0])
            p[0] += not old and path.endswith(("points", "_stats"))
            p[1] += proc.get("cpu_ms", 0) - cpu
            p[2] = max(p[2], proc.get("rss_kb", 0))
        if where:
            self.commands(where)

    def commands(self, where):
        """The commands given since the last look: net, name, us."""
        try:
            with open(where + "/client") as fd:
                fd.seek(self.client)
                for line in fd.read().rpartition("\n")[0].splitlines():
                    self.client += len(line) + 1
                    net, name, us = line.split()
                    self.add("client cmd:" + name, 1, int(us), int(us),
                             self.label.get(net, ""))
        except (OSError, ValueError):
            pass


def now():
    """The points of every program that runs, since its start."""
    run = Run()
    run.look()
    return run.points


def watch(where):
    """A look each second until a SIGTERM, what was seen then in
    DIR/seen.json; or the end of who started it, DIR erased."""
    over = []
    signal.signal(signal.SIGTERM, lambda *a: over.append(1))
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    parent, run = os.getppid(), Run()
    with open(where + "/pid", "w") as fd:
        fd.write(str(os.getpid()))
    while not over and os.getppid() == parent:
        time.sleep(1)
        try:
            run.look(where)
        except Exception as err:
            # told with the table, the looks go on
            print("a look failed: %r" % err, file=sys.stderr, flush=True)
    if not over:
        shutil.rmtree(where, ignore_errors=True)
        return
    with open(where + "/seen.new", "w") as fd:
        json.dump([run.points, run.progs, time.time() - run.t0], fd)
    os.rename(where + "/seen.new", where + "/seen.json")


def span(us):
    """A time in its unit, three figures."""
    for unit, one in (("s", 1e6), ("ms", 1e3), ("us", 1)):
        if us >= one:
            break
    v = us / one
    return "%.*f %s" % (0 if v >= 100 else 1 if v >= 10 else 2, v, unit)


def row(point, p):
    line = "  %-40s %8d x %8s = %8s" % (point[:40], p[0],
                                        span(p[1] / max(p[0], 1)),
                                        span(p[1]))
    return line + (", longest %s%s" % (span(p[2]), " in " + p[3] if p[3]
                                       else "") if p[2] else "")


def table(run, shown=None):
    """The programs, the one that took the most cpu first, and the dearest
    points of each; shown: that many, those of a hundredth of the first."""
    out = []
    progs = dict(run.progs, client=[0, 0, 0])
    for prog, (nb, cpu, kb) in sorted(progs.items(), key=lambda x: -x[1][1]):
        mine = sorted(((k.split(" ", 1)[1], p) for k, p in run.points.items()
                       if k.startswith(prog + " ")), key=lambda x: -x[1][1])
        held = sorted((-p[2], k.split(":")[1]) for k, p in mine
                      if k.startswith("queue:"))
        sent = [(k.split(":")[1], p) for k, p in mine
                if k.startswith("bytes:")]
        mine = [m for m in mine if m[0].split(":")[0] not in SIZES]
        if not mine:
            continue
        out.append("%s: " % prog + (
            "%d started, cpu %s, %.1f MB at most" % (nb, span(cpu * 1000),
                                                     kb / 1e3)
            if kb else "%d started" % nb if nb else
            "each command as its user waits for it"))
        out += [row(*m) for m in mine[:shown]
                if not shown or m[1][1] * 100 >= mine[0][1][1]]
        if held:
            out.append("  the most that waited in a queue: " + ", ".join(
                "%s %d" % (k, -v) for v, k in held[:shown]))
        if sent:
            out.append("  bytes: " + ", ".join(
                "%s %d x %d" % (k, p[0], p[1] / p[0]) for k, p in
                sent[:shown]))
    return out


def longest(run):
    """The longest of all: what held a loop, and all it serves behind, then
    what was waited for."""
    out = []
    for what, waits in (("the longest that held a loop", False),
                        ("the longest waits", True)):
        got = []
        for k, p in run.points.items():
            kind = k.split(" ", 1)[1].split(":")[0]
            if p[2] and kind not in SIZES and (kind in WAITS) == waits:
                got.append((p[2], k, p[3]))
        out += [what] + ["  %9s  %s%s" % (span(us), k, " in " + step if step
                                          else "")
                         for us, k, step in sorted(got, reverse=True)[:SHOWN]]
    return out


def memory():
    """{program: [kB now, kB at most of one, how many]} of the programs of
    cloonix that run."""
    got = {}
    for path in glob.glob("/proc/[0-9]*/status"):
        try:
            with open(path[:-6] + "cmdline", "rb") as fd:
                name = os.path.basename(fd.read().split(b"\0")[0].decode())
            with open(path) as fd:
                kb = {w[0]: int(w[1]) for w in (ln.split() for ln in fd)
                      if w[0] in ("VmRSS:", "VmHWM:")}
        except (OSError, ValueError):
            continue
        if name.startswith("cloonix-") and kb:
            p = got.setdefault(name[8:], [0, 0, 0])
            p[0] += kb["VmRSS:"]
            p[1] = max(p[1], kb["VmHWM:"])
            p[2] += 1
    return got


def bundle():
    """{file: bytes} of the cloonfs under test."""
    toy, got = os.environ.get("TESTITALL_TOY"), {}
    root = "/usr/libexec/cloonix/cloonfs"
    if toy:
        root = "%s/nemo/rootfs/cloonix/cloonfs" % toy
    for where, dirs, files in os.walk(root):
        if where == root:
            dirs[:] = [d for d in dirs if d != "var"]
        for f in files:
            path = os.path.join(where, f)
            if not os.path.islink(path):
                got[path[len(root) + 1:]] = os.lstat(path).st_size
    return got


def against(now, runs):
    """What grew beside the runs before. The means of a slow machine are all
    longer: their usual is taken so much longer."""
    lines, rates = [], []
    past = {k: [r["mean"][k] for r in runs if k in r["mean"]]
            for k in now["mean"]}
    past = {k: usual(v, TOL) for k, v in past.items() if len(v) >= HIST_MIN}
    rates = sorted(now["mean"][k] / med for k, (med, _) in past.items() if med)
    slow = max(1.0, rates[len(rates) // 2]) if rates else 1.0
    dear = []
    for k, (med, band) in past.items():
        nb, us, most, step = now["points"][k]
        more = now["mean"][k] - med * slow
        if more > med * slow * band and more * nb >= WORTH * 1000:
            dear.append((more * nb, "  DEARER %s: %s against %s, %d times%s" % (
                k, span(now["mean"][k]), span(med * slow), nb,
                ", longest %s in %s" % (span(most), step) if step else "")))
    lines += [line for _, line in sorted(dear, reverse=True)[:SHOWN]]
    for k, kb in now["kb"].items():
        were = [r["kb"][k] for r in runs if k in r["kb"]]
        if len(were) >= HIST_MIN:
            med, band = usual(were, 0.25)
            if kb > med * (1 + band) and kb > med + 2000:
                lines.append("  BIGGER %s: %.1f MB at the end against %.1f"
                             % (k, kb / 1e3, med / 1e3))
    were = runs[-1].get("files", {}) if runs else {}
    for f, size in now["files"].items():
        old = were.get(f, size)
        if size > old * 1.1 and size > old + 20000:
            lines.append("  GROWN %s: %d kB, %d kB the run before"
                         % (f, size / 1e3, old / 1e3))
    return lines, slow


def history(suite, now):
    """The lines of against(), and now added to the history of the suite."""
    path, runs = "%s/points_%s.hist" % (CACHE, suite), []
    if os.path.exists("/dev/shm/cloonix_count"):
        return ["a bundle that counts its lines: compared with nothing"]
    try:
        with open(path) as fd:
            runs = [json.loads(line) for line in fd][-HIST_KEEP:]
    except (OSError, ValueError):
        pass
    lines, slow = against(now, runs)
    if len(runs) < HIST_MIN:
        lines.append("  %d run(s) in %s, the means compared from %d"
                     % (len(runs), path, HIST_MIN))
    elif not lines:
        lines = ["  nothing dearer, bigger nor grown beside the last %d runs"
                 % len(runs)]
    if slow > 1.2:
        lines.append("  the whole machine %.1f times slower than usual" % slow)
    for r in runs:
        r.pop("files", None)
    try:
        os.makedirs(CACHE, exist_ok=True)
        with open(path + ".new", "w") as fd:
            for r in runs[1 - HIST_KEEP:] + [
                    {k: v for k, v in now.items() if k != "points"}]:
                fd.write(json.dumps(r) + "\n")
        os.rename(path + ".new", path)
    except OSError as err:
        lines.append("  the history not written: %s" % err)
    return lines


def end_watch(where):
    """The watcher told to end, what it saw as a Run, None with the reason
    said when it ended before."""
    try:
        with open(where + "/pid") as fd:
            os.kill(int(fd.read()), signal.SIGTERM)
        for _ in range(100):
            if os.path.exists(where + "/seen.json"):
                break
            time.sleep(0.1)
        run = Run()
        with open(where + "/seen.json") as fd:
            run.points, run.progs, run.secs = json.load(fd)
        return run
    except (OSError, ValueError) as err:
        print("no test points: %s; %s" % (err, said(where + "/err")[-300:]))
        return None


def report(where, suite):
    run = end_watch(where)
    if not run:
        return
    mem, files = memory(), bundle()
    now = {"date": time.strftime("%Y-%m-%d %H:%M"), "points": run.points,
           # without its longest: one stall of the machine is no usual
           "mean": {k: round((p[1] - p[2]) / (p[0] - 1), 1)
                    for k, p in run.points.items()
                    if p[0] >= ENOUGH and p[1] > p[2] and
                    k.split(" ", 1)[1].split(":")[0] not in SIZES},
           "kb": {k: v[0] for k, v in mem.items()}, "files": files}
    line = "=" * 58
    head = ["", line, "TEST POINTS of %d minutes: what each program did, the "
            "dearest first" % (run.secs / 60), line]
    wrong = said(where + "/err").splitlines()
    head += ["WARNING %d looks: %s" % (len(wrong), wrong[-1])] if wrong else []
    tail = longest(run) + ["the memory at the end, and the most of one"]
    tail += ["  %-22s %7.1f MB in %d, %.1f MB" % (k, v[0] / 1e3, v[2],
                                                  v[1] / 1e3)
             for k, v in sorted(mem.items(), key=lambda x: -x[1][0])]
    sizes = sorted(files.items(), key=lambda x: -x[1])
    tail += ["the files of the bundle: %d, %.1f MB" % (
        len(files), sum(files.values()) / 1e6)]
    big = ["  %-50s %8d kB" % (f, n / 1e3) for f, n in sizes]
    end = ["beside the runs before"] + history(suite, now)
    path = "/tmp/points_%s.txt" % suite
    print("\n".join(head + table(run, SHOWN) + tail + end +
                    ["all of them, and each file: " + path]))
    try:
        with open(path, "w") as fd:
            fd.write("\n".join(head[1:] + table(run) + tail + big + end) +
                     "\n")
    except OSError as err:
        print("(not written to %s: %s)" % (path, err))


def main():
    if len(sys.argv) > 2 and sys.argv[1] == "--watch":
        watch(sys.argv[2])
        return 0
    if len(sys.argv) > 3 and sys.argv[1] == "--table":
        report(sys.argv[2], sys.argv[3])
        shutil.rmtree(sys.argv[2], ignore_errors=True)
        return 0
    try:
        secs = float(sys.argv[1]) if len(sys.argv) > 1 else 0
    except ValueError:
        print(__doc__)
        return 1
    run = Run(base=secs > 0)
    time.sleep(secs)
    run.look()
    print("\n".join(table(run, SHOWN) + longest(run)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
