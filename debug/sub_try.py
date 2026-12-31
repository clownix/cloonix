#!/usr/bin/env python3
"""sub_try - cloonix try, the first command after the installation: a net that
runs and is empty gets the first lab, its tests hold, the canvas and what to
type are said, each line said works; again, nothing is done; a net that holds
something of the user is left as it is; the page of a desktop; a toy of one
subject, with no lab: its first demo played, three more named, and learn that
says where the exercises are; what cannot be asked. The download, with its
question, is of debug/check_get.py.
"""
import os
import pty
import shlex
import subprocess
import tempfile

from sublib import *


def tried(*words, verb="try", **env):
    show("cloonix %s %s" % (verb, " ".join(words)))
    r = subprocess.run(CLOONIX + [verb, *words], capture_output=True,
                       text=True, stdin=subprocess.DEVNULL,
                       env=dict(os.environ, **env))
    return r.returncode, r.stdout, r.stderr


def names():
    return sorted(re.findall(r"^cloonix cli \S+ add \S+ (\S+)", must(cli(
        "dump", "commands"), "dump commands"), re.M))


def t_first():
    erase(NET)
    code, out, err = tried(NET)
    if code or "# 2 of 2 hold" not in out or "The canvas: https://" not in out:
        raise Fail("try: exit %d\n%s%s" % (code, out[-1500:], err[-500:]))
    if names() != ["pc1", "r1", "r2", "srv", "wan"]:
        raise Fail("the lab of try: %s" % names())
    for one in re.findall(r"^cloonix cli %s (.*?) +#" % NET, out, re.M):
        if one != "ssh pc1":
            must(cli(*shlex.split(one)), one)


def t_again():
    erase(NET)
    tried(NET)
    code, out, err = tried(NET)
    if code or "nothing to do" not in out:
        raise Fail("try twice: exit %d\n%s%s" % (code, out[-1500:], err))


def t_his():
    erase(NET)
    add_cnt("tisubTr", "v")
    code, out, err = tried(NET)
    if code or "left as it is: tisubTr" not in out or names() != ["tisubTr"]:
        raise Fail("a net of the user: exit %d, %s now\n%s%s" % (
            code, names(), out[-1500:], err))


def t_desktop():
    """In a terminal of a desktop the canvas is opened, its public login in
    the address."""
    with tempfile.TemporaryDirectory() as place:
        asked = os.path.join(place, "asked")
        with open(os.path.join(place, "xdg-open"), "w") as f:
            f.write("#!/bin/sh\necho $1 > %s.part\nmv %s.part %s\n"
                    % (asked, asked, asked))
        os.chmod(f.name, 0o755)
        env = dict(os.environ, DISPLAY=":9",
                   PATH=place + ":" + os.environ["PATH"])
        ours, its = pty.openpty()
        show("cloonix try %s" % NET)
        subprocess.run(CLOONIX + ["try", NET], stdin=subprocess.DEVNULL,
                       stdout=its, stderr=subprocess.DEVNULL, env=env)
        os.close(its)
        os.close(ours)
        if not until(lambda: os.path.exists(asked), 10):
            raise Fail("nothing is opened")
        with open(asked) as f:
            got = f.read().strip()
    if not re.match("https://%s:%sclown@[0-9.]+:[0-9]+$" % (NET, NET), got):
        raise Fail("opened: %s" % got)


def t_subject():
    """The demos of a directory made here, as those of a specialised toy."""
    erase(NET)
    with tempfile.TemporaryDirectory() as place:
        os.mkdir(os.path.join(place, "x_demo"))
        with open(os.path.join(place, "packages"), "w") as f:
            f.write("0 The first network\nall.py  every demo\n\n4 Routing\n"
                    "routing/z.py  of the bundle\n\n11 X examples\n" + "".join(
                        "x_demo/d%d.py  X: example %d\n" % (i, i)
                        for i in range(5)))
        for i in range(5):
            with open(os.path.join(place, "x_demo", "d%d.py" % i), "w") as f:
                f.write("#!/usr/bin/env python3\nprint('it is played')\n")
        code, out, err = tried(NET, CLOONIX_DEMO_DIR=place)
        # learn has no net to ask
        rc, said, more = tried("list", verb="learn", CLOONIX_DEMO_DIR=place)
    if code or "it is played" not in out or "demo x_demo/d0.py" not in out or \
       re.findall(r"cli %s demo (\S+) +# X: example" % NET, out) != [
               "x_demo/d%d.py" % i for i in (1, 2, 3)]:
        raise Fail("a toy of one subject: exit %d\n%s%s" % (code, out, err))
    if rc != 2 or "are in the plain toy" not in said or \
       "\n./cloonix-toy/bin/cloonix learn" not in said:
        raise Fail("learn with no exercise: exit %d\n%s%s" % (rc, said, more))


def t_refused():
    for words, text in ((("tisubNoNet",), "is not a net of this"),
                        ((NET, "x"), "try takes a net")):
        code, out, err = tried(*words)
        if code != 2 or text not in err:
            raise Fail("try %s: exit %d, %s" % (words, code, err))


def sub_try():
    try:
        steps(t_first, t_again, t_his, t_desktop, t_subject, t_refused)
    finally:
        erase(NET)


if __name__ == "__main__":
    run("the first command", sub_try)
