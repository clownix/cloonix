#!/usr/bin/env python3
"""sub_cli_demo - the demo verb of the client: its list, every demo of the
demo directory and nothing else, each one a file; a directory of demos made
here (CLOONIX_DEMO_DIR): a demo played by its path, by its bare name, by the
words of its area and its name, its net given, its exit code its own, the
[DONE] line saying it; an area of several, a name of nothing and a file of
no python shebang refused, each said; a word of a docstring gives the demos of
that subject; a ctrl-c in the terminal ends the
demo, which has the time to put back what it changed.
"""
import os
import shlex
import shutil
import signal
import subprocess
from sublib import *

TMP = "/tmp/tisub_demo_%d" % os.getpid()
DEMOS = {
    "top.py": '#!/usr/bin/env python3\n"""top - at the top"""\n',
    "area/ok.py": '#!/usr/bin/env python3\n"""ok - says its net"""\n'
                  'import sys\nprint("net", sys.argv[1])\n',
    "area/ko.py": '#!/usr/bin/env python3\n"""ko - ends 3"""\n'
                  'import sys\nsys.exit(3)\n',
    "area/plain.py": '# no shebang\nprint("never")\n',
    "area/slow.py": '#!/usr/bin/env python3\n"""slow - ends in a second"""\n'
                    'import time\ntry:\n    print("up", flush=True)\n'
                    '    time.sleep(60)\nfinally:\n'
                    '    time.sleep(1)\n    print("put back", flush=True)\n',
    "area/own.py": '#!/usr/bin/env python3\n"""own - by which client"""\n'
                   'import os, subprocess, sys\nsys.exit(subprocess.call(['
                   'sys.executable, os.environ["CLOONIX_CLIENT"], '
                   '"--version"]))\n',
    "lib/helper.py": '#!/usr/bin/env python3\n"""helper - not a demo"""\n',
}


def demo(*words, where=None):
    env = dict(os.environ)
    if where:
        env["CLOONIX_DEMO_DIR"] = where
    show(("%scloonix cli %s demo %s" % ("CLOONIX_DEMO_DIR=%s " % where
                                        if where else "", NET,
                                        shlex.join(words))).rstrip())
    return subprocess.run(CLOONIX + ["cli", NET, "demo"] + list(words),
                          capture_output=True, text=True, env=env,
                          timeout=120)


def walked(top):
    """What the list must give: the .py of the top and of each area,
    lib/ apart."""
    out = []
    for f in sorted(os.listdir(top)):
        full = os.path.join(top, f)
        if f.startswith("."):
            continue
        if os.path.isfile(full) and f.endswith(".py"):
            out.append(f)
        elif os.path.isdir(full) and f != "lib":
            out.extend("%s/%s" % (f, g) for g in sorted(os.listdir(full))
                       if not g.startswith(".") and g.endswith(".py")
                       and os.path.isfile(os.path.join(full, g)))
    return out


def listed(r):
    lines = r.stdout.splitlines()
    if r.returncode or not lines or not lines[0].startswith("demos in "):
        raise Fail("demo with no name: exit %d\n%s%s"
                   % (r.returncode, r.stdout, r.stderr))
    return lines[0][len("demos in "):].rstrip(":"), \
        [l.strip() for l in lines[1:] if l.startswith("  ") and " apply "
         not in l]


def t_real():
    r = demo()
    if TOY and r.returncode and "no demo in" in r.stderr:
        print("      (toy: %s)" % r.stderr.strip())
        return
    top, names = listed(r)
    want = walked(top)
    if sorted(names) != sorted(want):
        raise Fail("demo lists %d, %s holds %d: %s"
                   % (len(names), top, len(want),
                      sorted(set(names) ^ set(want))[:10]))
    print("      %d demos of %s listed, each a file" % (len(names), top))


def t_made():
    _, names = listed(demo(where=TMP))
    if sorted(names) != sorted(d for d in DEMOS if d[:4] != "lib/"):
        raise Fail("demo of %s lists %s" % (TMP, names))
    for words in (("area/ok.py",), ("ok",), ("area", "ok.py")):
        r = demo(*words, where=TMP)
        if r.returncode or "net %s" % NET not in r.stdout or \
           "[DONE ok=1 ko=0]" not in r.stdout or \
           ">>> %s/area/ok.py %s" % (TMP, NET) not in r.stdout:
            raise Fail("demo %s: exit %d\n%s%s" % (" ".join(words),
                       r.returncode, r.stdout, r.stderr))
    r = demo("area", "ko.py", where=TMP)
    if r.returncode != 3 or "[DONE ok=0 ko=1]" not in r.stdout:
        raise Fail("demo area ko.py: exit %d, 3 wanted\n%s"
                   % (r.returncode, r.stdout))
    for words, said in ((("area",), "area holds several demos, name one"),
                        (("nosuch",), "no demo called 'nosuch'\n"),
                        (("says",), "no demo called 'says', it is a subject "
                                    "of:\n  area/ok.py "),
                        (("plain",), "does not start with a python shebang")):
        r = demo(*words, where=TMP)
        if r.returncode != 1 or said not in r.stderr:
            raise Fail("demo %s: exit %d, %r wanted with exit 1:\n%s%s"
                       % (" ".join(words), r.returncode, said, r.stdout,
                          r.stderr))
    print("      played by its path, its name, its words; exit code its own; "
          "4 refusals said")


def t_own_client():
    """No cloonix in the PATH, as in a toy: the lines of the demo go by the
    client that plays it."""
    place = os.path.join(TMP, "bin")
    os.makedirs(place)
    os.symlink(sys.executable, os.path.join(place, "python3"))
    client = [shutil.which(CLOONIX[0])] + CLOONIX[1:]
    env = dict(os.environ, PATH=place, CLOONIX_DEMO_DIR=TMP)
    env.pop("CLOONIX_CLIENT", None)
    show("cloonix cli %s demo own" % NET)
    r = subprocess.run(client + ["cli", NET, "demo", "own"], env=env,
                       capture_output=True, text=True, timeout=60)
    if r.returncode or not re.search(r"^cloonix \d", r.stdout, re.M):
        raise Fail("a demo with no cloonix in the PATH: exit %d\n%s%s" % (
            r.returncode, r.stdout, r.stderr))


def t_ctrl_c():
    show("cloonix cli %s demo slow" % NET)
    p = subprocess.Popen(CLOONIX + ["cli", NET, "demo", "slow"],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, start_new_session=True,
                         env=dict(os.environ, CLOONIX_DEMO_DIR=TMP))
    out = ""
    while "up\n" not in out:
        line = p.stdout.readline()
        if not line:
            raise Fail("demo slow ended before its ctrl-c:\n%s" % out)
        out += line
    os.killpg(p.pid, signal.SIGINT)
    out += p.communicate(timeout=30)[0]
    if "put back" not in out or "[DONE ok=0 ko=1]" not in out:
        raise Fail("demo slow killed by a ctrl-c before its end:\n%s" % out)
    print("      a ctrl-c: the demo puts back what it changed, then ends")


def sub_cli_demo():
    shutil.rmtree(TMP, ignore_errors=True)
    try:
        for rel, text in DEMOS.items():
            os.makedirs(os.path.dirname(os.path.join(TMP, rel)),
                        exist_ok=True)
            with open(os.path.join(TMP, rel), "w") as f:
                f.write(text)
        steps(t_real, t_made, t_own_client, t_ctrl_c)
    finally:
        shutil.rmtree(TMP, ignore_errors=True)


if __name__ == "__main__":
    run("the demo verb of the client", sub_cli_demo)
