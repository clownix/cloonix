#!/usr/bin/env python3
"""sub_client_complete - the tab completion of the client as the shell hook
asks it, and list with its seconds.

    cloonix --complete <words>         the candidates of the next word
    cloonix --complete-usage <words>   the syntax line where none is offered
    cloonix --completion               the hook itself

The tables are those of the client that runs, read from its own file and
its cloonix_completion.py; the names come from the net: a cnt is offered
where a guest goes and nowhere a kvm only goes, a nat where dump ip wants
one, a lan where cnf and del take one, the peer where c2c wants a net. A
word written short completes as the whole word. list 0 asks nothing and
prints the config, list 5 gives the version of a running net, list abc is
refused.
"""
import subprocess
import time
from sublib import *

C, N, L = "tisubQc", "tisubQn", "tisubQl"


def tables():
    """The grammar of the client that runs, and its completion module."""
    client, comp = client_modules("client", "completion")
    return vars(client), comp


def ask(flag, words):
    show("cloonix %s %s" % (flag, " ".join(words)))
    r = subprocess.run(CLOONIX + [flag] + list(words), capture_output=True,
                       text=True, stdin=subprocess.DEVNULL, timeout=60)
    if r.returncode:
        raise Fail("cloonix %s %s: exit %d %s" % (flag, " ".join(words),
                   r.returncode, (r.stderr + r.stdout).strip()))
    return r.stdout


def words_of(*words):
    return set(l.strip() for l in ask("--complete", words).splitlines()
               if l.strip())


def equal(words, want):
    got = words_of(*words)
    if got != set(want):
        raise Fail("cloonix --complete %s: %s, the client's table is %s"
                   % (" ".join(words), sorted(got), sorted(want)))


def holds(words, must_in=(), must_out=()):
    """A live answer, asked of the server behind a keypress with a short
    timeout: asked again a few times before it is judged."""
    for i in range(4):
        got = words_of(*words)
        miss = [w for w in must_in if w not in got]
        extra = [w for w in must_out if w in got]
        if not miss and not extra:
            return got
        time.sleep(2)
    raise Fail("cloonix --complete %s: %s%s%s"
               % (" ".join(words), sorted(got),
                  ", lacks %s" % miss if miss else "",
                  ", should not offer %s" % extra if extra else ""))


def usage_of(words):
    """The usage line of the client's own table for that place."""
    g, comp = TABLES
    for pattern, usage, example in comp.COMPLETE_USAGE:
        if len(pattern) == len(words) and all(
                p == "*" or p == w for p, w in zip(pattern, words)):
            return usage
    raise Fail("the client has no usage line for %s" % " ".join(words))


