#!/usr/bin/env python3
"""run_report - what a run leaves in files, into the syslog of the host as
KERR-RUN lines: a grep KERR of /var/log/syslog then holds the whole run.

    ./run_report.py [--since EPOCH] [--syslog LABEL PATH]...
                    [--tail N] FILE... [--tail N] FILE...

  FILE      "KERR-RUN: <file name>| <line>", its last N lines only (default
            10000, --tail changes it for the files after it), the cut said:
            the console of a runner, the log of a demo that did not pass,
            the output of the endurance and its findings
  --since   the lines of /var/log/syslog since EPOCH with no KERR in them
            that tell a fault, a segfault, an oom kill, a kernel trace, a
            core dumped, with their trace, or that a cloonix program wrote
            out of a KERR: "KERR-RUN: host| <line>"
  --syslog  the same in another syslog, a toy's: "KERR-RUN: LABEL| <line>"

A /var/log/syslog that begins after EPOCH is said: rotated during the run,
its older lines are in syslog.1; emptied, they are gone, and a grep KERR of
it misses them.

The last line is "KERR-RUN: REPORT done": without it the report was cut.
PACE lines a second: journald keeps 10000 lines in 30 s of one unit, the
daemons share it. The runners call it at their end, after the tests that
read the syslog; kerr_triage.py, demo_test.py, soak.py and the autotest
leave the KERR-RUN lines out of their KERR.
"""
import collections
import datetime
import os
import re
import subprocess
import sys
import syslog
import time

PACE = 200
MAX_CHARS = 2000
MAX_HOST = 600
TRACE_LINES = 40
HOST_SYSLOGS = ("/var/log/syslog.1", "/var/log/syslog")
# a file that starts this close to the end of the one before it is its
# rotation, not lines removed
ROTATION_GAP = 600
FAULT = re.compile(r"segfault at|general protection|traps: |invalid opcode|"
                   r"Out of memory|oom-kill|Killed process|blocked for more "
                   r"than|BUG: |WARNING: CPU: |Call Trace|Kernel panic|"
                   r"soft lockup|hard LOCKUP|self-detected stall|dumped core|"
                   r"table full|neighbour table overflow|"
                   r"apparmor=\"DENIED\".*cloonix")
# a cloonix program out of a KERR (a library in it), not a trace
CLOONIX = re.compile(r"\scloonix[\w.-]*(?:\[\d+\])?:\s(?!KTRC)")
PROG = re.compile(r"\s([\w.@/-]+)(?:\[\d+\])?:\s")
# what a kernel fault says after its first line: registers, frames, tables
TRACE = re.compile(r" kernel: (?:\[[ \d.]+\] )?(?:\s|Code: |[A-Z0-9]{2,3}: |"
                   r"Call Trace|</?TASK>|\S+\+0x[0-9a-f]+/0x|Modules linked|"
                   r"CPU: |Hardware name|Mem-Info|Tasks state|\[\s*\d+\]|"
                   r"---\[ end trace|oom|Out of memory)")
ISO = re.compile(r"^(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)(?:\.\d+)?"
                 r"([+-]\d\d:\d\d|Z)?")
BSD = re.compile(r"^([A-Z][a-z]{2}\s+\d+\s+\d\d:\d\d:\d\d)")
CTRL = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]|[\x00-\x08\x0b-\x1f\x7f]")
# the memcg of a container, cloonix_<net>/<name>
CAPPED = re.compile(r"oom_memcg=/cloonix_([^/,\s]+/[^/,\s]+)")


def send(text):
    syslog.syslog(syslog.LOG_WARNING, CTRL.sub("", text)[:MAX_CHARS])
    time.sleep(1.0 / PACE)


def send_file(path, tail):
    name = os.path.basename(path)
    kept = collections.deque(maxlen=tail)
    total = 0
    try:
        with open(path, errors="replace") as f:
            for line in f:
                if line.strip():
                    total += 1
                    kept.append(line.rstrip().expandtabs())
    except OSError as err:
        send("REPORT %s: not read, %s" % (path, err.strerror))
        return
    cut = total - len(kept)
    send("REPORT %s: %d lines%s" % (path, total,
         ", the first %d left out (bound %d)" % (cut, tail) if cut else ""))
    for line in kept:
        send("%s| %s" % (name, line))


def epoch_of(line):
    m = ISO.match(line)
    if m:
        try:
            return datetime.datetime.fromisoformat(
                m.group(1) + (m.group(2) or "").replace("Z", "+00:00")
            ).timestamp()
        except ValueError:
            return None
    m = BSD.match(line)
    if m:
        now = time.time()
        try:
            t = time.mktime(time.strptime("%d %s" % (
                time.localtime(now).tm_year, " ".join(m.group(1).split())),
                "%Y %b %d %H:%M:%S"))
        except ValueError:
            return None
        # a line of December read in January
        return t if t <= now + 86400 else t - 365 * 86400
    return None


