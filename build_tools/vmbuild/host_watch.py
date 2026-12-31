#!/usr/bin/env python3
"""host_watch - the host of a bake, seen every 2 s while its kvm run.

A kvm whose loops did not beat cannot tell why from inside: its vcpus not
run by the host, while not runnable there, count no steal. The host can:
its pressure (PSI), its cpu, its compaction and swap, and the threads of
each kvm, their wait for a cpu (run delay), those blocked in the kernel
(state D, its disk workers among them) and those runnable. When the disks
are what presses, each that works: read and written, discarded, its flushes,
its queue, the time it was busy, and the names of the threads in D. One line when
something presses, one a minute else, UTC as the syslog of the kvm, so
that a stall there finds its moment here.

    ./host_watch.py <log> <net>/<kvm>...    until killed
    ./host_watch.py --summary <log>         the pressed moments, the worst
    ./host_watch.py --during <log> <dir>    each LOW flow of the kvm whose
                                            files are in dir: the host
                                            during the step it came from
"""
import datetime
import glob
import os
import re
import signal
import sys
import time

PERIOD = 2
QUIET_LINE = 60
# a moment presses above these, over the 2 s
PSI_LIMITS = {"cpu some": 20, "mem some": 5, "mem full": 1, "io full": 10}
WAIT_MS = 200
# pages of 4 KB swapped in or out: 1 MB
SWAP_PAGES = 256


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def cpu_ticks():
    v = [int(x) for x in read("/proc/stat").split("\n")[0].split()[1:9]]
    return v + [0] * (8 - len(v))


def psi_totals():
    got = {}
    for res, key in (("cpu", "cpu"), ("memory", "mem"), ("io", "io")):
        for line in read("/proc/pressure/" + res).split("\n"):
            w = line.split()
            if w and w[-1].startswith("total="):
                got["%s %s" % (key, w[0])] = int(w[-1][6:])
    return got


def vmstat():
    got = {"compact": 0, "alloc": 0, "swapin": 0, "swapout": 0, "majflt": 0}
    for line in read("/proc/vmstat").split("\n"):
        w = line.split()
        if len(w) != 2:
            continue
        if w[0] == "compact_stall":
            got["compact"] = int(w[1])
        elif w[0].startswith("allocstall"):
            got["alloc"] += int(w[1])
        elif w[0] == "pswpin":
            got["swapin"] = int(w[1])
        elif w[0] == "pswpout":
            got["swapout"] = int(w[1])
        elif w[0] == "pgmajfault":
            got["majflt"] = int(w[1])
    return got


def meminfo():
    got = {}
    for line in read("/proc/meminfo").split("\n"):
        w = line.split()
        if len(w) >= 2 and w[0] in ("MemFree:", "MemAvailable:",
                                    "Dirty:", "Writeback:"):
            got[w[0][:-1]] = int(w[1]) // 1024
    return got


def disks():
    got = {}
    for line in read("/proc/diskstats").split("\n"):
        w = line.split()
        if len(w) < 14 or not os.path.exists("/sys/block/" + w[2]) or \
                re.match("loop|ram|zram|dm-|sr", w[2]):
            continue
        v = [int(x) for x in w[3:]] + [0] * 17
        # MB read, written, discarded, flushes, the queue, ms busy
        got[w[2]] = (v[2] / 2048, v[6] / 2048, v[13] / 2048, v[15], v[8], v[9])
    return got


def disks_text(new, old, span):
    said = []
    for name, n in sorted(new.items()):
        o = old.get(name, n)
        if n[4] or n[5] != o[5]:
            said.append("%s read %.0f written %.0f discarded %.0f MB, %d "
                        "flushes, queue %d, busy %.0f%%" % (
                            name, n[0] - o[0], n[1] - o[1], n[2] - o[2],
                            n[3] - o[3], n[4],
                            min(100, (n[5] - o[5]) / span / 10)))
    return " | disk " + " ; ".join(said) if said else " | disk none at work"


def kvm_pid(net, name):
    want = re.compile(rb"[^\0]*cloonix-kvm\0%s\0net=[^\0]*_%s\0"
                      % (name.encode(), net.encode()))
    for d in glob.glob("/proc/[0-9]*"):
        try:
            with open(d + "/cmdline", "rb") as f:
                cmd = f.read()
        except OSError:
            continue
        if want.match(cmd):
            return int(d[6:])
    return 0