def sub_client_complete():
    global TABLES
    TABLES = tables()
    g, comp = TABLES
    clean(C, N)
    try:
        hook = ask("--completion", [])
        if "complete -F _cloonix_complete cloonix" not in hook:
            raise Fail("cloonix --completion prints no hook:\n%s" % hook[:300])
        equal([], g["VERBS"])
        holds(["cli"], (NET, PEER))
        equal(["cli", NET], g["CLI_VERBS"])
        equal(["cli", NET, "add"], g["ADD_KINDS"])
        equal(["cli", NET, "dump"],
              set(comp.COMPLETE_DUMP))
        equal(["cli", NET, "dum"],
              set(comp.COMPLETE_DUMP))
        equal(["cli", NET, "trace"],
              set(comp.COMPLETE_TRACE) | set(comp.COMPLETE_TRACE_PROBE))
        equal(["cli", NET, "add", "kvm", "tisubQk"], comp.COMPLETE_OPTS["kvm"])
        equal(["cli", NET, "add", "kvm", "tisubQk", "ram=2000",
               "--persistent"],
              [o for o in comp.COMPLETE_OPTS["kvm"]
               if o not in ("ram=", "--persistent")])
        equal(["cli", NET, "add", "cnt", "tisubQx", "eth=1", CNT_ROOTFS], [])
        holds(["cli", NET, "add", "c2c", "tisubQy"], (PEER,), (NET,))
        area = "address"
        demos = os.path.join(os.environ.get("CLOONIX_DEMO_DIR") or
                             "/usr/share/cloonix/demos", area)
        if os.path.isdir(demos):
            holds(["cli", NET, "demo"], (area, "routing"))
            equal(["cli", NET, "demo", area],
                  [n for n in os.listdir(demos) if n.endswith(".py")])
            equal(["cli", NET, "demo", area + "/ntp.py"], [])
            holds(["learn"], ("list", "again", "answer", "fix_no_answer"))
        # a toy has no lab with it
        holds(["cli", NET, "apply"], () if TOY else ("two_sites",))
        for words in (["cli", NET, "add", "kvm"],
                      ["cli", NET, "dump", "config"]):
            line = ask("--complete-usage", words)
            want = usage_of(["cli", "*"] + words[2:])
            if want not in line:
                raise Fail("cloonix --complete-usage %s: '%s', the client's "
                           "table says '%s'" % (" ".join(words), line.strip(),
                                                want))

        must(cli("add", "nat", N), "add nat")
        wait_topo(N, True)
        add_cnt(C, "s")
        must(cli("plug", C, "eth0", L), "plug cnt")
        must(cli("plug", N, L), "plug nat")
        holds(["cli", NET, "ssh"], (C,), (N, L))
        holds(["cli", NET, "save"], (C,), (N, L))
        holds(["cli", NET, "why", C], (C,), (N, L))
        holds(["cli", NET, "plug", C], ("eth0",), (C, N, L))
        holds(["cli", NET, "files", C], (C,))
        holds(["cli", NET, "sniff"], (C, N))
        holds(["cli", NET, "plug"], (C, N))
        holds(["cli", NET, "trace", "probe"], (C,), (N,))
        holds(["cli", NET, "dump", "ip"], (N,), (C,))
        holds(["cli", NET, "dump", "ip", N], (C,), (N,))
        holds(["cli", NET, "del"], set(g["DEL_KINDS"]) | {C, N, L})
        holds(["cli", NET, "cnf"], (C, N, L))
        for name, kind in ((C, "cnt"), (N, "nat"), (L, "lan")):
            want = set(comp.COMPLETE_CNF[kind]) | set(comp.COMPLETE_PLACE)
            got = holds(["cli", NET, "cnf", name], want)
            if got != want:
                raise Fail("cloonix --complete cli %s cnf %s: %s, the "
                           "client's table for a %s is %s" % (NET, name,
                           sorted(got), kind, sorted(want)))
        # the eth of a cnt or a kvm has a cable to cut, link=
        equal(["cli", NET, "cnf", C, "eth0"],
              set(comp.COMPLETE_SNIFF) | set(comp.COMPLETE_ANGLE) |
              set(comp.COMPLETE_LINK) | set(comp.COMPLETE_ADDR))
        equal(["cli", NET, "cnf", C, "x=10"], ["y=200"])
        holds(["cli", NET, "cnf", C, "cpu=50"], ("ram=200",))

        show("cloonix list 0")
        r = subprocess.run(CLOONIX + ["list", "0"], capture_output=True,
                           text=True, stdin=subprocess.DEVNULL, timeout=60)
        rows = [l for l in r.stdout.splitlines() if l.startswith("| ")]
        if r.returncode or not any((" %s " % NET) in l for l in rows):
            raise Fail("cloonix list 0: exit %d\n%s" % (r.returncode,
                                                       r.stdout + r.stderr))
        if any("version" in l for l in rows[2:]):
            raise Fail("cloonix list 0 asked the nets:\n%s" % r.stdout)
        show("cloonix list 5")
        r = subprocess.run(CLOONIX + ["list", "5"], capture_output=True,
                           text=True, stdin=subprocess.DEVNULL, timeout=60)
        if r.returncode or not any((" %s " % NET) in l and "version" in l
                                   for l in r.stdout.splitlines()):
            raise Fail("cloonix list 5 gives no version for %s:\n%s"
                       % (NET, r.stdout + r.stderr))
        show("cloonix list abc")
        r = subprocess.run(CLOONIX + ["list", "abc"], capture_output=True,
                           text=True, stdin=subprocess.DEVNULL, timeout=60)
        if r.returncode != 2 or "number of seconds" not in r.stderr:
            raise Fail("cloonix list abc: exit %d %s" % (r.returncode,
                       (r.stderr + r.stdout).strip()))
        delete(C)
        delete(N)
    finally:
        clean(C, N)


if __name__ == "__main__":
    run("the tab completion of the client, and list", sub_client_complete)
