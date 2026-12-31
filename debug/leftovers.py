#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""leftovers - what a test leaves on the machine once its items are deleted.

    ./leftovers.py FILE "<step>" <net>...

steps.sh calls it before the first step and after every one, FILE its reading
of the time before. A net with no item left must have none of these, its exit
is 1 when it has a new one for GRACE seconds:
    a process of an item (nat, a2b, sat, lte, bt-air, c2c, snf, kvm)
    a namespace, a mount, a cgroup of a container
    a port, a bridge in the namespace of the net
    a zombie of one of its programs
A WARNING, its exit 0, for what may have a reason: items the step did not
delete; in the programs that lived on, more descriptors (what they are) or
threads, JUMP at once or at more than UPS steps, twice the memory; sockets and
directories of the net; a namespace, an interface or a loop device of the
host. Read by sudo -n when it may, what this user sees
otherwise. Standard library only.
"""
import ctypes
import collections
import glob
import json
import os
import re
import socket
import subprocess
import sys
import time

GRACE, SOFT = 10, 2
# some are opened once, at a first need: said when many come at once, or a few
# at one step after another
JUMP, UPS = 5, 5
# the ports and the bridges of the lans; a tunnel module of the host puts its
# own devices in every namespace
PORTS = ("_k_", "_b_")
OF_MODULES = {"erspan0", "gre0", "gretap0", "tunl0", "sit0", "ip6tnl0",
              "ip6gre0", "ip_vti0", "ip6_vti0", "bonding_masters", "bond0"}
RSS_MB = 40
OF_ITEM = ("nat", "a2b", "sat", "lte", "bt-air", "c2c", "snf", "kvm")
OF_NET = ("main-server", "doorways", "proxymous", "suid-power",
          "suid-power-air", "lan", "gui-server")
ROOT, SHM, CGROUP = "/var/lib/cloonix/", "/dev/shm/cloonix_", \
    "/sys/fs/cgroup/cloonix_"


def text(path):
    try:
        with open(path, "rb") as fd:
            return fd.read().decode(errors="replace")
    except OSError:
        return ""


def names(path):
    try:
        return sorted(os.listdir(path))
    except OSError:
        return []


def fds(pid):
    """{what: how many} of the descriptors of a process"""
    kinds = collections.Counter()
    for n in names("/proc/%s/fd" % pid):
        try:
            to = os.readlink("/proc/%s/fd/%s" % (pid, n))
        except OSError:
            continue
        kinds[re.sub(r":?\[.*|\d+", "", to)] += 1
    return kinds


def programs(nets):
    """{pid.birth: its reading} of the cloonix programs, and the zombies"""
    progs, zombies, ppid = {}, [], {}
    for pid in filter(str.isdigit, names("/proc")):
        stat = text("/proc/%s/stat" % pid)
        if ") " not in stat:
            continue
        comm = stat[stat.index("(") + 1:stat.rindex(")")]
        f = stat[stat.rindex(")") + 2:].split()
        if f[0] == "Z":
            zombies.append((pid, comm, f[1]))
            continue
        line = " ".join(text("/proc/%s/cmdline" % pid).split("\0")).strip()
        m = re.match(r"(?:\S*/)?cloonix-([a-z0-9-]+)", line)
        if not m:
            continue
        net = [n for n in nets if re.search(r"[ /_]%s([ /_]|$)" % n, line)]
        ppid[pid] = m.group(1)
        # the web port of a net, cloonix-proxymous-<net>
        what = re.sub("^proxymous-.*", "proxymous", m.group(1))
        progs[pid + "." + f[19]] = {
            "what": what, "net": net[0] if net else "",
            "line": line[:110], "threads": int(f[17]),
            "rss": int(f[21]) * os.sysconf("SC_PAGESIZE") >> 20,
            "fds": fds(pid)}
    for p in progs.values():
        p["nfd"] = sum(p["fds"].values())
        p["most"] = {"nfd": [p["nfd"], 0], "threads": [p["threads"], 0]}
    return progs, ["%s (%s), child of cloonix-%s %s" % (pid, comm, ppid[up],
                   up) for pid, comm, up in zombies if up in ppid]


def ports(net):
    """the interfaces of the namespace of the net, entered: read it last"""
    try:
        with open("/run/netns/cloonix_" + net) as fd:
            if ctypes.CDLL(None).setns(fd.fileno(), 0x40000000):
                return []
        return [n for _, n in socket.if_nameindex() if n.startswith(PORTS)]
    except OSError:
        return []


def files(net):
    """the sockets and the directories of a net, not in its containers"""
    got = []
    for top in (ROOT + net, SHM + net):
        for where, dirs, those in os.walk(top):
            if where.endswith("/cnt"):
                dirs[:] = []
            got += [where + "/" + n for n in dirs]
            got += [where + "/" + n for n in those
                    if n.endswith("sock") or os.path.exists(where + "/" + n)
                    and os.stat(where + "/" + n).st_mode & 0o170000 == 0o140000]
    return got


def reading(nets):
    progs, zombies = programs(nets)
    r = {"progs": progs, "zombies": zombies, "netns": names("/run/netns"),
         "links": names("/sys/class/net"),
         "loops": glob.glob("/sys/block/loop*/loop"), "nets": {}}
    mounts = [l.split()[4] for l in text("/proc/self/mountinfo").splitlines()]
    for net in nets:
        r["nets"][net] = {
            "mounts": [m for m in mounts if m.startswith(ROOT + net + "/")],
            "cgroups": glob.glob(CGROUP + net + "/*/"), "files": files(net)}
    for net in nets:
        r["nets"][net]["ports"] = ports(net)
    return r


def read_it(nets):
    me = [sys.executable, "-I", os.path.abspath(__file__), "--read"] + nets
    for cmd in (["sudo", "-n"] + me, me):
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode == 0:
            return json.loads(p.stdout)
    raise SystemExit("leftovers: %s" % p.stderr.strip()[-300:])


def items(nets):
    """{net: its items, None when it does not answer}"""
    client = os.environ.get("CLOONIX_CLIENT")
    asked = {n: subprocess.Popen(([sys.executable, client] if client else
             ["cloonix"]) + ["cli", n, "dump", "topo"], text=True,
             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) for n in nets}
    said = {n: p.communicate()[0].strip() for n, p in asked.items()}
    return {n: None if asked[n].returncode else "" if "(no objects)" in t
            else " / ".join(t.splitlines()[:4])[:200]
            for n, t in said.items()}


def certain(r, empty):
    """what a net with no item can not have"""
    bad = ["zombie " + z for z in r["zombies"]]
    bad += ["process %s %s" % (k.split(".")[0], p["line"])
            for k, p in r["progs"].items()
            if p["net"] in empty and p["what"] in OF_ITEM]
    for net in empty:
        bad += ["namespace " + n for n in r["netns"]
                if n.startswith("cloonix_%s_" % net)]
        for kind in ("mounts", "cgroups", "ports"):
            bad += ["%s of %s: %s" % (kind[:-1], net, x)
                    for x in r["nets"][net][kind]]
    return bad


def grown(r, was, empty):
    """what is more than after the step before"""
    out = []
    for k, p in r["progs"].items():
        old = was["progs"].get(k)
        who = "%s %s %s" % (p["what"], p["net"], k.split(".")[0])
        if not old:
            if p["net"] and p["what"] not in OF_NET + OF_ITEM:
                out.append("process %s, new: %s" % (who, p["line"]))
            continue
        p["most"] = dict(old["most"])
        if p["net"] not in empty:
            continue
        more = ["%d %s" % (n - old["fds"].get(f, 0), f)
                for f, n in p["fds"].items() if n > old["fds"].get(f, 0)]
        for key, what in (("nfd", "descriptors"), ("threads", "threads")):
            most, ups = old["most"][key]
            if p[key] > most:
                ups += 1
                if p[key] - most >= JUMP or ups > UPS:
                    out.append("%s: %d %s, %d at most before, more for the "
                               "time %d%s" % (who, p[key], what, most, ups,
                               ": " + ", ".join(more) if key == "nfd" else ""))
            p["most"][key] = [max(most, p[key]), ups]
    for net in empty:
        old = was["nets"].get(net, r["nets"][net])["files"]
        # none before: the net was not started. dtach erases a socket left
        # by one killed when it takes its name again
        new = [x for x in set(r["nets"][net]["files"]) - set(old)
               if old and "/dtach/" not in x]
        out += ["file " + x for x in sorted(new)[:8]]
    for kind, name in (("netns", "namespace"), ("links", "host interface"),
                       ("loops", "loop device")):
        out += ["%s %s" % (name, x) for x in sorted(
            set(r[kind]) - set(was[kind]) - OF_MODULES)]
    return out


def bigger(r, was):
    """twice its memory at its first reading, then from there"""
    out = []
    for k, p in r["progs"].items():
        first = was["progs"].get(k, p).get("first", p["rss"])
        if p["rss"] > 2 * first + RSS_MB:
            out.append("%s %s %s: %d MB, %d before" % (
                p["what"], p["net"], k.split(".")[0], p["rss"], first))
            first = p["rss"]
        p["first"] = first
    return out


def main():
    path, step, nets = sys.argv[1], sys.argv[2], sys.argv[3:]
    try:
        was = json.loads(text(path))
    except ValueError:
        was = None
    t0 = time.time()
    left = items(nets)
    empty = [n for n in nets if left[n] == ""]
    while True:
        r = read_it(nets)
        # one left by an earlier step was that step's
        old = [x for x in certain(r, nets) if was and x in was["bad"]]
        bad = [x for x in certain(r, empty) if x not in old]
        r["bad"] = old + bad
        more = grown(r, was, empty) if was else []
        if time.time() - t0 > (GRACE if bad else SOFT if more else 0):
            break
        time.sleep(0.3)
    more += bigger(r, was or r)
    more += ["items on %s: %s" % (n, left[n]) for n in nets if left[n]]
    with open(path, "w") as fd:
        json.dump(r, fd)
    for x in more:
        print("WARNING leftover of %s: %s" % (step, x))
    for x in bad:
        print("%s of %s, %d s after it: %s" % ("LEFTOVER" if was else
              "WARNING leftover", step, GRACE, x))
    return 1 if bad and was else 0


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--read":
        json.dump(reading(sys.argv[2:]), sys.stdout)
    elif len(sys.argv) > 3:
        sys.exit(main())
    else:
        print(__doc__)
        sys.exit(2)