def threads(pid):
    """the run delay of each of its threads in ns, those in D, how many in R"""
    wait, nd, nr = {}, [], 0
    for t in glob.glob("/proc/%d/task/[0-9]*" % pid):
        st = read(t + "/stat")
        sch = read(t + "/schedstat").split()
        if not st:
            continue
        state = st[st.rfind(")") + 2:st.rfind(")") + 3]
        if state == "D":
            nd.append(st[st.find("(") + 1:st.rfind(")")])
        nr += (state == "R")
        if len(sch) >= 2:
            wait[t] = int(sch[1])
    return wait, nd, nr


def watch(log, where):
    nets = {w.partition("/")[2]: w.partition("/")[0] for w in where}
    names = list(nets)
    out = open(log, "a", buffering=1)
    if not os.path.exists("/proc/pressure/cpu"):
        out.write("# no /proc/pressure on this host: psi=0 on its kernel line?\n")
    out.write("# %s, every %d s, %d cpus: %s\n" %
              (time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), PERIOD,
               os.cpu_count(), " ".join(names)))
    pids = {n: 0 for n in names}
    waits = {}
    last_cpu, last_psi, last_vm = cpu_ticks(), psi_totals(), vmstat()
    last_disk = disks()
    last_t, last_line, last_look = time.time(), 0, 0
    while True:
        time.sleep(PERIOD)
        now = time.time()
        span = max(now - last_t, 0.001)
        cpu, psi, vm = cpu_ticks(), psi_totals(), vmstat()
        dc = [a - b for a, b in zip(cpu, last_cpu)]
        tot = max(sum(dc), 1)
        pct = lambda i: 100 * dc[i] // tot
        dp = {k: 100 * (psi[k] - last_psi.get(k, psi[k])) / 1e6 / span
              for k in psi}
        dv = {k: vm[k] - last_vm[k] for k in vm}
        press = [k.replace(" ", "_") for k, lim in PSI_LIMITS.items()
                 if dp.get(k, 0) >= lim]
        press += [k for k in ("compact", "alloc") if dv[k] > 0]
        press += [k for k in ("swapin", "swapout") if dv[k] >= SWAP_PAGES]
        if now - last_look >= QUIET_LINE or not all(pids.values()):
            pids = {n: (pids[n] if pids[n] and os.path.exists(
                    "/proc/%d" % pids[n]) else kvm_pid(nets[n], n)) for n in names}
            last_look = now
        disk, held, guests = disks(), [], []
        for n in names:
            if not pids[n]:
                guests.append("%s -" % n)
                continue
            # a thread born in the 2 s waited in them only, one gone is out
            wait, nd, nr = threads(pids[n])
            pid, old = waits.get(n, (0, {}))
            if pid != pids[n]:
                old = wait
            dw = sum(w - old.get(t, 0) for t, w in wait.items()) // 1000000
            waits[n] = (pids[n], wait)
            if dw >= WAIT_MS:
                press.append(n)
            guests.append("%s wait %d ms D %d R %d" % (n, dw, len(nd), nr))
            held += ["%s %s" % (n, t) for t in nd]
        if press or now - last_line >= QUIET_LINE:
            m = meminfo()
            io = ""
            if "io_full" in press:
                io = disks_text(disk, last_disk, span)
                if held:
                    io += " | in D: " + ", ".join(held[:8])
            out.write("%s %s cpu us %d sy %d si %d io %d id %d st %d | psi "
                      "cpu %.0f mem %.0f/%.0f io %.0f/%.0f | compact %d "
                      "alloc %d swap %d/%d majflt %d | free %d avail %d dirty %d wb %d "
                      "MB | %s%s%s\n" % (
                          time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now)),
                          "PRESSED" if press else "quiet",
                          pct(0) + pct(1), pct(2), pct(5) + pct(6), pct(4),
                          pct(3), pct(7), dp.get("cpu some", 0),
                          dp.get("mem some", 0), dp.get("mem full", 0),
                          dp.get("io some", 0), dp.get("io full", 0),
                          dv["compact"], dv["alloc"], dv["swapin"],
                          dv["swapout"], dv["majflt"], m.get("MemFree", 0),
                          m.get("MemAvailable", 0),
                          m.get("Dirty", 0), m.get("Writeback", 0),
                          " | ".join(guests), io,
                          (" | by " + " ".join(press)) if press else ""))
            last_line = now
        last_cpu, last_psi, last_vm, last_t = cpu, psi, vm, now
        last_disk = disk


