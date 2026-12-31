"""demolib - what every demo shares, written once.

A demo keeps what is its own: the docstring, the topology, the acts, every
cloonix command written out in clear text, the net a variable {NET} of an
f-string, up to 50 lines of them, readable at a glance. What is here is the
plumbing under them: run() that gives the lines of a block to the client,
wait_said() and capture(), the waits, erase_net(),
story() for the Comments panel of the canvas, step() that lets the
narration of an act end before the next act. place(), build() and the
tables they walk serve the demos not yet written out, until they are.

A demo finds this file in demos/lib, the one directory of demos/ that is
not an area: no demo list shows it. Names in capitals read through DEMO (WIRING, LAYOUT, ETHS,
ROOTFS_CHOICES, GATEWAY, ALL) are the constants of the demo being run.
Standard library only.
"""
import atexit
import collections
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import traceback
import __main__ as DEMO

sys.stdout.reconfigure(line_buffering=True)
# The words that start the client.
CLOONIX = ([sys.executable, os.environ["CLOONIX_CLIENT"]]
           if os.environ.get("CLOONIX_CLIENT") else ["cloonix"])
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
NET = ARGS[0] if ARGS else "nemo"
# What goes where. The console, a terminal or the log of the Demo panel,
# carries the cloonix commands and nothing else. The history of the demo,
# what each step is for and what it proved, belongs to the Comments panel of
# the canvas: the Demo panel asks for it with CLOONIX_DEMO_STORY=1 and takes
# every line that carries the mark. From a terminal it is not printed.
STORY = os.environ.get("CLOONIX_DEMO_STORY") == "1"
T_START = time.time()
HOLD = 0 if os.environ.get("CLOONIX_DEMO_FAST") == "1" else 4
ACK_FAST = 0.3
TRACE = True
# one write per line under a lock: in_parallel threads print at once
_OUT = threading.Lock()

# A demo that cannot run here, its image, a module or a privilege missing:
# all.py goes on with the next demo, a failure stops it.
EXIT_UNAVAILABLE = 3

def unavailable(msg):
    """Stop the demo, it cannot run here: msg says why and what to do."""
    sys.stderr.write("%s\n" % msg)
    sys.exit(EXIT_UNAVAILABLE)

# The checks that did not hold, (step, what), the demo going on after
# each; the step being played and the last commands given, for the notes.
FAILED = []
_STEP = [""]
# the checks failed in the current step: what it tells after one is marked,
# a narration never read as a proof that did not hold
_STEP_FAILED = [0]
MARK_FAILED = "[after a failed check] "
_LAST = collections.deque(maxlen=6)
_SAID = [False]

def _noted(head, msg):
    """msg on the error output under head, then the last commands given;
    a command, of msg too, at the start of its line to be pasted."""
    with _OUT:
        sys.stderr.write("%s\n" % head)
        for line in str(msg).strip("\n").split("\n"):
            sys.stderr.write("%s\n" % (line.lstrip() if line.lstrip()
                                        .startswith("cloonix ") else
                                        "    " + line))
        if _LAST:
            sys.stderr.write("  the last commands given:\n")
            for line in _LAST:
                sys.stderr.write("%s\n" % line)
        sys.stderr.flush()

_STATE = [False]

def _state():
    """At the first failure, what its cause may be read from: the show of
    each sat, lte and nr, the neighbours and the counters of each
    guest, all asked at once, 8 s at most."""
    if _STATE[0]:
        return
    _STATE[0] = True
    said = {}

    def ask(name, args):
        try:
            said[name] = subprocess.run(
                CLOONIX + ["cli", NET] + args, capture_output=True, text=True,
                stdin=subprocess.DEVNULL, timeout=8).stdout.splitlines()[:40]
        except (OSError, subprocess.SubprocessError) as err:
            said[name] = [str(err)]
    ask("", ["dump", "commands"])
    asked = []
    for w in (l.split() for l in said.pop("")):
        if w[3:4] != ["add"] or len(w) < 6 or len(asked) >= 16:
            continue
        if w[4] in ("sat", "lte", "nr"):
            args = ["cnf", w[5], "show"]
        elif w[4] in ("cnt", "kvm"):
            args = ["ssh", w[5], "ip neigh; ip -s link show eth0"]
        else:
            continue
        asked.append(threading.Thread(target=ask, args=(w[5], args),
                                      daemon=True))
        asked[-1].start()
    for t in asked:
        t.join(9)
    with _OUT:
        for name in sorted(said):
            sys.stderr.write("  %s then:\n%s" % (name, "".join(
                "    %s\n" % l.rstrip() for l in list(said[name]))))
        sys.stderr.flush()


def failed(msg):
    """A check that does not hold: noted now with the step and the last
    commands, and the demo goes on with the rest; at its end every one is
    listed again, exit 1. What the rest cannot do without stops the demo
    with sys.exit() instead."""
    FAILED.append((_STEP[0], str(msg)))
    _STEP_FAILED[0] += 1
    _noted("FAILED in %s, the demo goes on:" % (_STEP[0] or "the demo"),
           msg)
    _state()

