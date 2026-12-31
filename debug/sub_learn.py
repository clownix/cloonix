#!/usr/bin/env python3
"""sub_learn - cloonix learn, the exercises one after the other: a net that
holds something of the user is left as it is; the first exercise made, a hint
at each turn, then the line of the answer; the lines of the answer typed, it is
done and the next one comes; what a ctrl-c or a del has cut is made again; the
last one done, the list says so; in a terminal a net in the way is deleted
after a yes; a home that cannot be written stops nothing. What is done is kept in a directory of this
test. The exercises themselves are played by sub_labs.py.
"""
from sublib import *
from sub_terminal import Term

FIRST, NEXT = "fix_old_name", "fix_half_lan"


def learn(*words, rc=0, has=()):
    show("cloonix learn " + " ".join(words))
    r = subprocess.run(CLOONIX + ["learn", *words], capture_output=True,
                       text=True, stdin=subprocess.DEVNULL, timeout=300)
    miss = [w for w in has if w not in r.stdout + r.stderr]
    if r.returncode != rc or miss:
        raise Fail("learn %s: exit %d, %d wanted, not said: %s\n%s" % (
            " ".join(words), r.returncode, rc, miss,
            (r.stdout + r.stderr)[-1500:]))
    return r.stdout


def kept(**what):
    path = os.path.join(os.environ["XDG_STATE_HOME"], "cloonix", "learn.json")
    with open(path, encoding="utf-8") as f:
        now = json.load(f)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(dict(now, **what), f)


def repaired():
    """The lines of the answer, <machine># <line>, typed."""
    told = learn("answer")
    for guest, line in re.findall(r"^ +(\w+)# (.+)$", told, re.M):
        ssh(guest, line)


def t_his():
    erase(NET)
    add_cnt("tisubLe", "v")
    learn(rc=2, has=["left as it is: tisubLe", "cloonix learn " + FIRST])
    if not in_topo("tisubLe"):
        raise Fail("what the user had is deleted")
    with Term("learn") as t:
        t.shows("%s holds tisubLe: deleted, for the exercise" % NET)
        os.write(t.fd, b"\r")
        t.ends(0, 120)
    if in_topo("tisubLe") or not in_topo("pc1"):
        raise Fail("a yes, and the exercise is not there: " + topo())
    erase(NET)


def t_first():
    said = learn(has=[FIRST, "not ok 3", "a shell in one of pc1 pc2 srv",
                      "Then, or for a hint:\ncloonix learn"])
    if "/answer" in said:
        raise Fail("the answer is told: " + said)
    learn(rc=1, has=["Where to look: whom pc1 asks for", "sniff pc1 eth0"])
    learn(rc=1, has=["getent hosts srv.lab"])
    learn(rc=1, has=["when you have searched:\ncloonix learn answer"])


def t_done():
    repaired()
    learn(has=["Bravo, %s is repaired" % FIRST, "1 of ", "cloonix learn"])
    learn("list", has=[" 1 done  " + FIRST, "1 of "])
    learn(has=[NEXT, "Then, or for a hint:"])


def t_cut():
    delete("srv")
    learn(has=["its network is being made", "not ok"])
    repaired()
    learn(has=["Bravo, " + NEXT])


def t_words():
    learn("fix_nothing", rc=2, has=["no exercise is called fix_nothing"])
    learn("1", has=[FIRST, "its network is being made"])
    learn("again", has=[FIRST, "its network is being made"])
    erase(NET)
    place = os.environ["XDG_STATE_HOME"]
    os.environ["XDG_STATE_HOME"] = "/proc/tisub"
    try:
        learn("1", has=["what is done is not kept", "Then, or for a hint:"])
    finally:
        os.environ["XDG_STATE_HOME"] = place


def t_last():
    names = re.findall(r"\b(fix_\w+)", learn("list"))
    kept(done=[n for n in names if n != FIRST], now=FIRST)
    repaired()
    said = learn(has=["Bravo, " + FIRST, "%d of %d done." % ((len(names),) * 2)])
    learn(has=["%d of %d done." % ((len(names),) * 2)])
    if "is next" in said:
        raise Fail("all is done and one is next: " + said)


def sub_learn():
    with tempfile.TemporaryDirectory() as place:
        os.environ["XDG_STATE_HOME"] = place
        try:
            steps(t_his, t_first, t_done, t_cut, t_words, t_last)
        finally:
            del os.environ["XDG_STATE_HOME"]
            erase(NET)


if __name__ == "__main__":
    run("the exercises one after the other", sub_learn)