def summary(log):
    if not os.path.exists(log):
        print("host: not watched")
        return
    lines = [l for l in read(log).split("\n") if " PRESSED " in l]
    if not lines:
        print("host: never pressed")
        return
    by = {}
    for l in lines:
        for k in l.split(" | by ")[-1].split():
            by[k] = by.get(k, 0) + 1
    print("host: pressed in %d moment(s) of %d s, first %s, last %s, by %s" %
          (len(lines), PERIOD, lines[0][:20], lines[-1][:20],
           ", ".join("%s %d" % kv for kv in sorted(by.items()))))


def utc(text):
    try:
        return datetime.datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError:
        return None


def during(log, kdir):
    """A LOW comes from a step of testbigflows: the console names it under
    its MAX, the marks of kerr1_outputs.log its start and the next mark its
    end; the pressed moments of the host in between say whether the host
    took the cpu of the kvm then. None pressed puts the cause in the kvm."""
    lows = []
    for line in read(kdir + "/home/user/results_outputs.log").split("\n"):
        w = line.split(" against ")[0].split()
        if len(w) > 2 and w[0] == "LOW" and " ".join(w[1:-1]) not in lows:
            lows.append(" ".join(w[1:-1]))
    if not lows:
        return
    step, of = None, {}
    for path in glob.glob(kdir + "/tmp/*_console.txt"):
        for line in read(path).split("\n"):
            if line.startswith("[") and "s] " in line:
                step = line.split("s] ", 1)[1].strip()
            else:
                m = re.match(r"\s*MAX (.*?)\s+\d+\.\d ", line)
                if m:
                    of.setdefault(" ".join(m.group(1).split()), step)
    marks = []
    for line in read(kdir + "/home/user/kerr1_outputs.log").split("\n"):
        if " KERR-MARK: CLOONIX-PHASE " in line:
            t = utc(line.split()[0])
            if t:
                marks.append((t, line.split(" CLOONIX-PHASE ", 1)[1].strip()))
    pressed = [(utc(l.split()[0]), l) for l in read(log).split("\n")
               if " PRESSED " in l]
    margin = datetime.timedelta(seconds=PERIOD)
    for key in lows:
        title = of.get(key)
        span = [i for i, (t, m) in enumerate(marks)
                if m == "bigflows %s" % title]
        if not span:
            print("LOW %s: its step not found in kerr1_outputs.log" % key)
            continue
        i = span[0]
        beg = marks[i][0]
        end = marks[i + 1][0] if i + 1 < len(marks) else None
        hit = [l for t, l in pressed if t and t >= beg - margin and
               (end is None or t <= end + margin)]
        when = "%s to %s" % (beg.strftime("%H:%M:%S"),
                             end.strftime("%H:%M:%SZ") if end else "the end")
        if not hit:
            print("LOW %s: the host quiet in its step \"%s\", %s: the cause "
                  "is in the kvm" % (key, title, when))
            continue
        print("LOW %s: the host pressed %d time(s) in its step \"%s\", %s:"
              % (key, len(hit), title, when))
        for l in hit[:4]:
            w = [x.strip() for x in l.split(" | ")]
            print("    %s %s | %s" % (l[:20], w[-1], " | ".join(
                x for x in w if x.startswith("kvm"))))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--summary":
        summary(sys.argv[2])
    elif len(sys.argv) == 4 and sys.argv[1] == "--during":
        during(sys.argv[2], sys.argv[3])
    elif len(sys.argv) >= 3 and not sys.argv[1].startswith("-"):
        signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))
        try:
            watch(sys.argv[1], sys.argv[2:])
        except KeyboardInterrupt:
            pass
    else:
        sys.stderr.write(__doc__)
        sys.exit(2)