def _said(nodes):
    """Every failure listed once, one line each, which of nodes are still
    up."""
    _SAID[0] = True
    with _OUT:
        sys.stderr.write("%d check(s) of the demo failed, the first to read "
                         "first, a later one may come from it:\n"
                         % len(FAILED))
        for where, msg in FAILED:
            sys.stderr.write("  in %s: %s\n"
                             % (where or "the demo",
                                (msg.strip().splitlines() or [""])[0][:200]))
        sys.stderr.flush()
    up = [n for n in nodes if in_lst(n)]
    if up:
        sys.stderr.write("Still running: %s\n" % ", ".join(up))

def _at_exit():
    """A demo not run by guarded() that noted failures: listed, exit 1."""
    if FAILED and not _SAID[0]:
        _said(())
        sys.stdout.flush()
        sys.stderr.flush()
        os._exit(1)

atexit.register(_at_exit)

def guarded(main, nodes=()):
    """main(); a stop, by sys.exit(), an error of the cloonix client or of
    python, noted like a failure with its step and the last commands; every
    failure then listed with which of nodes are still up, exit 1.
    unavailable() and success go through as they are."""
    try:
        main()
    except SystemExit as stop:
        if stop.code == EXIT_UNAVAILABLE or \
           (stop.code in (None, 0) and not FAILED):
            raise
        if stop.code not in (None, 0):
            FAILED.append((_STEP[0], str(stop.code)))
            _noted("STOPPED in %s:" % (_STEP[0] or "the demo"), stop.code)
            _state()
    except Exception as err:
        what = str(err) if isinstance(err, RuntimeError) else \
            "a python error of the demo, %s: %s\n%s" % (
                type(err).__name__, err, traceback.format_exc().rstrip())
        FAILED.append((_STEP[0], what))
        _noted("STOPPED in %s:" % (_STEP[0] or "the demo"), what)
        _state()
    if not FAILED:
        return
    _said(nodes)
    raise SystemExit(1)

def toy_dir():
    """The toy whose client runs this demo (<toy>/bin beside <toy>/rootfs),
    None for a bundle."""
    client = os.environ.get("CLOONIX_CLIENT") or shutil.which("cloonix")
    if not client:
        return None
    top = os.path.dirname(os.path.dirname(os.path.realpath(client)))
    return top if os.path.isdir(os.path.join(top, "rootfs", "cloonix",
                                             "cloonfs")) else None

def needs_subuid():
    """Unavailable in a toy with a single uid mapping: setgroups is denied
    there, a daemon that drops its privileges dies."""
    top = toy_dir()
    if not top:
        return
    try:
        with open(os.path.join(top, "config", "idmap")) as f:
            if f.read().startswith("subuid"):
                return
    except OSError:
        pass
    unavailable("not possible in this toy: it has a single uid mapping, and "
                "the daemon of this demo drops its privileges.\n"
                "newuidmap and newgidmap on the host (package uidmap or "
                "shadow-utils), then the toy extracted again in another "
                "directory, give it a second one.")

def shared_dir(name):
    """(host path, the path the server names) of a directory both touch: a
    toy sees nothing of the host but its bulk, as /root/bulk_host."""
    top, bulk = toy_dir(), "/var/lib/cloonix/bulk"
    if not top:
        return ("/tmp/" + name, "/tmp/" + name)
    # the bulk that setup.sh gave to this toy, ~/cloonix_bulk on a host that
    # has no other
    try:
        with open(os.path.join(top, "config", "box.cnf")) as f:
            for w in map(str.split, f):
                if w[:1] == ["bind"] and w[2:] == ["/root/bulk_host"]:
                    bulk = w[1]
    except OSError:
        pass
    return (os.path.join(bulk, name), "/root/bulk_host/" + name)

def story(*args):
    if STORY:
        mark = MARK_FAILED if _STEP_FAILED[0] else ""
        with _OUT:
            for line in " ".join(str(a) for a in args).split("\n"):
                sys.stdout.write("#story# %s%s\n"
                                 % (mark if line.strip() else "", line))
            sys.stdout.flush()

def hold(seconds=None):
    """A proof stays in the Comments panel a moment; a terminal shows
    commands only and waits for nothing."""
    if not STORY:
        return
    story()
    time.sleep(HOLD if seconds is None else min(seconds, HOLD))
    story()

def voice_seconds(text):
    """How long the clip of a phrase of demos/voice speaks, a little over,
    a capital spelled (T C P, UDP) slower than a letter of a word:
    check_demos.py compares it with the clips."""
    return (1.8 + len(text) / 18.0 + text.count(". ") + 0.08 *
            sum(len(w) for w in re.findall(r"\b[A-Z]{1,5}\b", text)))

def _voice():
    """{None: opening, n: act n} in seconds, the clips of this demo in
    demos/voice; empty off the Demo panel or in a fast run."""
    if not (STORY and HOLD and getattr(DEMO, "__file__", None)):
        return {}
    here = os.path.abspath(DEMO.__file__)
    keys = ("%s/%s" % (os.path.basename(os.path.dirname(here)),
                       os.path.basename(here)), os.path.basename(here))
    out = {}
    try:
        with open(os.path.join(os.path.dirname(os.path.dirname(
                os.path.abspath(__file__))), "voice")) as f:
            for ln in f:
                w = ln.split(None, 3)
                if len(w) < 2 or w[0] not in keys:
                    continue
                if w[1] == "act" and len(w) == 4 and w[2].isdigit():
                    out[int(w[2])] = voice_seconds(w[3].strip())
                else:
                    out[None] = voice_seconds(ln.split(None, 1)[1].strip())
    except OSError:
        pass
    return out

