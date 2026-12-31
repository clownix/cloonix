#!/usr/bin/env python3
r"""sub_read_back - a value set is the one read, a wrong one changes nothing,
and the same command twice.

    ./sub_read_back.py [net] [peer]          defaults: nemo mito

  read back   each setting of an a2b, the ports of a nat, the mac of a c2c,
              the spanning tree of a lan, the place, the angle, the note and
              the cable of a container: set, its line in dump commands; set
              again the same, one line still; a value out of range refused
              with its words, the line unmoved; taken back, the line gone
  add twice   two clients add one name at once: one ok, the other told what
              holds it; so for a cnt, a tap, a nat, an a2b, a sat
  del twice   two clients delete it at once: each told ok or not there, one
              ok at least; a third not there, the name free
  plug words  the first interface named or not, a side by the word of
              another kind: one cable; plugged twice, unplugged twice; an
              interface or an item not there, a lan of no name, another lan:
              refused, the cable as it was
"""
from sublib import *

C, N, A, S, T, X = ("tisubRc", "tisubRn", "tisubRa", "tisubRs", "tisubRt",
                    "tisubRx")
# a machine with no eth
Z = "tisubRz"
L, L2 = "tisubRl", "tisubRm"
ADDS = {C: ("cnt", "eth=2", CNT_ROOTFS), T: ("tap",), N: ("nat",),
        A: ("a2b",), S: ("sat", "gateways=1", "terminals=1")}
SAYS = {C: "a container", T: "a tap", N: "a nat", A: "an a2b", S: "a sat"}
BIG = "2147483648"
PORT = host_port_free()


def lines_of(name):
    """the settings of name in dump commands, each without its head"""
    head = "cloonix cli %s cnf %s " % (NET, name)
    return [l[len(head):] for l in dump_list().splitlines()
            if l.startswith(head)]


def refused(args, rc, words):
    r = cli(*args)
    said = " ".join((r.stdout + r.stderr).split())
    if r.returncode != rc or words not in said:
        raise Fail("%s: exit %d and '%s' wanted, exit %d: %s"
                   % (" ".join(args), rc, words, r.returncode, said))


# the item, the setting, its line when it is not the same, the wrong one, its
# exit code and its words, what takes it back or None
def settings():
    table = [
        (A, ("A2B", "%s=%s" % (k, good)), None, ("A2B", "%s=%s" % (k, bad)),
         1, "refused", None if k in ("qsize", "bsize") else ("A2B", k + "=0"))
        for k, good, bad in (
            ("delay", "50", BIG), ("loss", "10000", "10001"),
            ("rate", "10000000", "10000001"), ("silentms", "7", BIG),
            ("jitter", "5", BIG), ("qsize", "64", BIG), ("bsize", "2", BIG),
            ("burstms", "500", BIG), ("framems", "10", BIG),
            ("damams", "500", "99999999999"), ("reorder", "1", "2"))]
    mac = "mac_mangle=02:c2:00:00:00:07"
    return table + [
        (A, ("B2A", "delay=9"), None, ("B2A", "delay=1.5"), 2, "one of delay=",
         ("B2A", "delay=0")),
        (A, ("B2A", "replace_ipsrc", "10.9.0.1", "with", "10.9.0.2"), None,
         ("B2A", "replace_ipsrc", "10.9.0.400", "with", "10.9.0.3"), 1,
         "bad parameter", ("B2A", "unreplace_ipsrc")),
        (A, ("A2B", "replace_ipdst", "10.9.0.1", "with", "10.9.0.2"), None,
         ("A2B", "replace_ipdst", "10.9.0.1", "10.9.0.3"), 1,
         "bad parameter", ("A2B", "unreplace_ipdst")),
        (X, (mac,), "mac_mangle=02:C2:00:00:00:07", (mac + ":99",), 1,
         "not six hex bytes", None),
        (L, ("stp=on",), None, ("stp=yes",), 2, "stp=on or stp=off",
         ("stp=off",)),
        (C, ("x=-100", "y=2147483647"), None, ("x=" + BIG, "y=0"), 2,
         "whole numbers", None),
        (C, ("eth1", "angle=-90"), "eth1 angle=270", ("eth1", "angle=east"),
         2, "whole numbers", None),
        (C, ("note=it's 3 \"words\"",), "note='it'\\''s 3 \"words\"'",
         ("note=" + "n" * 101,), 2, "100 bytes at most", ("note=",)),
        (C, ("eth1", "link=down"), None, ("eth1", "link=cut"), 2,
         "link=down or link=up", ("eth1", "link=up")),
        (C, ("eth1", "sniff=on"), None, ("eth1", "sniff=yes"), 2,
         "sniff=on or sniff=off", ("eth1", "sniff=off")),
    ]


