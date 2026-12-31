#!/usr/bin/env python3
"""kerr_triage - the KERR lines of a run, folded into one message per kind.

A run leaves hundreds of thousands of syslog lines and a few hundred kinds
of message. Reading them in order hides the frequent ones among the rare;
reading them by frequency hides the rare ones under the frequent. This
folds them: one row per kind, counted, with the phase it first appeared in
and one real example kept whole. A line rsyslog wrote as "message repeated
N times: [...]" is its line, counted N times.

    ./kerr_triage.py [--kinds OUT] [--faults SYSLOG] kerr1_outputs.log ...
    ./kerr_triage.py --selftest

--kinds writes the kinds but TRACE, one per line, sorted, with no count nor
line number: the baked scripts compare it with that of the run before, and
with kerr_accepted.txt beside this file, the kinds reviewed as made on
purpose by the suites: a run whose every kind is there is perfect.
--faults adds the faults with no KERR that run_report.py told into SYSLOG,
of the host and of each toy: the first line of each, a kernel WARN, an oom
kill, a segfault, is a kind "<label>| <program>: <text>".

A stall told with its own figures, a late loop, a loop that did not beat,
the late ticks of an lte, is a kind "<family>, not its own time (by its
figures)" when they say the time lost was not its own: the cpu not given, preempted, page
faults, the machine not computing. One where it ran, or blocked in a call
of its own, keeps its kind: a fault of cloonix. --selftest, of
check_tree.sh, tries the rule both ways on lines of each family, and finds
in the C the texts it reads.

Every row is something to act on or to recognise. The blocks at the top are
the ones that cannot wait: lines the log daemon dropped, so the record has
holes in it, and messages that carry no sentence, only values. The KILL
block, the KOUT of a daemon that exited, comes first. The KERR-RUN lines of
run_report.py, the run told again, are counted and not folded. The TRACE
block, last, is what the recorders of the daemons told before a fault or at
a failed test: the steps that led there, not faults.
"""
import os
import re
import sys
from collections import OrderedDict

import run_report