VOICE = _voice()
# when the clip the Demo panel is playing ends: an act waits for it
_VOICE_END = [T_START + VOICE.get(None, 0)]

def step(msg):
    _STEP[0] = msg
    _STEP_FAILED[0] = 0
    act = re.match(r"acts?\s+(\d+)\b", msg, re.I)
    if time.time() - T_START > 1:
        hold()
        if act and VOICE:
            time.sleep(max(0, _VOICE_END[0] - time.time()))
    story("[%5.1fs] %s" % (time.time() - T_START, msg))
    if act and int(act.group(1)) in VOICE:
        # said once, as the Demo panel does for a step named again
        _VOICE_END[0] = time.time() + VOICE.pop(int(act.group(1)))

def show(line):
    """Print a cloonix command exactly as it can be typed by hand.

    Every command this demo gives the server is printed here as it runs, so
    the demo is also a transcript: any line below can be pasted into a
    terminal as it stands. A demo is read at least as often as it is run,
    and the commands are the thing being read.
    """
    _LAST.append(line)
    with _OUT:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()

# A command of a demo inside a guest lasts seconds, 120 s at the most
# (sensors.py): past SSH_HANG it hangs.
SSH_HANG = 180
# What the guest does then: its processes, the state of each and where it
# waits, its radios as the agent sees them, its queues.
HANG_LOOK = ("ps -eo pid,stat,wchan:32,etime,args 2>/dev/null | tail -n 25; "
             "cat /run/cloonix_wifi 2>/dev/null; "
             "tc -s qdisc show 2>/dev/null | head -n 20")

def words_of(line):
    """The words of a line as bash splits them: in double quotes a
    backslash keeps only $ ` " and itself, in single quotes nothing; shlex
    keeps the backslash before a $, bash does not."""
    words, cur, has, i, n = [], [], False, 0, len(line)
    while i < n:
        c = line[i]
        if c in " \t":
            if has:
                words.append("".join(cur))
                cur, has = [], False
        elif c == "\\" and i + 1 < n:
            cur.append(line[i + 1])
            has = True
            i += 1
        elif c == "'":
            end = line.find("'", i + 1)
            if end < 0:
                raise ValueError("no closing quotation: %s" % line)
            cur.append(line[i + 1:end])
            has, i = True, end
        elif c == '"':
            i += 1
            while i < n and line[i] != '"':
                if line[i] == "\\" and i + 1 < n and line[i + 1] in '$`"\\':
                    i += 1
                cur.append(line[i])
                i += 1
            if i >= n:
                raise ValueError("no closing quotation: %s" % line)
            has = True
        else:
            cur.append(c)
            has = True
        i += 1
    if has:
        words.append("".join(cur))
    return words

def run(text, check=True, quiet=False, hang=SSH_HANG):
    """Give the server the commands of text, one a line, in turn.

    A line is written as it is typed by hand, the word cloonix first, the
    net {NET} of an f-string, the net this demo was given. It is split as
    bash splits it, so what is printed and what is run cannot drift apart;
    a line beginning with # is a comment. A refused line stops
    the demo with the words of the server, unless check=False; an ssh line
    lasting past hang seconds hangs, what its guest does then on stderr
    (an install or a first extraction inside a kvm gets a longer hang).
    The run of the last line is returned.
    """
    r = None
    for line in text.strip().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if not quiet:
            show(line)
        words = words_of(line)
        cli_at = words.index("cli") if "cli" in words else 0
        guest = words[cli_at + 3] if (cli_at and len(words) > cli_at + 3 and
                                      words[cli_at + 2] == "ssh") else None
        try:
            r = subprocess.run(CLOONIX + words[1:], capture_output=True,
                               text=True, stdin=subprocess.DEVNULL,
                               timeout=hang if guest else None)
        except subprocess.TimeoutExpired:
            # the guest looked at in the net of the line, c2c's leaves too
            _hang_said(guest, line, hang, words[cli_at + 1])
            r = subprocess.CompletedProcess(words, 124, "", "no end after "
                                            "%d s" % hang)
        if check and r.returncode:
            sys.exit("%s\n  -> %s" % (line, (r.stderr or r.stdout).strip()
                                      or "refused, no word from the server"))
    return r

def wait_said(line, word, secs, every=2):
    """Run the cloonix command of line every few seconds until its output
    holds word: (True, the output), or (False, the last output) after secs.
    Printed once, run quietly after."""
    show(line)
    end = time.time() + secs
    while True:
        r = run(line, check=False, quiet=True)
        out = r.stdout + r.stderr
        if word in out:
            return True, out
        if time.time() >= end:
            return False, out
        time.sleep(every)

