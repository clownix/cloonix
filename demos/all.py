#!/usr/bin/env python3
"""all - every demo of the Demo picker in a row, stopping at the first problem.

    ./all.py [net]              the net defaults to nemo

Plays the demos listed in demos/packages, the list of the Demo picker of
the canvas, in its order: each erases the net, builds its network, proves
it and leaves it up until the next one erases it. The first demo that does
not end well stops the run, its network left as it is for inspection: one
that fails, or one that cannot run here (exit EXIT_UNAVAILABLE: its image
absent, a kernel module missing on the host, a toy).
Before the first demo, what can be known at once is checked for all of
them: the kernel modules (HOST_MODULES) and the other nets a demo drives
beside the net (OTHER_NETS, fido and mito for c2c.py); one report lists
every one missing and the run does not start.
Nobody has to press a key: a demo that would wait for one goes on by
itself.
Each demo is printed first as the line that plays it alone.

Image: those of each demo
"""
import ast
import os
import re
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    EXIT_UNAVAILABLE, NET, check_net, erase_net, modules_warning, run, show,
    story)

# demo_test.py and check_demos.py: this one plays the others, needs no image
PLAYS_THE_PACKAGES = True
ME = "all.py"
# A check: no pause for a reader in the demos played, none between them,
# unless the caller sets CLOONIX_DEMO_FAST=0.
FAST = os.environ.get("CLOONIX_DEMO_FAST", "1") == "1"
END_PAUSE = 0 if FAST else 5

def demos_dir():
    """Where packages and the demos are: beside this file, or, run from the
    copy the Demo panel writes into /tmp, the demos of the installation."""
    for d in (_HERE, os.environ.get("CLOONIX_DEMO_DIR", ""),
              "/usr/share/cloonix/demos"):
        if d and os.path.isfile(os.path.join(d, "packages")):
            return d
    sys.exit("no demos/packages beside %s, in CLOONIX_DEMO_DIR or in "
             "/usr/share/cloonix/demos" % _HERE)

DIR = demos_dir()

def listed():
    """[(package title, demo, line)] of demos/packages, all.py left out."""
    out, title = [], ""
    with open(os.path.join(DIR, "packages")) as f:
        for ln in f:
            if not ln.strip() or ln.startswith("#"):
                continue
            word = ln.split(None, 1)
            if word[0].isdigit():
                title = ln.strip()
            elif word[0].endswith(".py") and word[0] != ME:
                out.append((title, word[0],
                            word[1].strip() if len(word) > 1 else ""))
    return out

def needs_of(demo):
    """(kernel modules, other nets) a demo needs, read from its source:
    HOST_MODULES and the names given to opening() in the demos of a toy,
    OTHER_NETS."""
    try:
        with open(os.path.join(DIR, demo)) as f:
            tree = ast.parse(f.read())
    except (OSError, SyntaxError):
        return [], []
    mods, nets = [], []
    for n in ast.walk(tree):
        if isinstance(n, ast.Assign):
            names = [t.id for t in n.targets if isinstance(t, ast.Name)]
            into = mods if "HOST_MODULES" in names else \
                nets if "OTHER_NETS" in names else None
            if into is not None:
                into += [c.value for c in ast.walk(n.value)
                         if isinstance(c, ast.Constant) and
                         isinstance(c.value, str)]
        elif isinstance(n, ast.Call) and isinstance(n.func, ast.Name) and \
                n.func.id == "opening":
            mods += [a.value for a in n.args
                     if isinstance(a, ast.Constant) and isinstance(a.value, str)]
    return mods, nets

def server_here():
    """The server of the net runs on this machine: a loopback address in the
    configuration of the client. Its /sys/module is then the host's."""
    client = os.environ.get("CLOONIX_CLIENT") or shutil.which("cloonix")
    if not client:
        return False
    cfg = os.path.join(os.path.dirname(os.path.realpath(client)),
                       "cloonix_config.py")
    try:
        with open(cfg) as f:
            txt = f.read()
    except OSError:
        return False
    net = re.search(r"CLOONIX_NET:\s*%s\s*\{([^}]*)\}" % re.escape(NET), txt)
    ip = re.search(r"cloonix_ip\s+(\S+)", net.group(1)) if net else None
    return bool(ip) and ip.group(1).startswith("127.")