# what changes run to run and must not split one kind into many rows
# applied to the text after the KERR head only, never to a whole line
VOLATILE = [
    # the note of the gate on the first line after a mute: the kind is the
    # line's own, the mute told by the line itself
    (re.compile(r"\s*\[\d+ line\(s\) of this site not logged\]$"), ""),
    # what a late loop adds of its worst turn, of its watcher and of the
    # machine: read by the stall rule, samples, not the kind
    (re.compile(r"^(WARNING late loop, .*?); (?:at \d+ ms state \S, syscall "
                r"|its watcher thread (?:woke|at most|not) |the machine over "
                r"the last ).*$"),
     r"\1"),
    # an apply of the page that fails, a line for each it said: one kind
    (re.compile(r'(WARNING demo base64 -d <<_END_ \| cloonix cli "\$1" apply '
                r'- [^|]*?) \| .*'), r"\1 | its lines"),
    # the end of a guest console a warning quotes, its own text each time
    (re.compile(r'Its console ends: ".*'), 'Its console ends: "..."'),
    # the items sub_many_at_once and sub_player draw, with their interface,
    # their lans and their kinds: any of them
    (re.compile(r"\b(?:(?:a2b|sat|lte|bt|c2c|nat|tap) )?"
                r"tisub(?:G[sz\d](?:cnt|tap|nat|a2b|sat|lte)\d*|Y\d|Gl[\dN]|"
                r"Gany\b)(?: (?:side )?(?:[a-z]+[\dN]+|[\dN]+|[AB])"
                r"(?![\w=]))?"), "tisubGany"),
    (re.compile(r"(?<=tisubGany )(is taken, by|is) an? "
                r"(?:\w+)(?= *$|,)"), r"\1 an item"),
    (re.compile(r"0x[0-9a-fA-F]+"), "0xH"),
    (re.compile(r"\b[0-9a-fA-F]{8}-[0-9a-fA-F-]{20,}\b"), "UUID"),
    (re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b"), "IP"),
    # digits glued to a name: the soak builds skc3946442, _b_skl3952678,
    # _k_1_357_0. Without this one kind of message becomes one row per run.
    # The kinds a2b and c2c are words, kept.
    (re.compile(r"(?<=[A-Za-z_])\d+(?<!\ba2(?=b\b))(?<!\bc2(?=c\b))"), "N"),
    (re.compile(r"\b\d+\b"), "N"),
    # the lan the page makes for a cable drawn between two items
    (re.compile(r"\b(?:CloonN|CntN|natN|aNbN|tisubGany)-"
                r"(?:CloonN|CntN|natN|aNbN|tisubGany)\b"), "lanN"),
    # digits before a unit: a stall said at 60s, 120s, 180s is one kind
    (re.compile(r"(?<![A-Za-z0-9_])\d+(?=[a-z]+\b)"), "N"),
    # what a test puts in the home of who runs it
    (re.compile(r"/home/[^/ ]+/(?=tisub)"), "/home/user/"),
    # the requests held during a del all, in the order they came
    (re.compile(r"(played after it): .*"), r"\1: ..."),
]

# a stall and its own figures: (pattern, family, held(numbers))
TURN_SLOW_MS = 2000  # channel.c
HELD = ", not its own time (by its figures)"
STALLS = [
    # the worst turn of its callbacks under TURN_SLOW_MS: the late epoll_wait
    # made it; over: its cpu under half of it and no voluntary switch but
    # for a major fault, or seen asleep in the kernel (state D) with under a
    # MB of disk of its own: the disk of the machine, its journal
    (re.compile(r"^WARNING late loop, .*? one turn (\d+) ms at worst with "
                r"(\d+) ms of cpu, (\d+) voluntary and \d+ forced switches, "
                r"(\d+) major faults(?:, (\d+) KB read from disk and (\d+) "
                r"KB written)?(?:.*; at \d+ ms state (\S),)?"
                r"(?:.*; its watcher thread woke (\d+) ms late)?"),
     "WARNING late loop",
     lambda turn, cpu, vol, flt, kbr, kbw, st, late: turn <= TURN_SLOW_MS or
     (2 * cpu < turn and vol <= flt) or
     (st == "D" and (kbr or 0) + (kbw or 0) < 1024) or
     # its watcher thread not run either: the process stopped, not the loop
     (2 * (late or 0) >= turn)),
    (re.compile(r"^WARNING (?:.*?: )?this loop did not beat for (\d+) ms "
                r"\(cpu (\d+) ms"), "WARNING this loop did not beat",
     lambda gap, cpu: 2 * cpu < gap),
    (re.compile(r"^WARNING lte [^:]*: the ticks are .*?: (\d+) ms since the "
                r"last tick, (\d+) on a cpu"), "WARNING lte: the ticks late",
     lambda gap, cpu: 2 * cpu < gap),
]


# (held, a line); then (C file, a text the rule reads in it)
STALL_CASES = [
    (False, "WARNING late loop, 9 turns in 10002 ms: epoll_wait came back "
            "late by 1 ms in all, 1 ms at worst (the cpu was not given); the "
            "callbacks took 2416 ms in all, one turn 2350 ms at worst with 0 "
            "ms of cpu, 1 voluntary and 0 forced switches, 0 major faults"),
    (True, "WARNING late loop, 9 turns in 10002 ms: epoll_wait came back "
           "late by 2600 ms in all, 2500 ms at worst (the cpu was not "
           "given); the callbacks took 16 ms in all, one turn 9 ms at worst "
           "with 9 ms of cpu, 0 voluntary and 0 forced switches, 0 major "
           "faults"),
    (False, "WARNING late loop, 9 turns in 10002 ms: epoll_wait came back "
            "late by 0 ms in all, 0 ms at worst (the cpu was not given); the "
            "callbacks took 3000 ms in all, one turn 2900 ms at worst with "
            "2800 ms of cpu, 0 voluntary and 3 forced switches, 0 major "
            "faults"),
    (True, "WARNING late loop, 9 turns in 10002 ms: epoll_wait came back "
           "late by 0 ms in all, 0 ms at worst (the cpu was not given); the "
           "callbacks took 3000 ms in all, one turn 2900 ms at worst with 10 "
           "ms of cpu, 3 voluntary and 1 forced switches, 3 major faults"),
    (True, "WARNING late loop, 364 turns in 14937 ms: epoll_wait came back "
           "late by 25 ms in all, 2 ms at worst (the cpu was not given); the "
           "callbacks took 13270 ms in all, one turn 13266 ms at worst with 0 "
           "ms of cpu, 1 voluntary and 0 forced switches, 0 major faults, 0 "
           "KB read from disk and 0 KB written (voluntary: it blocked in a "
           "call), its slowest callback the timers with 13266 ms; at 310 ms "
           "state D, syscall 42, wchan do_get_write_access"),
    (False, "WARNING late loop, 364 turns in 14937 ms: epoll_wait came back "
            "late by 25 ms in all, 2 ms at worst (the cpu was not given); the "
            "callbacks took 13270 ms in all, one turn 13266 ms at worst with "
            "0 ms of cpu, 1 voluntary and 0 forced switches, 0 major faults, "
            "0 KB read from disk and 0 KB written (voluntary: it blocked in a "
            "call), its slowest callback the timers with 13266 ms; at 310 ms "
            "state S, syscall 7, wchan do_sys_poll"),
    (False, "WARNING late loop, 364 turns in 14937 ms: epoll_wait came back "
            "late by 25 ms in all, 2 ms at worst (the cpu was not given); the "
            "callbacks took 13270 ms in all, one turn 13266 ms at worst with "
            "0 ms of cpu, 1 voluntary and 0 forced switches, 0 major faults, "
            "80000 KB read from disk and 0 KB written (voluntary: it blocked "
            "in a call), its slowest callback the timers with 13266 ms; at "
            "310 ms state D, syscall 17, wchan folio_wait_bit_common"),
    (True, "WARNING late loop, 374315 turns in 10000 ms: epoll_wait came "
           "back late by 21 ms in all, 1 ms at worst (the cpu was not given); "
           "the callbacks took 8849 ms in all, one turn 3027 ms at worst with "
           "0 ms of cpu, 1 voluntary and 1 forced switches, 0 major faults, 0 "
           "KB read from disk and 0 KB written (voluntary: it blocked in a "
           "call), its slowest callback air with 3027 ms; at 3026 ms state R, "
           "syscall running, wchan 0, its watcher 2926 ms late too; its "
           "watcher thread woke 2926 ms late at worst: no cpu for the "
           "process; the machine over the last 10000 ms: user 9% system 2% "
           "softirq 0% irq 0% steal 0% iowait 0% idle 87%"),
    (True, "WARNING late loop, 308613 turns in 10000 ms: epoll_wait came "
           "back late by 3165 ms in all, 3019 ms at worst (the cpu was not "
           "given); the callbacks took 4773 ms in all, one turn 4 ms at worst "
           "with 0 ms of cpu, 0 voluntary and 1 forced switches, 0 major "
           "faults, 0 KB read from disk and 0 KB written (voluntary: it "
           "blocked in a call), its slowest callback air with 4 ms; its "
           "watcher thread at most 12 ms late, asleep since 40 ms: the "
           "process had its cpu; the machine over the last 10000 ms: user 5% "
           "system 44% softirq 4% irq 0% steal 0% iowait 0% idle 45%"),
    (True, "WARNING this loop did not beat for 4200 ms (cpu 3 ms, 4 "
           "voluntary and 0 forced switches"),
    (False, "WARNING nat tfnat: this loop did not beat for 4200 ms (cpu 4000 "
            "ms, 4 voluntary"),
    (True, "WARNING lte tisubLt: the ticks are 258 ms late, more than the 200 "
           "tti it catches up, its clock starts again from now: 258 ms since "
           "the last tick, 0 on a cpu, 0 waiting for one, 258 asleep"),
    (False, "WARNING lte tisubLt: the ticks are 258 ms late, more than the "
            "200 tti it catches up, its clock starts again from now: 258 ms "
            "since the last tick, 250 on a cpu, 0 waiting for one, 8 asleep"),
    (False, "WARNING lte tisubLt: the ticks are 258 ms late, more than the "
            "200 tti it catches up, its clock starts again from now: 258 ms "
            "since the last tick, 1 so far"),
]
STALL_SOURCES = [
    ("lib_io_clownix/src/channel.c", "one turn %d ms at worst with "),
    ("lib_io_clownix/src/channel.c", "%d ms of cpu, %ld voluntary and %ld "
                                     "forced switches, %ld major "),
    ("lib_io_clownix/src/channel.c", "faults, %ld KB read from disk and %ld "
                                     "KB written (voluntary"),
    ("lib_io_clownix/src/channel.c", "; at %lld ms state %c, "),
    ("lib_io_clownix/src/channel.c", ", its watcher %d ms late too"),
    ("lib_io_clownix/src/channel.c", "; its watcher thread woke %d ms late "),
    ("lib_io_clownix/src/channel.c", "; its watcher thread at most %d ms "),
    ("lib_io_clownix/src/channel.c", "; its watcher thread not started"),
    ("glob_include/stall_detect.h", "cpu %lld ms, %lld voluntary"),
    ("glob_include/stall_detect.h", "; the machine over the last %lld ms: "
                                    "user %llu%% "),
    ("lte/src/lte_core.c", "%ld ms since the last tick"),
    ("lte/src/lte_core.c", "%ld on a cpu"),
    ("lib_io_clownix/src/ctrl_link.c", "this loop did not beat for %d ms (%s)"),
]


def selftest():
    """The rule on STALL_CASES, the texts of STALL_SOURCES in the C."""
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..",
                       "cloonix", "cloonsrc")
    bad = 0
    for want, text in STALL_CASES:
        if bool(held(text)) != want:
            print("the stall rule wrong: %s" % text[:120])
            bad += 1
    note = "WARNING x is already cabled to lan y"
    if fold(note + " [12 line(s) of this site not logged]") != fold(note):
        print("the note of the gate is not taken off a kind")
        bad += 1
    if (not NEGATIVE.search(fold("the timers took 541 ms (-81 ms of cpu, "
                                 "-1402 voluntary and -8 forced switches")) or
            NEGATIVE.search(fold(STALL_CASES[5][1]))):
        print("a negative count is not told apart")
        bad += 1
    for loop in [text for _, text in STALL_CASES if "; at " in text]:
        if fold(loop) != fold(loop[:loop.index("; at ")]):
            print("the samples of a late loop are not taken off a kind")
            bad += 1
    for path, part in STALL_SOURCES:
        try:
            # the C literals split over lines joined
            text = re.sub(r'"\s*"', "", open(os.path.join(src, path)).read())
        except OSError:
            text = ""
        if part not in text:
            print("the stall rule reads a text %s no longer has: %s"
                  % (path, part))
            bad += 1
    if not bad:
        print("the stall rule of kerr_triage.py right on its %d lines, its %d "
              "texts in the C" % (len(STALL_CASES), len(STALL_SOURCES)))
    return 1 if bad else 0