def capture(line, secs, during=None):
    """The output lines of a cloonix command that does not end by itself, a
    sniff, and its stderr: once the sniff says it is waiting, during() if
    given, then secs seconds. Printed as it starts."""
    show(line)
    p = subprocess.Popen(CLOONIX + words_of(line)[1:],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         text=True, stdin=subprocess.DEVNULL)
    lines, errs, ready = [], [], threading.Event()
    def drain():
        for got in p.stdout:
            lines.append(got.rstrip("\n"))
            if got.startswith("# waiting"):
                ready.set()
        ready.set()
    readers = [threading.Thread(target=drain, daemon=True),
               threading.Thread(target=lambda: errs.extend(p.stderr),
                                daemon=True)]
    for t in readers:
        t.start()
    ready.wait(15)
    if during:
        during()
    time.sleep(secs)
    p.terminate()
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
    for t in readers:
        t.join(2)
    return list(lines), "".join(errs)

def sniffed(line, do_it, settle=2.0):
    """What the sniff of line, --bytes, caught while do_it() ran, then
    settle seconds: {"out": what do_it gave, "count": the packets, "frames":
    their bytes, "data": all of them end to end}; None when the sniff never
    said it was waiting. Printed as it starts."""
    show(line)
    p = subprocess.Popen(CLOONIX + words_of(line)[1:],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         text=True, stdin=subprocess.DEVNULL)
    frames, ready, live = [], threading.Event(), []
    def drain():
        for got in p.stdout:
            if got.startswith("# waiting"):
                live.append(1)
                ready.set()
            elif got.startswith("pkt "):
                pkt = parse_bytes_line(got)
                if pkt:
                    frames.append(pkt["data"])
        ready.set()
    reader = threading.Thread(target=drain, daemon=True)
    reader.start()
    ready.wait(15)
    if not live:
        p.terminate()
        story("      could not sniff: %s" % line)
        return None
    time.sleep(1.0)
    del frames[:]
    out = do_it()
    time.sleep(settle)
    p.terminate()
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
    reader.join(2)
    return {"out": out, "count": len(frames), "frames": list(frames),
            "data": b"".join(frames)}

def _hang_said(node, what, timeout, net=None):
    """What a guest does when a command in it has no end, to stderr."""
    look = _ssh_run(node, HANG_LOOK, 20, net)
    with _OUT:
        sys.stderr.write("%s -> no end after %d s, %s:\n"
                         % (what, timeout, node))
        for line in (look.stdout if look else "no answer in 20 s either"
                     ).splitlines():
            sys.stderr.write("    %s\n" % line)
        sys.stderr.flush()

def _ssh_run(node, cmd, timeout, net=None):
    """the run of one command in a guest, None if it outlasts timeout"""
    try:
        return subprocess.run(CLOONIX + ["cli", net or NET, "ssh", node, cmd],
                              capture_output=True, text=True,
                              stdin=subprocess.DEVNULL, timeout=timeout)
    except subprocess.TimeoutExpired:
        return None

def shell_dq(cmd):
    """cmd in double quotes as a shell takes it back: a quote, a $, a
    backquote escaped, and a backslash the shell would eat; a \\n of printf
    stays as it reads."""
    cmd = re.sub(r'\\(?=[\\"$`])', r'\\\\', cmd)
    return '"%s"' % re.sub(r'(["$`])', r'\\\1', cmd)

def ssh(node, cmd, check=True, timeout=SSH_HANG):
    """One shell command inside a guest.

    Its own function rather than a run() line because the command is a
    single argument full of spaces and quotes: quoting it into a line and
    splitting it back would corrupt it. So the line is printed for reading
    and the argument vector is built straight from cmd. Past timeout what
    the guest does goes to stderr, then it is an error, or "" unchecked.
    """
    show("cloonix cli %s ssh %s %s" % (NET, node, shell_dq(cmd)))
    r = _ssh_run(node, cmd, timeout)
    if r is None:
        _hang_said(node, cmd, timeout)
        if check:
            raise RuntimeError("%s: %s -> no end after %d s"
                               % (node, cmd, timeout))
        return ""
    if check and r.returncode:
        raise RuntimeError("%s: %s -> %s"
                           % (node, cmd,
                              (r.stderr or r.stdout).strip() or "no output"))
    return r.stdout

def put(node, path, text):
    """Write a file into a guest with printf.

    printf reads its first argument as a FORMAT: a % is a conversion, a
    quote ends the shell argument, and a backslash is an escape printf acts
    on. So backslashes are doubled FIRST and only then are real newlines
    turned into the escape printf turns back.
    """
    if "'" in text or "%" in text:
        raise RuntimeError("%s cannot be written with printf as it stands"
                           % path)
    escaped = text.replace("\\", "\\\\").replace("\n", "\\n")
    ssh(node, "printf '%s' > %s" % (escaped, path))

def in_lst(name):
    """Is this name in what the server lists? By hand:

      cloonix cli <net> dump commands
    """
    return name in run("cloonix cli %s dump commands" % NET,
                       quiet=True, check=False).stdout.split()

def agent_up(node):
    """Does the server see the agent of this guest answer? Its ping_ok in:

      cloonix cli <net> dump json
    """
    r = subprocess.run(CLOONIX + ["cli", NET, "dump", "json"],
                       capture_output=True, text=True, stdin=subprocess.DEVNULL)
    try:
        topo = json.loads(r.stdout)
    except ValueError:
        return False
    for guest in (topo.get("kvm") or []) + (topo.get("cnt") or []):
        if guest.get("name") == node:
            return bool(guest.get("ping_ok"))
    return False