def one_setting(case):
    name, good, line, bad, rc, words, back = case
    line = line or " ".join(good)
    for _ in range(2):
        must(cli("cnf", name, *good), "cnf %s %s" % (name, " ".join(good)))
    before = lines_of(name)
    if before.count(line) != 1:
        raise Fail("cnf %s %s twice: one line '%s' wanted in dump commands:"
                   "\n  %s" % (name, " ".join(good), line,
                               "\n  ".join(before)))
    refused(("cnf", name) + bad, rc, words)
    if lines_of(name) != before:
        raise Fail("cnf %s %s, refused, moved the settings from:\n  %s\nto:"
                   "\n  %s" % (name, " ".join(bad), "\n  ".join(before),
                               "\n  ".join(lines_of(name))))
    if back:
        must(cli("cnf", name, *back), "cnf %s %s" % (name, " ".join(back)))


# with no A2B nor B2A a setting is for both ways; a word that is none stops
# the line, a value the server refuses stops it there and says what is set
def both_ways():
    must(cli("cnf", A, "delay=5", "A2B", "loss=100"), "cnf both ways")
    want = ["A2B delay=5", "B2A delay=5", "A2B loss=100"]
    now = lines_of(A)
    if [w for w in want if now.count(w) != 1] or "B2A loss=100" in now:
        raise Fail("cnf %s delay=5 A2B loss=100: %s wanted in dump commands:"
                   "\n  %s" % (A, want, "\n  ".join(now)))
    refused(("cnf", A, "delay=6", "loss=abc"), 2, "one of delay=")
    if lines_of(A) != now:
        raise Fail("cnf %s delay=6 loss=abc, refused, moved the settings: %s"
                   % (A, lines_of(A)))
    refused(("cnf", A, "delay=0", "loss=10001"), 1,
            "set before it: A2B delay=0, B2A delay=0")
    must(cli("cnf", A, "loss=0"), "cnf loss=0")
    if [l for l in lines_of(A) if "delay=" in l or "loss=" in l]:
        raise Fail("delay=0 and loss=0 both ways leave %s" % lines_of(A))


def t_read_back():
    table = settings()
    for name in (C, A, N):
        must(cli("add", ADDS[name][0], name, *ADDS[name][1:]), "add " + name)
    must(cli("add", "c2c", X, PEER), "add c2c")
    must(cli("plug", C, "eth0", L), "plug")
    each("settings", table, one_setting)
    now = dict((n, lines_of(n)) for n in (A, C, L))
    left = [(c[0], " ".join(c[1])) for c in table
            if c[6] and (c[2] or " ".join(c[1])) in now[c[0]]]
    if left:
        raise Fail("settings taken back and still in dump commands: %s" % left)
    both_ways()
    # the ports of the nat are a word of its add
    ports = lambda: re.findall(r"add nat %s(.*)" % N, dump_list())[0].split()
    want = ["publish=127.0.0.1:%d:80" % PORT, "publish=%d:53/udp" % PORT]
    for _ in range(2):
        must(cli("cnf", N, *want), "cnf publish=")
        if ports() != want:
            raise Fail("cnf %s: %s wanted in dump commands, %s"
                       % (N, want, ports()))
    refused(("cnf", N, "publish=%d:80" % PORT, "publish=%d:81" % PORT), 1,
            "the host could not hold the ports")
    if ports() != want:
        raise Fail("ports refused, and those of before gone: %s" % ports())
    must(cli("cnf", N, "publish=none"), "cnf publish=none")
    if ports():
        raise Fail("publish=none leaves %s" % ports())
    print("      %d settings read back, a wrong one leaving each as it was"
          % (len(table) + 1))


def at_once(nb, *args):
    """[(exit code, what is said)] of nb clients asking the same at once"""
    show("cloonix cli %s %s, %d at once" % (NET, " ".join(args), nb))
    ps = [subprocess.Popen(CLOONIX + ["cli", NET] + list(args),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, text=True)
          for _ in range(nb)]
    said = [p.communicate(timeout=90)[0] for p in ps]
    return [(p.returncode, " ".join(s.split())) for p, s in zip(ps, said)]


