#!/usr/bin/env python3
"""host_state - what a host keeps from one run to the next: a reading at the
start of a run, one at its end, the end compared with the start and the
starts of the last runs side by side; a count up at each of the last starts,
by a fifth at least, is said to grow run after run.

    ./host_state.py start
    ./host_state.py end

The readings go to ~/.cache/cloonix/host_state.hist, one json a line, the
last 20 runs. Read with no root but lsns, through sudo -n when it may.
top_testitall.sh runs both.
"""
import json
import os
import subprocess
import sys
import time

HIST = os.path.expanduser("~/.cache/cloonix/host_state.hist")
KEEP = 20
# the key, what it is
WHAT = (("cgroups", "cgroups"),
        ("cgroups_dying", "cgroups dying"),
        ("netns", "net namespaces"),
        ("net_devices", "host net devices"),
        ("mounts", "host mounts"),
        ("procs", "processes"),
        ("files", "file handles"),
        ("sockets", "sockets"),
        ("tcp_tw", "tcp time-wait"),
        ("conntrack", "conntrack entries"),
        ("slab_mb", "slab MB"),
        ("sunreclaim_mb", "slab unreclaimable MB"),
        ("percpu_mb", "percpu MB"),
        ("pagetables_mb", "page tables MB"),
        ("shmem_mb", "shmem MB"))


def words(path):
    try:
        with open(path) as fd:
            return fd.read().split()
    except OSError:
        return []


def after(w, key):
    try:
        return int(w[w.index(key) + 1])
    except (ValueError, IndexError):
        return None


def reading():
    r = {"date": time.strftime("%Y-%m-%d %H:%M"), "kernel": os.uname().release,
         "up_days": round(float((words("/proc/uptime") or [0])[0]) / 86400, 1)}
    w = words("/sys/fs/cgroup/cgroup.stat")
    r["cgroups"] = after(w, "nr_descendants")
    r["cgroups_dying"] = after(w, "nr_dying_descendants")
    p = subprocess.run(["sudo", "-n", "lsns", "-n", "-t", "net", "-o", "NS"],
                       capture_output=True, text=True)
    r["netns"] = len(p.stdout.split()) if p.returncode == 0 else None
    r["net_devices"] = len(os.listdir("/sys/class/net"))
    with open("/proc/self/mountinfo") as fd:
        r["mounts"] = sum(1 for _ in fd)
    r["procs"] = sum(1 for d in os.listdir("/proc") if d.isdigit())
    r["files"] = int((words("/proc/sys/fs/file-nr") or [0])[0])
    w = words("/proc/net/sockstat")
    r["sockets"] = after(w, "used")
    r["tcp_tw"] = after(w, "tw")
    c = words("/proc/sys/net/netfilter/nf_conntrack_count")
    r["conntrack"] = int(c[0]) if c else None
    w = words("/proc/meminfo")
    for key, name in (("slab_mb", "Slab:"), ("sunreclaim_mb", "SUnreclaim:"),
                      ("percpu_mb", "Percpu:"), ("pagetables_mb", "PageTables:"),
                      ("shmem_mb", "Shmem:")):
        kb = after(w, name)
        r[key] = kb // 1024 if kb is not None else None
    return r


def history():
    runs = []
    try:
        with open(HIST) as fd:
            for line in fd:
                try:
                    runs.append(json.loads(line))
                except ValueError:
                    pass
    except OSError:
        pass
    return runs


def keep(runs):
    try:
        os.makedirs(os.path.dirname(HIST), exist_ok=True)
        with open(HIST, "w") as fd:
            for r in runs[-KEEP:]:
                fd.write(json.dumps(r) + "\n")
    except OSError as err:
        print("host_state: %s not written: %s" % (HIST, err))


def grows(starts):
    """up at each start, by a fifth at least from the first to the last"""
    v = [s for s in starts if s is not None]
    return (len(v) >= 3 and all(b > a for a, b in zip(v, v[1:])) and
            v[-1] >= 1.2 * v[0] + 1)


def end(runs):
    run = runs[-1]
    run["end"] = reading()
    keep(runs)
    starts = [r["start"] for r in runs[-6:]]
    print("host %s, kernel %s, up %.1f days; the start and the end of this "
          "run, the starts of the last %d runs:" % (os.uname().nodename,
                                                  run["end"]["kernel"],
                                                  run["end"]["up_days"],
                                                  len(starts)))
    for key, name in WHAT:
        a, b = run["start"].get(key), run["end"].get(key)
        if a is None and b is None:
            continue
        seq = [s.get(key) for s in starts]
        print("  %-22s %8s -> %-8s %s%s"
              % (name, "-" if a is None else a, "-" if b is None else b,
                 " ".join("-" if v is None else str(v) for v in seq),
                 "   grows run after run" if grows(seq) else ""))


def main():
    if sys.argv[1:] == ["start"]:
        runs = history()
        runs.append({"start": reading()})
        keep(runs)
    elif sys.argv[1:] == ["end"]:
        runs = history()
        if not runs or "end" in runs[-1]:
            print("host_state: no start of this run in %s" % HIST)
            return
        end(runs)
    else:
        print(__doc__)
        sys.exit(1)


if __name__ == "__main__":
    main()