def answers(node):
    """Is this guest answering yet? Its agent up first, then by hand:

      cloonix cli <net> ssh <node> "echo yes"

    no byte pipe asked of an agent still booting, none left to it either.
    """
    if not agent_up(node):
        return False
    r = run('cloonix cli %s ssh %s "echo yes"' % (NET, node), quiet=True, check=False)
    return "yes" in r.stdout

def wait_exists(name, timeout=20):
    end = time.time() + timeout
    while time.time() < end:
        if in_lst(name):
            return True
        time.sleep(0.2)
    return False

def wait_answer(node, timeout=90):
    end = time.time() + timeout
    while time.time() < end:
        if answers(node):
            return
        time.sleep(0.2)
    raise RuntimeError("%s never answered ssh" % node)

def in_parallel(fn, items, what):
    results = {}

    def one(item):
        try:
            results[item] = fn(item)
        except (Exception, SystemExit) as err:          # noqa: BLE001
            results[item] = err
    threads = [threading.Thread(target=one, args=(i,)) for i in items]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    bad = [i for i in items
           if isinstance(results[i], (Exception, SystemExit))]
    if bad:
        # a refusal of run() stops the demo, its words kept
        if isinstance(results[bad[0]], SystemExit):
            raise results[bad[0]]
        raise RuntimeError("%s failed for %s: %s"
                           % (what, ", ".join(str(i) for i in bad),
                              results[bad[0]]))
    return results

def check_net():
    r = run("cloonix cli %s dump commands" % NET, check=False)
    if r.returncode:
        unavailable("no answer from a cloonix net called '%s'.\n"
                 "  the client said: %s\n"
                 "  start it:\ncloonix start %s"
                 % (NET, (r.stderr + r.stdout).strip() or "nothing", NET))

def fetch_hint(image):
    """How a container image is fetched and built: <subject>_trixie in
    vm_create/cnt_kvm_demo, a distribution in vm_create/cnt_kvm."""
    demo = image.endswith("_trixie")
    return ("  fetch it:\n"
            "cloonix get %s\n"
            "  or build it:\n"
            "cd vm_create/%s && ./cnt_%s.sh"
            % (image, "cnt_kvm_demo" if demo else "cnt_kvm", image))

def kvm_fetch_hint(image):
    """How a qcow2 is fetched and built: <subject>_trixie.qcow2 in
    vm_create/cnt_kvm_demo, a distribution in vm_create/cnt_kvm."""
    name = image[:-len(".qcow2")] if image.endswith(".qcow2") else image
    demo = name.endswith("_trixie")
    return ("  fetch it:\n"
            "cloonix get %s.qcow2\n"
            "  or build it:\n"
            "cd vm_create/%s && ./kvm_%s.sh"
            % (name, "cnt_kvm_demo" if demo else "cnt_kvm", name))

def choose_rootfs():
    said = ""
    if len(DEMO.ROOTFS_CHOICES) == 1:
        need_image(DEMO.ROOTFS_CHOICES[0])
    for cand in DEMO.ROOTFS_CHOICES:
        r = run("cloonix cli %s add cnt probe_img eth=1 %s" % (NET, cand), check=False)
        ok = (r.returncode == 0) and wait_exists("probe_img", 20)
        run("cloonix --wait 0.3 cli %s del probe_img" % NET, check=False)
        if ok:
            return cand
        said = (r.stdout + r.stderr).strip() or "nothing"
    unavailable("the server would not start a container on %s.\n"
             "  it said: %s\n%s"
             % (" or ".join(DEMO.ROOTFS_CHOICES), said,
                fetch_hint(DEMO.ROOTFS_CHOICES[0])))

def in_bulk(image):
    """A qcow2 for a kvm, else the image of a container; the net answers, or
    the demo cannot run here."""
    r = run(f"cloonix cli {NET} dump images", check=False)
    if r.returncode:
        unavailable("no answer from a cloonix net called '%s'.\n"
                    "  the client said: %s\n  start it:\ncloonix start %s"
                    % (NET, (r.stderr + r.stdout).strip() or "nothing", NET))
    for line in r.stdout.splitlines():
        w = line.split()
        if len(w) >= 2 and (
                (w[0] == "qcow2" and w[1] == image) or
                (w[0] in ("cnt", "targz") and w[1] == image) or
                (w[0] == "tar.gz" and w[1] == image + ".tar.gz")):
            return True
    return False

def need_image(image):
    """The image is in bulk, or fetched there when the net is of this machine,
    or the demo cannot run here and says where to get it. self_rootfs, the
    root of a toy, is always there."""
    if image == "self_rootfs" or in_bulk(image):
        return
    if re.search(r"\| %s +127\." % re.escape(NET),
                 run("cloonix list 0", quiet=True, check=False).stdout):
        show("cloonix get %s" % image)
        subprocess.run(CLOONIX + ["get", image], stdin=subprocess.DEVNULL)
        if in_bulk(image):
            return
    unavailable("%s is not in /var/lib/cloonix/bulk.\n%s"
                % (image, kvm_fetch_hint(image) if image.endswith(".qcow2")
                   else fetch_hint(image)))