def t_twice():
    taken = "the name %s is taken, by %s"

    def twice(name):
        kind = ADDS[name][0]
        got = at_once(2, "add", kind, name, *ADDS[name][1:])
        if sorted(rc for rc, _ in got) != [0, 1] or not any(
                taken % (name, SAYS[name]) in s for _, s in got):
            raise Fail("two adds of %s %s at once: one ok, one told '%s' "
                       "wanted: %s" % (kind, name,
                                       taken % (name, SAYS[name]), got))
        got = at_once(2, "del", name)
        if 0 not in [rc for rc, _ in got] or any(
                rc and "nothing has that name" not in s for rc, s in got):
            raise Fail("two dels of %s at once: ok, or not there: %s"
                       % (name, got))
        wait_topo(name, False)
        refused(("del", name), 1, "nothing has that name")
    clean(C, N, A, X)
    wait_topo(X, False, net=PEER, timeout=60)
    each("kinds", list(ADDS), twice)
    print("      a cnt, a tap, a nat, an a2b, a sat: added twice at once, "
          "one there; deleted twice, none")


def cables(name):
    """[what follows the name in its plug lines]"""
    head = "cloonix cli %s plug %s " % (NET, name)
    return [l[len(head):] for l in dump_list().splitlines()
            if l.startswith(head)]


def t_plug_words():
    for name in (C, A, S, T):
        must(cli("add", ADDS[name][0], name, *ADDS[name][1:]), "add " + name)
    must(cli("add", "c2c", X, PEER), "add c2c")

    def words(case):
        """plugged by the first words, again by each of the others, moved,
        unplugged by the first"""
        name, itfs, line = case

        def cable(verb, itf, lan, say):
            r = must_say(verb, name, itf, lan)
            if say not in r:
                raise Fail("%s %s: '%s' wanted, said: %s"
                           % (verb, " ".join((name,) + itf + lan), say, r))
        cable("plug", itfs[0], (L,), "")
        for itf in itfs:
            cable("plug", itf, (L,), "is on %s already" % L)
        if cables(name) != [line + L]:
            raise Fail("%s: one cable '%s' wanted: %s"
                       % (name, line + L, cables(name)))
        refused(("unplug", name) + itfs[0] + (L2,), 1, "it is on lan " + L)
        refused(("plug", name) + itfs[0] + ("",), 1, "bad name (empty")
        if cables(name) != [line + L]:
            raise Fail("%s: refused, and its cable moved: %s"
                       % (name, cables(name)))
        cable("plug", itfs[-1], (L2,), "was on %s, moved to %s" % (L, L2))
        cable("unplug", itfs[0], (), "")
        if cables(name):
            raise Fail("%s unplugged, still cabled: %s" % (name, cables(name)))
        cable("unplug", itfs[-1], (), "is on no lan, nothing to unplug")

    def must_say(verb, name, itf, lan):
        r = cli(verb, name, *(itf + lan))
        must(r, "%s %s" % (verb, " ".join((name,) + itf + lan)))
        return r.stderr
    each("items", (
        (C, ((), ("eth0",)), "eth0 "), (C, (("eth1",), ("B",)), "eth1 "),
        (A, ((), ("A",), ("eth0",)), "A "), (A, (("B",), ("eth1",)), "B "),
        (S, ((), ("gw1",)), "gw1 "), (S, (("st1",), ("ue1",)), "st1 "),
        (T, ((), ("eth0",)), ""), (X, ((),), "")), words)
    must(cli("add", "cnt", Z, CNT_ROOTFS), "add cnt " + Z)
    each("refusals", (
        (("unplug", C, "eth7"), 1, C + " has no eth7, "),
        (("plug", C, "eth7", L), 1, C + " has no eth7, "),
        (("unplug", "tisubNo"), 1, "nothing has that name"),
        (("unplug", "tisubNo", "eth0", L), 1, "nothing has that name"),
        (("plug", "tisubNo", "eth0", L), 1, "nothing has that name"),
        (("plug", A, "eth5", L), 1, "has no"),
        (("plug", S, "gw2", L), 1, "has no gw2"),
        (("plug", T, "eth1", L), 1, T + " has one end"),
        (("plug", Z, "eth0", L), 1, Z + " has no eth, it was made without"),
        (("plug", Z, L), 1, Z + " has no eth, it was made without"),
        (("plug", C, "eht0", L), 2, "is not an interface"),
        (("plug", C), 2, "missing or not known")),
        lambda case: refused(*case))
    print("      the words of an interface: one cable each, twice as once")


def sub_read_back():
    clean(C, N, A, S, T, X, Z)
    if in_topo(X, PEER):
        cli("del", X, net=PEER, quiet=True)
        wait_topo(X, False, net=PEER, timeout=60)
    try:
        steps(t_read_back, t_twice, t_plug_words)
    finally:
        clean(C, N, A, S, T, X, Z)


if __name__ == "__main__":
    run("set, read back, twice", sub_read_back)