def builtin_modules():
    """The modules built in the running kernel: no /sys/module for some."""
    try:
        with open("/lib/modules/%s/modules.builtin" % os.uname().release) as f:
            return {os.path.basename(l.strip())[:-3].replace("-", "_")
                    for l in f if l.strip().endswith(".ko")}
    except OSError:
        return set()

def modules_missing(demos):
    """{module: [demos]} of the modules not loaded on the host, a module
    being the first word of a HOST_MODULES entry, its parameters after."""
    out = {}
    if not (server_here() and os.path.isdir("/sys/module")):
        return out
    builtin = builtin_modules()
    for _, demo, _ in demos:
        for m in needs_of(demo)[0]:
            name = m.split()[0].replace("-", "_")
            if name not in builtin and not os.path.isdir("/sys/module/" + name):
                out.setdefault(m, []).append(demo)
    return out

def nets_missing(demos):
    """{net: [demos]} of the other nets that do not answer."""
    want = {}
    for _, demo, _ in demos:
        for net in needs_of(demo)[1]:
            want.setdefault(net, []).append(demo)
    return {net: ds for net, ds in want.items()
            if run("cloonix cli %s dump commands" % net, check=False).returncode}

def nets_warning(missing):
    """What to do about other nets not answering."""
    bar = "!" * 72
    return ("%s\nWARNING: the cloonix net(s) %s, not answering. Start them "
            "before\nthe all demo, from a bundle or as toys of their own:\n"
            "%s\nthen play the all demo again.\n%s"
            % (bar, ", ".join(missing),
               "\n".join("cloonix start %s" % n for n in missing), bar))

def stop_before(demos):
    """Every module and net missing for the demos, in one report, before
    the first demo: the run would stop at the first of them, later."""
    report = []
    for missing, warning in ((modules_missing(demos), modules_warning),
                             (nets_missing(demos), nets_warning)):
        if missing:
            report.append(warning(sorted(missing)))
            report += ["%s: %s" % (k, ", ".join(ds))
                       for k, ds in sorted(missing.items())]
    if report:
        sys.stderr.write("\n".join(report) + "\n")
        sys.exit(EXIT_UNAVAILABLE)

def play(demo):
    """One demo as the Demo panel plays it, keys not awaited: its commands
    to the console, its history to the Comments panel, its refusal to the
    error output. Its exit code."""
    env = dict(os.environ)
    env.pop("CLOONIX_DEMO_KEY", None)
    env["CLOONIX_DEMO_FAST"] = "1" if FAST else "0"
    return subprocess.run([sys.executable, os.path.join(DIR, demo), NET],
                          stdin=subprocess.DEVNULL, env=env).returncode

def main():
    demos = listed()
    if not demos:
        sys.exit("no demo in %s" % os.path.join(DIR, "packages"))
    check_net()
    stop_before(demos)
    erase_net()
    for n, (title, demo, line) in enumerate(demos, 1):
        # the Comments panel: this demo and its step in its title
        story("#demo# %d/%d %s %s" % (n, len(demos), demo, line))
        story("Package %s" % title)
        show("cloonix cli %s demo %s" % (NET, demo))
        rc = play(demo)
        story("#demoend# %s %d" % (demo, rc))
        if rc:
            sys.exit("%s %s, exit %d: the run stops there, its network left "
                     "as it is" % (demo, "cannot run here"
                                   if rc == EXIT_UNAVAILABLE else "failed", rc))
        time.sleep(END_PAUSE)
    # the network of the last demo stays up, as after any demo
    story("\nthe %d demos played to their end" % len(demos))

if __name__ == "__main__":
    main()