def erase_net(net=None):
    """Erase every object of the net: a demo starts on an empty canvas.

    del all is answered once the server has removed everything; the topology
    is then read, and must say so.
    """
    _CAPTURABLE.clear()
    net = net or NET
    def empty():
        r = subprocess.run(CLOONIX + ["cli", net, "dump", "topo"],
                           capture_output=True, text=True,
                           stdin=subprocess.DEVNULL)
        return r.returncode == 0 and "(no objects)" in r.stdout
    if empty():
        return
    show("cloonix cli %s del all" % net)
    subprocess.run(CLOONIX + ["cli", net, "del", "all"], capture_output=True,
                   text=True, stdin=subprocess.DEVNULL)
    end = time.time() + 60
    while time.time() < end:
        if empty():
            time.sleep(0.2)
            return
        time.sleep(0.2)
    sys.exit("could not erase the net %s.\n"
             "  clear it by hand:  cloonix cli %s del all" % (net, net))

def eth_spec(node):
    """One "s" per interface, all sniffable. Taken from WIRING so an
    interface added there cannot be forgotten here."""
    return "eth=%d" % len(DEMO.WIRING[node])

def create(name, rootfs):
    last = ""
    for _ in range(12):
        r = run("cloonix cli %s add cnt %s %s %s"
                % (NET, name, eth_spec(name), rootfs), check=False)
        last = (r.stdout + r.stderr).strip()
        if r.returncode == 0 and wait_exists(name):
            return
        if r.returncode == 0:
            last = "the add was taken and %s never appeared" % name
        time.sleep(0.5)
    raise RuntimeError("%s was never created. The server said: %s"
                       % (name, last or "nothing at all"))

def address(node):
    for num, _lan, addr in DEMO.WIRING[node]:
        if addr:
            ssh(node, "ip addr add %s dev eth%d" % (addr, num))
        ssh(node, "ip link set dev eth%d up" % num)
    if node in DEMO.GATEWAY and DEMO.GATEWAY[node]:
        ssh(node, "ip route add default via %s" % DEMO.GATEWAY[node])

def tools_present(node, *tools):
    for t in tools:
        r = run('cloonix cli %s ssh %s "command -v %s"' % (NET, node, t), check=False)
        if r.returncode:
            first = DEMO.ROOTFS_CHOICES[0]
            if first == "self_rootfs":
                raise RuntimeError("%s has no %s: the root of this toy lacks "
                                   "it, a fault of its build, "
                                   "toy_targz/lib/special_needs.py" % (node, t))
            unavailable("%s has no %s: this is not the %s image.\n%s"
                     % (node, t, first, fetch_hint(first)))

def cable_all():
    """A refused plug stops the demo there, with the reason of the server:
    a machine off its lan fails every check minutes later."""
    for node in DEMO.ALL:
        for num, lan, _ in DEMO.WIRING[node]:
            r = run("cloonix cli %s plug %s eth%d %s" % (NET, node, num, lan), check=False)
            if r.returncode:
                sys.exit("plug %s eth%d %s refused, the machines cannot be "
                         "cabled. The server said: %s"
                         % (node, num, lan,
                            (r.stdout + r.stderr).strip() or "nothing"))

def build(rootfs):
    """The seven steps every demo shares: check, image, erase, place,
    create, wait, cable, address. What differs between demos is what they
    do AFTER their machines are addressed."""
    in_parallel(lambda n: create(n, rootfs), list(DEMO.ALL), "add cnt")
    for name in DEMO.ALL:
        wait_answer(name)
    cable_all()
    in_parallel(address, list(DEMO.ALL), "address")

def parse_bytes_line(line):
    f = line.split()
    if len(f) < 5:
        return None
    try:
        return {"nb": int(f[1]), "when": float(f[2]),
                "data": bytes(int(x, 16) for x in f[4:])}
    except ValueError:
        return None

_CAPTURABLE = set()

def capturable(node, num):
    """An interface is born not capturable: cnf <node> eth<num> sniff=on,
    once; num None for an item of one interface, cnf <tap> sniff=on."""
    if (node, num) not in _CAPTURABLE:
        cli("cnf", node, *(() if num is None else ("eth%d" % num,)),
            "sniff=on")
        _CAPTURABLE.add((node, num))

class Tap:
    """One subscription with one filter, counting what got through it; num
    None for an item of one interface."""

    def __init__(self, node, num, filt=""):
        capturable(node, num)
        self.node, self.filt = node, filt
        self.itf = "" if num is None else " eth%d" % num
        self.live = False
        self.lock = threading.Lock()
        self.count = 0
        line = ("cloonix cli %s sniff %s%s --bytes %s"
                % (NET, node, self.itf, filt)).rstrip()
        show(line)
        self.proc = subprocess.Popen(CLOONIX + words_of(line)[1:],
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, text=True,
                                     bufsize=1)
        self.ready_evt = threading.Event()
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live = True
                self.ready_evt.set()
                continue
            if not line.startswith("pkt "):
                continue
            if parse_bytes_line(line):
                with self.lock:
                    self.count += 1
        self.ready_evt.set()

    def ready(self, timeout=15):
        self.ready_evt.wait(timeout)
        if not self.live:
            err = self.proc.stderr.read() if self.proc.stderr else ""
            story("      could not sniff %s%s with %r: %s"
                  % (self.node, self.itf, self.filt,
                     err.strip() or "no answer"))
        return self.live

    def clear(self):
        with self.lock:
            self.count = 0

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()