def held(text):
    """The kind of a stall whose own figures say the time it lost was not
    its own, else None."""
    for pat, family, rule in STALLS:
        m = pat.search(text)
        if not m:
            continue
        args = [int(g) if (g or "").isdigit() else g for g in m.groups()]
        return family + HELD if rule(*args) else None
    return None


# "KERR: <net> <file>.c:<function> line:<n> <text>", .h as well, the
# function is kept;
# "KERR KILL <net> ..." of a KOUT
KERR = re.compile(r"KERR(?::| KILL )")
HEAD = re.compile(r"KERR(:| KILL)\s+(\S*)\s+(\S+?\.[ch](?::\w+)?) line:(\d+)\s*(.*)$",
                  re.S)
REPORT = "KERR-RUN:"
# rsyslog with RepeatedMsgReduction on: a line equal to the one before it,
# held back, then written once for all, wrapped
REPEATED = re.compile(r"message repeated (\d+) times: \[\s*(.*)\]\s*$")
# "KERR: <net> guest <name>: [<file>.c:<fn> line:<n>] <text>", a guest's own
GUEST = re.compile(r"^\s*\S*\s+guest\s+\S+:\s+(?:(\S+?\.[ch](?::\w+)?) line:(\d+)\s*)?(.*)$",
                   re.S)