def lines_of(path):
    """The lines of a syslog, through sudo -n when this user cannot read it;
    None first when it cannot be read at all, then the reason."""
    try:
        with open(path, "rb") as f:
            for raw in f:
                yield raw.decode("utf-8", "replace")
        return
    except FileNotFoundError:
        return
    except PermissionError:
        pass
    try:
        p = subprocess.Popen(["sudo", "-n", "cat", path],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                             stdin=subprocess.DEVNULL)
    except OSError as err:
        yield None
        yield "%s: %s" % (path, err.strerror)
        return
    for raw in p.stdout:
        yield raw.decode("utf-8", "replace")
    if p.wait():
        yield None
        yield "%s: not readable, not even with sudo -n: %s" % (
            path, p.stderr.read().decode("utf-8", "replace").strip())


def stamp(epoch):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(epoch))


def begins_after(span, since, label):
    """The syslog of now begins after the start of the run: said, with
    whether the file before it holds the lines between."""
    path, first, _ = span[-1]
    if first is None or first <= since:
        return
    prev = span[-2] if len(span) > 1 else None
    if prev and prev[2] is not None and first - prev[2] <= ROTATION_GAP:
        send("REPORT %s: %s was rotated during the run, at %s: the lines of "
             "the run before are in %s, grep it too"
             % (label, path, stamp(first), prev[0]))
    else:
        send("REPORT %s: %s begins at %s, after the start of the run at %s, "
             "and nothing holds the lines between%s: it was emptied during "
             "the run, a grep KERR misses them"
             % (label, path, stamp(first), stamp(since),
                " (%s ends at %s)" % (prev[0], stamp(prev[2]))
                if prev and prev[2] is not None else ""))


def capped(lines):
    """An oom kill in the memcg of a container is its ram= cap at work, said
    by suid_power in a KERR of its own: the kernel's lines of it left out."""
    out, block = [], []
    for line in lines:
        if "invoked oom-killer" in line:
            out += block
            block = [line]
        elif block and "Killed process" in line:
            if not CAPPED.search(" ".join(block)):
                out += block + [line]
            block = []
        elif block:
            block.append(line)
        else:
            out.append(line)
    return out + block


def faults(paths, since, label):
    """The faults with no KERR since the epoch since, each with what
    follows it of the same program: a kernel trace, the stack of a core;
    the (path, first, last) epochs of the files read."""
    got, total, follow, prog, span = [], 0, 0, "", []
    there = [p for p in paths if os.path.exists(p)]
    if not there:
        send("REPORT %s: no %s, its faults not looked for" % (label, paths[-1]))
        return span
    for path in there:
        first = last = before = ""
        it = lines_of(path)
        for line in it:
            if line is None:
                send("REPORT %s: %s" % (label, next(it, "not readable")))
                break
            first = first or line
            last = line
            if "KERR" in line:
                follow = 0
                continue
            if FAULT.search(line) or CLOONIX.search(line):
                when = epoch_of(line)
                if when is not None and when < since:
                    follow = 0
                    continue
                m = PROG.search(line)
                prog = m.group(1) if m else ""
                follow = TRACE_LINES
                # the text of a WARN is the line before its WARNING: CPU
                if (prog == "kernel" and "WARNING: CPU: " in line and
                        " kernel: " in before and "cut here" not in before):
                    total += 1
                    if len(got) < MAX_HOST:
                        got.append(before.rstrip())
            elif follow and (TRACE.search(line) if prog == "kernel" else
                             " %s[" % prog in line or " %s:" % prog in line):
                follow -= 1
            else:
                follow = 0
                before = line
                continue
            before = ""
            total += 1
            if len(got) < MAX_HOST:
                got.append(line.rstrip())
        span.append((path, epoch_of(first), epoch_of(last)))
    kept = capped(got)
    total -= len(got) - len(kept)
    got = kept
    send("REPORT %s: %d lines of faults with no KERR in %s%s"
         % (label, total, " ".join(there),
            ", the last %d left out (bound %d)" % (total - len(got), MAX_HOST)
            if total > len(got) else ""))
    for line in got:
        send("%s| %s" % (label, line))
    return span


def main():
    args = sys.argv[1:]
    since, tail, files, syslogs = None, 10000, [], []
    while args:
        a = args.pop(0)
        if a == "--syslog" and len(args) >= 2:
            syslogs.append((args.pop(0), args.pop(0)))
        elif a in ("--since", "--tail") and args:
            v = args.pop(0)
            if not v.isdigit():
                sys.exit("%s wants a number, not %s" % (a, v))
            if a == "--since":
                since = int(v)
            else:
                tail = int(v)
        elif a.startswith("-"):
            sys.exit(__doc__)
        else:
            files.append((a, tail))
    syslog.openlog("KERR-RUN")
    print("run report: %d file(s) and the faults of %d syslog(s) into the "
          "syslog as KERR-RUN lines, %d a second, ending with the line "
          "REPORT done" % (len(files), (since is not None) + len(syslogs),
                           PACE), flush=True)
    for path, n in files:
        send_file(path, n)
    if since is not None:
        span = faults(HOST_SYSLOGS, since, "host")
        if span:
            begins_after(span, since, "host")
    for label, path in syslogs:
        faults((path,), since or 0, label)
    send("REPORT done")


if __name__ == "__main__":
    main()