def count_on(node, num, filt, do_it, settle=2.0):
    """How many packets matching filt cross one interface while do_it runs."""
    tap = Tap(node, num, filt)
    if not tap.ready():
        tap.stop()
        return None
    time.sleep(1.0)
    tap.clear()
    out = do_it()
    time.sleep(settle)
    with tap.lock:
        n = tap.count
    tap.stop()
    return {"out": out, "count": n}

def module_on_host(node, mod):
    """Is a kernel module loaded on the host, seen from inside a container.

    A container run by an ordinary user cannot load a module -- it is not
    root in the initial namespace -- but it uses one already loaded on the
    host, which shows up as /sys/module/<name>. The name there has
    underscores where modprobe takes either, so both are tried. This is the
    same rule as kvm: the host loads it, cloonix uses it. mod is a
    HOST_MODULES entry, its name first, then any modprobe parameter.
    """
    mod = mod.split()[0]
    for name in dict.fromkeys((mod, mod.replace("-", "_"))):
        if ssh(node, "test -d /sys/module/%s && echo yes" % name,
               check=False).strip() == "yes":
            return True
    return False

def need_host_modules(node, mods):
    """Stop the demo, unavailable here, when a module it needs is not loaded
    on the host: a container cannot load one. demo_test.py reads HOST_MODULES
    and skips."""
    missing = [m for m in mods if not module_on_host(node, m)]
    if missing:
        unavailable(modules_warning(missing))

def modules_warning(missing):
    """What to do about kernel modules not loaded on the host."""
    bar = "!" * 72
    return ("%s\nWARNING: the kernel module(s) %s, not loaded on the host. A "
            "container cannot\nload a module; on the host, once per boot:\n"
            "%s\nthen play the demo again.\n%s"
            % (bar, ", ".join(m.split()[0] for m in missing),
               "\n".join("sudo modprobe %s" % m for m in missing), bar))

FRRINIT = "/usr/lib/frr/frrinit.sh"

def frr_setup(node, daemons, conf, modules=()):
    """Write /etc/frr of one node, start frr, wait for the last daemon named.
    The daemons stay root, a container having no frr user of the host map.
    A module <daemon>_<name> (pathd_pcep) is loaded by its daemon."""
    names = ["zebra"] + [d for d in daemons if d != "zebra"]
    lines = ["%s=yes" % d for d in names] + ["vtysh_enable=yes"]
    lines += ['%s_options="-A 127.0.0.1 -u root -g root%s"'
              % (d, "".join(" -M %s" % m for m in modules
                            if m.split("_")[0] == d))
              for d in names + ["mgmtd", "staticd"]]
    ssh(node, "mkdir -p /etc/frr /var/log/frr /var/lib/frr /var/tmp/frr")
    # root needs no password: vtysh then skips PAM, which refuses it in an
    # interactive shell of the container.
    ssh(node, "printf 'service integrated-vtysh-config\\n"
              "username root nopassword\\n' > /etc/frr/vtysh.conf")
    ssh(node, "printf '%s\\n' > /etc/frr/daemons" % "\\n".join(lines))
    ssh(node, "printf '%s\\n' > /etc/frr/frr.conf" % conf.replace("\n", "\\n"))
    ssh(node, "grep -q '^frrvty:.*root' /etc/group || "
              "sed -i '/^frrvty:/ s/$/,root/' /etc/group; true")
    ssh(node, "chmod 640 /etc/frr/frr.conf /etc/frr/daemons /etc/frr/vtysh.conf")
    ssh(node, "rm -rf /run/frr; mkdir -p /run/frr; chmod 755 /run/frr")
    ssh(node, "%s start </dev/null >/dev/null 2>&1" % FRRINIT)
    ssh(node, "for i in $(seq 1 20); do pgrep -x %s >/dev/null && exit 0; "
              "sleep 1; done; echo %s did not start, see /var/log/syslog; exit 1"
              % (names[-1], names[-1]))
    # frr.conf applied and checked: under load the daemons can come up after
    # frrinit has run vtysh -b, and watchfrr restarts them empty.
    marker = next((l.strip() for l in conf.split("\n")
                   if l.startswith("router ")), None)
    if marker:
        ssh(node, "for i in $(seq 1 30); do vtysh -b >/dev/null 2>&1; "
                  "vtysh -c 'show running-config' 2>/dev/null | "
                  "grep -qF '%s' && exit 0; sleep 1; done; "
                  "echo 'frr.conf not applied, see /var/log/syslog'; exit 1"
                  % marker)

