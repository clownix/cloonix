#!/usr/bin/env python3
"""sub_points - the test points of the programs (points.h) and points.py that
reads them, run first: a look each second while containers and an a2b are
added, plugged and deleted: each command counted by the server and by its
user, the a2b told though it is gone, the step and the check of the longest;
no point of the server with the name of an item in it; then, on figures made
here: a mean three times longer said DEARER, a program grown BIGGER, a file of
the bundle GROWN, and nothing of a machine that is as much slower as a whole.
"""
import points
from sublib import *

A, X, L, M = "tisubPo", "tisubPox", "tisubPol", "tisubPom"
TIMES = 3


def table(where):
    """What points.py says of the run it looked at, its history apart from
    that of the suites."""
    r = subprocess.run([sys.executable, "./points.py", "--table", where,
                        "sub"], capture_output=True, text=True,
                       env=dict(os.environ, HOME=where + "_home"))
    if r.returncode or "TEST POINTS" not in r.stdout:
        raise Fail("points.py --table: exit %d\n%s"
                   % (r.returncode, (r.stdout + r.stderr)[-1500:]))
    # the whole table: after other suites an add is not of the ten dearest
    with open("/tmp/points_sub.txt") as f:
        return r.stdout + f.read()


def t_look():
    where = tempfile.mkdtemp(prefix="points_sub", dir="/tmp")
    was, points.DIR = points.DIR, where
    with open(where + "/step", "w") as fd:
        fd.write("a step of the test")
    points.check("its check", NET, PEER)
    look = subprocess.Popen([sys.executable, "./points.py", "--watch", where])
    try:
        for _ in range(TIMES):
            add_cnt(A, "s")
            must(cli("add", "a2b", X), "add a2b")
            must(cli("plug", A, "eth0", L), "plug")
            must(cli("plug", X, "A", L), "plug")
            must(cli("plug", X, "B", M), "plug")
            wait_answer(A)
            time.sleep(3)
            names = [k for k in points.now() if A in k or X in k]
            delete(X)
            delete(A)
        time.sleep(3)
        said = table(where)
    finally:
        points.DIR = was
        look.kill()
        look.wait()
        for d in (where, where + "_home"):
            shutil.rmtree(d, ignore_errors=True)
        if os.path.exists("/tmp/points_sub.txt"):
            os.unlink("/tmp/points_sub.txt")
    if names:
        raise Fail("points that hold the name of an item, one each: %s"
                   % ", ".join(names))
    prog, nb = "", {}
    for line in said.splitlines():
        m = re.match(r"(\w+): ", line)
        prog = m.group(1) if m else prog
        m = re.match(r"  (\S+) +(\d+) x ", line)
        if m:
            nb[prog, m.group(1)] = int(m.group(2))
    started = re.search(r"(?m)^a2b: (\d+) started", said)
    wrong = ["%s of the %s: %d times, %d given" % (k, p, nb.get((p, k), 0),
                                                   TIMES)
             for p, k in (("server", "cli:cnt_add"), ("client", "cmd:add_cnt"),
                          ("client", "cmd:add_a2b"))
             if nb.get((p, k), 0) < TIMES]
    if not started or int(started.group(1)) < TIMES:
        wrong.append("the a2b not seen %d times" % TIMES)
    if "in a step of the test, its check" not in said:
        wrong.append("no longest with its step and its check")
    if wrong:
        raise Fail("%s\n%s" % ("; ".join(wrong), said))
    print("      %d adds counted by the server and by their user" % TIMES)


def t_against():
    def run(rate=1.0, one=1.0, kb=9000, size=100000):
        mean = {"server msg:m%d" % i: 1000.0 * rate * (1 + i / 50)
                for i in range(20)}
        mean["server msg:m3"] *= one
        return {"mean": mean, "kb": {"main-server": kb},
                "files": {"bin/x": size},
                "points": {k: [500, 500 * v, 3 * v, "a step"]
                           for k, v in mean.items()}}
    past = [run(1 + i / 100) for i in range(5)]
    for what, now, want in (
            ("as usual", run(), []),
            ("one mean three times longer", run(one=3),
             ["DEARER server msg:m3"]),
            ("a machine three times slower", run(rate=3), []),
            ("the server on 30 MB", run(kb=30000), ["BIGGER main-server"]),
            ("a file twice as big", run(size=200000), ["GROWN bin/x"])):
        got = [" ".join(line.split()[:len(want[0].split()) if want else 3])
               .rstrip(":") for line in points.against(now, past)[0]]
        if got != want:
            raise Fail("%s: %s said, %s wanted" % (what, got, want))
    print("      DEARER, BIGGER and GROWN said when they are, and then only")


def sub_points():
    clean(X, A)
    try:
        steps(t_look, t_against)
    finally:
        clean(X, A)


if __name__ == "__main__":
    run("points", sub_points)