STAMP = re.compile(r"^(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)")
# a marker names what follows it, not the rest of the run: past this a line
# is only known to come after that step, and saying otherwise misleads
STALE_S = 600
LEVEL = re.compile(r"^(KILL|ERROR|WARNING|KO|INFO|[A-Z]*TRACE)\b")
PHASE = re.compile(r"CLOONIX-PHASE (.+?)\s*$")
# "demo <name> on <net>": the demos of two nets run side by side, each net's
# KERR goes to its own demo, not to the last marker of either
NET_PHASE = re.compile(r"^demo .+ on (\S+)$")
NET_OF = re.compile(r"KERR(?::| KILL )\s+(\S+)\s")
DROPPED = re.compile(r"(\d+) line\(s\) before this one were dropped")
# what run_report.py says of a syslog, then each line of its faults
TOLD_SYSLOG = re.compile(r"KERR-RUN: REPORT (\S+): \d+ lines of faults "
                         r"with no KERR in ")
TOLD = re.compile(r"KERR-RUN: (\S+?)\| (.*)$")
# a plain word; a2b, c2c and nr, kinds of item, count as words
WORD = re.compile(r"\b(?:[a-z]{3,}|a2b|c2c|nr)\b")


def secs(stamp):
    h, m, sec = stamp[11:].split(":")
    return int(h) * 3600 + int(m) * 60 + int(sec)


