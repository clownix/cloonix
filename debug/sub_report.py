#!/usr/bin/env python3
"""sub_report - cloonix report, the file that goes with the telling of a fault:
the machine, the check, the lines of the net, the last messages of its log, one
made here among them; no password in it, nor the value of a startup_env=, nor
the directory of the user; the words it refuses; a net that is down; a
directory where nothing can be written.
"""
from sublib import *

HOME = os.path.expanduser("~") + "/"


def asked(*words, cwd):
    show("cloonix report " + " ".join(words))
    r = subprocess.run(CLOONIX + ["report", *words], capture_output=True,
                       text=True, stdin=subprocess.DEVNULL, cwd=cwd)
    return r.returncode, r.stdout, r.stderr


def made(net, cwd):
    code, out, err = asked(net, cwd=cwd)
    name = "cloonix_report_%s.txt" % net
    if code or not out.startswith(name + ": ") or "/issues" not in out:
        raise Fail("report %s: exit %d\n%s%s" % (net, code, out, err))
    with open(os.path.join(cwd, name), encoding="utf-8") as f:
        text = f.read()
    for word in (cfg_value(net, "cloonix_passwd"), HOME, "tisubSecret"):
        if word in text:
            raise Fail("%s holds %s\n%s" % (name, word, text[-3000:]))
    return out, text


def t_net(place):
    erase(NET)
    add_cnt("tisubRp", "v", ("startup_env=TOKEN=tisubSecret",))
    must(cli("plug", "tisubRp", "eth0", "tisubRl"), "plug")
    if not cli("add", "cnt", "tisubRp", "eth=1", CNT_ROOTFS).returncode:
        raise Fail("the name of a container taken twice")
    out, text = made(NET, place)
    for word in ("==== cloonix report " + NET, "==== cloonix check\n",
                 "cloonix cli %s add cnt tisubRp" % NET, "TOKEN=<value>",
                 "plug tisubRp eth0 tisubRl",
                 # the log of a user with no right on it: the line to type
                 "" if "\nsudo " in out else "KERR: %s " % NET):
        if word not in text:
            raise Fail("not in the report: %s\n%s\n%s" % (word, out,
                                                          text[-3000:]))


def t_words(place):
    for words, cwd, want in (
            (("nosuch",), place, "report takes one net"),
            ((NET, NET), place, "report takes one net"),
            ((NET,), "/proc", "not written")):
        code, out, err = asked(*words, cwd=cwd)
        if code != 2 or want not in err:
            raise Fail("report %s: exit %d\n%s%s" % (words, code, out, err))


def t_down(place):
    out, text = made("endu", place)
    if "==== version " in text:
        raise Skip("the net endu runs")
    if "the net does not answer" not in out:
        raise Fail("a net that is down: %s" % out)


def sub_report():
    try:
        with tempfile.TemporaryDirectory() as place:
            steps(*((fn.__name__[2:], lambda fn=fn: fn(place))
                    for fn in (t_net, t_words, t_down)))
    finally:
        erase(NET)


if __name__ == "__main__":
    run("the report of a fault", sub_report)