class Grab(Tap):
    """A Tap that also keeps the frames."""

    def __init__(self, node, num, filt=""):
        self.frames = []
        Tap.__init__(self, node, num, filt)

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live = True
                self.ready_evt.set()
                continue
            pkt = parse_bytes_line(line) if line.startswith("pkt ") else None
            if pkt:
                with self.lock:
                    self.count += 1
                    self.frames.append(pkt["data"])
        self.ready_evt.set()

def grab_on(node, num, filt, do_it, settle=2.0):
    """count_on, with the frames that crossed, and their bytes end to end."""
    tap = Grab(node, num, filt)
    if not tap.ready():
        tap.stop()
        return None
    time.sleep(1.0)
    out = do_it()
    time.sleep(settle)
    with tap.lock:
        got = {"out": out, "count": tap.count, "frames": list(tap.frames),
               "data": b"".join(tap.frames)}
    tap.stop()
    return got

def reached(out):
    # A ping that lost nothing. The leading space matters: it stops the
    # "0% packet loss" hidden inside "100% packet loss" from matching.
    return " 0% packet loss" in out

def cut_off(out):
    # A ping that got nothing back -- a broken path.
    return "100% packet loss" in out

def item_show(name):
    """cnf show of a sat or an lte: its lines by their first word."""
    r = run("cloonix cli %s cnf %s show" % (NET, name), check=False)
    return dict((l.split()[0], l) for l in r.stdout.splitlines() if l.split())

def field(line, key):
    m = re.search(r"\b%s=(\S+)" % key, line or "")
    return m.group(1) if m else "?"

def num(line, key):
    """A counter of a show line, 0 when the line has none."""
    v = field(line, key)
    try:
        return float(v)
    except ValueError:
        return 0

def pings(src, dst, count=5, interval=1, extra=""):
    """count pings of src to dst, a name of ADDR: the loss in percent, the
    round trips in ms, its summary in the Comments panel."""
    out = ssh(src, "ping -c %d -i %s -W 4 %s%s"
              % (count, interval, extra + " " if extra else "",
                 DEMO.ADDR[dst]), check=False)
    story()
    for line in out.splitlines()[-3:]:
        story("      " + line)
    story()
    loss = re.search(r"(\d+)% packet loss", out)
    return (int(loss.group(1)) if loss else 100,
            [float(m) for m in re.findall(r"time=([\d.]+) ms", out)])

def median(vals):
    return sorted(vals)[len(vals) // 2] if vals else None

def iperf_idle(server):
    """iperf3 -s takes one test at a time: a client there before the last
    one has closed, its end late on a slow path, is refused."""
    for _ in range(40):
        if not ssh(server, "ss -tnH state connected exclude time-wait "
                           "sport = 5201", check=False).strip():
            return
        time.sleep(0.5)

def place():
    for name, (x, y) in DEMO.LAYOUT.items():
        run("cloonix --wait 0.3 cli %s cnf %s x=%s y=%s"
            % (NET, name, x, y), check=False)
    for (name, num), deg in DEMO.ETHS.items():
        run("cloonix --wait 0.3 cli %s cnf %s %s angle=%s"
            % (NET, name, num, deg), check=False)

def trace(fmt, *a):
    if TRACE:
        story("       . " + (fmt % a if a else fmt))

def cli(*args, **kw):
    """Without ack, a command not done raises with the words of the client,
    unless check=False; with ack, the caller bounds the wait and takes what
    comes."""
    ack = kw.get("ack")
    cmd = list(CLOONIX)
    if ack is not None:
        cmd += ["--wait", str(ack)]
    a = [str(x) for x in args]
    cmd += ["cli", NET, a[0]] + a[1:]
    if not kw.get("quiet"):
        show("cloonix %scli %s %s"
             % ("" if ack is None else "--wait %s " % ack,
                NET, " ".join(a)))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode and ack is None and kw.get("check", True):
        raise RuntimeError("cloonix cli %s %s -> %s"
                           % (NET, " ".join(a), (r.stderr + r.stdout).strip()
                              or "exit %d" % r.returncode))
    return r

def create_cnt(node, rootfs):
    """Create one container with the full ack, so a refusal is seen.

    Retried: a name of the previous run may still be in teardown.
    """
    last = ""
    for attempt in range(12):
        r = cli("add", "cnt", node, eth_spec(node), rootfs, check=False)
        if r.returncode == 0:
            if attempt:
                trace("%s created on attempt %d", node, attempt + 1)
            return
        last = (r.stdout + r.stderr).strip()
        time.sleep(0.5)
    raise RuntimeError("%s was never created. The server said: %s"
                       % (node, last or "nothing at all"))

def net_answers():
    """(True, "") when the net answers, else (False, what the client said)."""
    r = cli("dump", "commands", check=False)
    return r.returncode == 0, (r.stderr + r.stdout).strip()

def wait_ready(node, timeout=90):
    end = time.time() + timeout
    while time.time() < end:
        if not agent_up(node):
            time.sleep(0.2)
            continue
        r = subprocess.run(CLOONIX + ["cli", NET, "ssh", node, "echo ready"],
                           capture_output=True, text=True,
                           stdin=subprocess.DEVNULL)
        if r.returncode == 0:
            trace("%s answers after %.1fs", node,
                  timeout - (end - time.time()))
            return
        time.sleep(0.2)
    raise RuntimeError("%s never answered" % node)