def fold(text):
    for pat, rep in VOLATILE:
        text = pat.sub(rep, text)
    return text.strip()


def daemon_of(line):
    m = re.search(r"\s(\S+?)(?:\[\d+\])?:\s+KERR(?::| KILL )", line)
    return m.group(1) if m else "?"


def read(paths):
    rows = OrderedDict()
    phase = "(before the first phase)"
    phase_at = None
    net_phase = {}
    dropped = []
    total = 0
    told = 0
    for path in paths:
        try:
            fd = open(path, errors="replace")
        except OSError as err:
            print("cannot read %s: %s" % (path, err))
            continue
        with fd:
            for line in fd:
                ms = STAMP.match(line)
                when = ms.group(1) if ms else None
                mp = PHASE.search(line)
                if mp:
                    mn = NET_PHASE.match(mp.group(1))
                    if mn:
                        net_phase[mn.group(1)] = (mp.group(1), when)
                    else:
                        net_phase = {}
                    phase = mp.group(1)
                    phase_at = when
                    continue
                if REPORT in line:
                    told += 1
                    continue
                if not KERR.search(line):
                    continue
                times = 1
                mr = REPEATED.search(line)
                if mr:
                    times = int(mr.group(1))
                    line = line[:mr.start()] + mr.group(2)
                total += times
                here, here_at = phase, phase_at
                mnet = NET_OF.search(line)
                if mnet and mnet.group(1) in net_phase:
                    here, here_at = net_phase[mnet.group(1)]
                if here_at and when and secs(when) - secs(here_at) > STALE_S:
                    here = "after %s" % here
                md = DROPPED.search(line)
                if md:
                    dropped.append((int(md.group(1)), phase))
                m = HEAD.search(line)
                if m:
                    kind, net, src, num, rest = m.groups()
                    if kind != ":":
                        rest = "KILL " + rest
                    key = (src, num, held(rest) or fold(rest))
                else:
                    rest = KERR.split(line, 1)[1]
                    mg = GUEST.search(rest)
                    if mg:
                        src, num, rest = mg.groups()
                        # "<daemon>: LEVEL ...": the level after its daemon,
                        # the daemon named where the guest line has no file
                        md = re.match(r"^(\S+): (?=(ERROR|KO|WARNING|INFO|TRACE)\b)",
                                      rest)
                        if md:
                            rest = rest[md.end():]
                            src = src or md.group(1)
                        key = ("guest " + (src or ""), num or "", fold(rest))
                    else:
                        key = ("", "", fold(rest))
                row = rows.get(key)
                if row is None:
                    rows[key] = row = {"n": 0, "first": here,
                                       "sample": line.rstrip(),
                                       "daemon": daemon_of(line),
                                       "phases": set()}
                row["n"] += times
                row["phases"].add(here)
    return rows, dropped, total, told


def read_faults(path, rows):
    """The first line of each fault run_report.py told into path, a kind;
    the lines of its trace left out."""
    labels, nb = set(), 0
    try:
        fd = open(path, errors="replace")
    except OSError as err:
        print("cannot read %s: %s" % (path, err))
        return 0
    with fd:
        for line in fd:
            if REPORT not in line:
                continue
            m = TOLD_SYSLOG.search(line)
            if m:
                labels.add(m.group(1))
                continue
            m = TOLD.search(line)
            if not m or m.group(1) not in labels:
                continue
            told = m.group(2)
            if (not (run_report.FAULT.search(told) or
                     run_report.CLOONIX.search(told)) or
                    run_report.TRACE.search(told)):
                continue
            mp = run_report.PROG.search(told)
            text = mp.group(1) + ": " + told[mp.end():] if mp else told
            key = (m.group(1) + "|", "", held(text) or fold(text))
            ms = STAMP.match(told)
            here = "at %s" % (ms.group(1) if ms else "?")
            row = rows.get(key)
            if row is None:
                rows[key] = row = {"n": 0, "first": here,
                                   "sample": told.rstrip(),
                                   "daemon": "run_report.py",
                                   "phases": set()}
            row["n"] += 1
            row["phases"].add(here)
            nb += 1
    return nb


def level_of(text):
    m = LEVEL.match(text)
    if not m:
        return "-"
    return "TRACE" if m.group(1).endswith("TRACE") else m.group(1)


# a count of the use of a thread below zero, TRACE lines too: the
# accounting of the loop wrong (item 101: a fork in the turn)
NEGATIVE = re.compile(r"(?:\(|, )-N (?:ms of cpu|voluntary|forced|major|KB)")


def kinds_write(rows, path):
    # the whole text: what tells two kinds apart may come late in it, as
    # the slowest callback at the end of a late loop; a negative count is
    # a kind of its own, never accepted
    with open(path, "w") as f:
        f.write("".join("%s %s\n" % (src or "-", text) for src, text in
                        sorted({(k[0], k[2]) for k in rows
                                if level_of(k[2]) != "TRACE"} |
                               {(k[0], "BUG negative count: " + k[2])
                                for k in rows if NEGATIVE.search(k[2])})))


def report(paths, kinds=None, faults=None):
    rows, dropped, total, told = read(paths)
    nb_faults = read_faults(faults, rows) if faults else 0
    if kinds:
        kinds_write(rows, kinds)
    print("=" * 74)
    print("KERR triage of %s" % ", ".join(paths))
    print("=" * 74)
    print("  %d KERR line(s), %d distinct message(s)" % (total, len(rows)))
    if told:
        print("  %d KERR-RUN line(s) of run_report.py, not folded: grep "
              "KERR-RUN for them" % told)
    if faults:
        print("  %d fault(s) with no KERR told by run_report.py into %s, "
              "folded with their label" % (nb_faults, faults))
    levels = {}
    for (src, num, text), row in rows.items():
        levels[level_of(text)] = levels.get(level_of(text), 0) + 1
    print("  by level: %s" % ", ".join("%s %d" % (k, levels[k])
                                       for k in sorted(levels)))

    if dropped:
        print()
        print("  LINES LOST: the log daemon did not keep up, so this record "
              "has holes")
        print("  %d report(s), %d line(s) gone, first in phase %s"
              % (len(dropped), sum(n for n, _ in dropped), dropped[0][1]))

    # fewer than two plain words: the line says what it saw, never what
    # happened, and means nothing to whoever reads it next month
    mute = [(k, r) for k, r in rows.items()
            if level_of(k[2]) != "TRACE" and
            len(WORD.findall(LEVEL.sub("", k[2]))) < 2]
    if mute:
        print()
        print("  MESSAGES WITH NO SENTENCE (values only, unreadable later):")
        for (src, num, text), row in mute:
            print("    %6d  %-24s %s"
                  % (row["n"], "%s:%s" % (src, num), text[:110]))

    for want in ("KILL", "ERROR", "KO", "WARNING", "-", "TRACE"):
        part = [(k, r) for k, r in rows.items() if level_of(k[2]) == want]
        if not part:
            continue
        part.sort(key=lambda kr: -kr[1]["n"])
        print()
        print("-" * 74)
        print("%s  (%d kind(s))%s" % (want, len(part),
              "  the recorders: what led to the faults above, not faults"
              if want == "TRACE" else ""))
        print("-" * 74)
        for (src, num, text), row in part:
            where = "%s:%s" % (src, num) if num else src
            ph = row["first"]
            if len(row["phases"]) > 1:
                ph += " +%d more" % (len(row["phases"]) - 1)
            print("%6d  %-26s %s" % (row["n"], where, ph))
            print("        %s" % text[:200])
            if text.endswith(HELD):
                sample = row["sample"]
                print("        e.g. %s"
                      % sample[max(0, sample.find("KERR")):][:240])
    print()
    print("=" * 74)
    return 0


if __name__ == "__main__":
    args = sys.argv[1:]
    if args == ["--selftest"]:
        sys.exit(selftest())
    opts = {"--kinds": None, "--faults": None}
    while args[:1] and args[0] in opts and len(args) > 1:
        opts[args[0]] = args[1]
        args = args[2:]
    if not args:
        sys.exit(__doc__)
    sys.exit(report(args, opts["--kinds"], opts["--faults"]))
