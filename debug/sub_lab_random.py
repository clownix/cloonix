#!/usr/bin/env python3
"""sub_lab_random - a net drawn at random, of every kind but the kvm and the
phy, given back whole by its lab.yml and by its lines.

  each round, LAB_ROUNDS (2) of them, another net each:
  lab       dump lab in a file, del all, apply: dump commands --ip gives the
            same lines, dump lab the same file, apply once more has nothing
            to do; an apply stopped by a ctrl-c at any of its lines, then
            played whole: the same net
  lines     del all, the lines of dump commands --ip in one cloonix -: the
            same net
  then
  zeros     settings of 0 and off that are not what an item has when it is
            made, a cell at x=0, nat=off, angle=0: given back by the lab too;
            an address on no link, which a lab does not hold, said
  by_hand   LAB_SPOILED (60) times the file spoiled as by hand, lines gone,
            twice, not lined up, a word for another: apply --dry has a
            sentence for each, no traceback, and the net is as before

LAB_SEED plays the same dice again: it is printed. dump commands is compared
as a set: the order of the items of a kind is that of the lists of the server.
"""
import random
import shlex
import signal
import tempfile
from sublib import *
from many_clients import Clients

SEED = env_i("LAB_SEED", int(time.time()) % 100000)
ROUNDS = env_i("LAB_ROUNDS", 2)
SPOILED = env_i("LAB_SPOILED", 60)
C2C = "tisubVx"
NOTES = ("the gate", "it's", 'a "b" c', "a: b", "# x", "- y", "[1, 2]", "{a: b}",
         "yes", "~", "null", "l'été à 10%", "$HOME `id`", "a\\n\\", "'", '"',
         "x #y", "a, b", "&a *b", "0x10", "|", ">", "=", "1e3")
# what a net of each kind is given, one of a list each time
KEYS = {
    "cnt": [], "tap": [], "bt": [["env=open"], ["env=free"]],
    "nat": [], "c2c": [["mac_mangle=02:c2:00:00:00:07"]],
    "a2b": [["A2B", "delay=50"], ["loss=100"], ["B2A", "rate=1000"],
            ["delay=5", "jitter=2"], ["A2B", "qsize=64"], ["B2A", "reorder=1"],
            ["B2A", "replace_ipdst", "10.9.0.1", "with", "10.9.0.2"]],
    "sat": [["topology=mesh"], ["delay=125"], ["st1", "delay=130"],
            ["gw1", "fca=256"], ["st1", "cra=100", "rbdc=2000"]],
    "lte": [["sched=rr"], ["enb1", "x=600", "y=0"], ["pdn1", "nat=off"],
            ["seed=7"]],
    "nr": [["scs=15"], ["gnb1", "band=n3"], ["dn1", "nat=off"],
           ["ue1", "suci=b"]]}
ENDS = {"cnt": (), "tap": ("",), "bt": (), "nat": ("",), "c2c": ("",),
        "a2b": ("A", "B"), "sat": ("gw1", "st1", "st2"), "lte": ("pdn1", "ue1"),
        "nr": ("dn1", "ue1")}
FRAG = ("-", ":", "[", "]", "{", "}", '"', "'", " ", "\t", "&a", "*a", "<<: *a",
        "|", ">", "#", "!x", ",", "=", "eth0", "eth99999999999", "wlan0", "gw",
        "dhcp", "~", "''", '" "', "-1", "1/2", "10.0.0.1/99", "::1/64", "A2B",
        "delay=", "é", "\u2028", "\\", "nat", "kind: nat", "9" * 22, "\n",
        "\n   ")


def drawn(dice, nb):
    """(the lines of a net, the names of its containers); nb makes its names"""
    out, lans = [], ["tisubVl%d.%d" % (nb, i) for i in range(5)]
    cables, cnts, items = {}, [], {}
    # {lan or bridge: what it is joined to}, no frame goes round
    joined = {}
    for i in range(dice.choice((2, 3))):
        name = "tisubV%d%s%d" % (nb, dice.choice(("c", "-c", ".c", "_c")), i)
        eth = dice.randrange(1, 4)
        more = dice.choice(([], ["startup_env=TI_A=1 TI_B=x"],
                            ["mac_addr=eth0:02:5e:0%d:34:56:0%d" % (nb, i)]))
        out.append(["add", "cnt", name, "eth=%d" % eth, CNT_ROOTFS] + more)
        items[name] = "cnt", ["eth%d" % e for e in range(eth)]
        cnts.append(name)
    for kind in ("tap", "nat", "a2b", "a2b", "sat", "lte", "nr", "bt", "c2c"):
        if dice.random() < 0.3:
            continue
        name = C2C if kind == "c2c" else "tisubV%d%s%d" % (nb, kind, len(items))
        out.append(["add", kind, name] + {
            "c2c": [PEER], "sat": ["gateways=1", "terminals=2"],
            "lte": dice.choice(([], ["enbs=2", "ues=2"])),
            "nat": dice.choice(([], ["publish=%d:80" % host_port_free()]))
        }.get(kind, []))
        items[name] = kind, list(ENDS[kind])
    for name, (kind, ends) in items.items():
        for end in ends:
            lan = dice.choice(lans)
            if kind in ("a2b", "sat"):
                here, there = [joined.get(one, {one}) for one in (name, lan)]
                if here & there:
                    continue
                joined.update(dict.fromkeys(here | there, here | there))
            if dice.random() < 0.75:
                cables[name, end] = lan
                out.append(["plug", name] + [end] * bool(end) +
                           [cables[name, end]])
    for name, (kind, ends) in items.items():
        some = [["note=" + dice.choice(NOTES)],
                ["x=%d" % dice.randrange(-900, 900),
                 "y=%d" % dice.randrange(-900, 900)]] + dice.sample(
                     KEYS[kind], min(2, len(KEYS[kind])))
        out += [["cnf", name] + one for one in some if dice.random() < 0.6]
        for end in ends:
            if dice.random() < 0.3 and (kind != "a2b" or end == "A"):
                out.append(["cnf", name] + [end] * bool(end) + ["sniff=on"])
            if kind in ("cnt", "a2b") and dice.random() < 0.3:
                out.append(["cnf", name, end, "angle=%d" % dice.randrange(360)])
    for i, name in enumerate(cnts):
        for e, end in enumerate(items[name][1]):
            if (name, end) in cables and dice.random() < 0.8:
                out.append(["cnf", name, end, "ip=10.%d.%d.%d/24" % (
                    50 + nb, e, i + 1)])
        if dice.random() < 0.3:
            out.append(["cnf", name, "eth0", "link=down"])
        if dice.random() < 0.4:
            out.append(["cnf", name, "map", "x=%d" % (i * 50), "y=20", "alt=30"])
    # a lan of a c2c alone waits for the other end
    for lan in sorted({l for (n, _), l in cables.items() if n != C2C}):
        out += [["cnf", lan] + one for one in (
            ["stp=on"], ["note=" + dice.choice(NOTES)], ["x=5", "y=%d" % (
                dice.randrange(900))]) if dice.random() < 0.25]
    return out, cnts


def played(lines):
    """Those lines in one cloonix -, all taken"""
    text = "\n".join(lines) + "\n"
    show("cloonix -        with %d lines on its stdin" % len(lines))
    r = subprocess.run(CLOONIX + ["-"], input=text, capture_output=True,
                       text=True)
    if r.returncode:
        raise Fail("cloonix -: exit %d\n%s" % (r.returncode, r.stderr[-1500:]))


def now(what=""):
    r = cli("dump", "commands", "--ip", quiet=True)
    must(r, "dump commands --ip " + what)
    return [l for l in r.stdout.splitlines() if l.strip()]


def same(had, how):
    has = now(how)
    if sorted(had) != sorted(has):
        raise Fail("LAB_SEED=%d, the net made again %s:\n  missing:\n    %s\n"
                   "  more:\n    %s" % (
                       SEED, how, "\n    ".join(sorted(set(had) - set(has))),
                       "\n    ".join(sorted(set(has) - set(had)))))


def emptied():
    erase(NET)
    wait_topo(C2C, False, net=PEER, timeout=60)


def apply(path, *flags):
    r = cli("apply", path, *flags, ack=120)
    if r.returncode or "Traceback" in r.stderr:
        raise Fail("LAB_SEED=%d, apply %s: exit %d\n%s" % (
            SEED, path, r.returncode, (r.stdout + r.stderr)[-1500:]))
    return r.stdout


def cut_short(path, dice):
    """apply, a ctrl-c once it has said that many lines"""
    after = dice.randrange(1, 30)
    show("cloonix cli %s apply %s      ctrl-c after %d lines" % (NET, path,
                                                                after))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "apply", path], text=True,
                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT)
    said = []
    for line in p.stdout:
        said.append(line)
        if len(said) == after:
            p.send_signal(signal.SIGINT)
    p.wait(120)
    if p.returncode not in (0, 1, 130) or "Traceback" in "".join(said):
        raise Fail("apply, ctrl-c after %d lines: exit %d\n%s" % (
            after, p.returncode, "".join(said[-30:])))


def round_trip(where, nb):
    dice = random.Random(SEED + nb)
    made, cnts = drawn(dice, nb)
    emptied()
    played([shlex.join(["cloonix", "cli", NET] + one) for one in made])
    for name in cnts:
        wait_answer(name)
    had = now()
    first, again = [os.path.join(where, "%d%s" % (nb, d), "lab.yml")
                    for d in "ab"]
    r = cli("dump", "lab", first)
    must(r, "dump lab")
    if r.stderr.strip():
        print("      " + r.stderr.strip().replace("\n", "\n      "))
    emptied()
    apply(first)
    same(had, "by apply")
    must(cli("dump", "lab", again), "dump lab")
    texts = []
    for path in (first, again):
        with open(path) as f:
            texts.append(sorted(f))
    if texts[0] != texts[1]:
        raise Fail("LAB_SEED=%d, dump lab of the net made again differs by:\n%s"
                   % (SEED, "".join(sorted(set(texts[0]) ^ set(texts[1])))))
    if "nothing to do" not in apply(first):
        raise Fail("LAB_SEED=%d, applied twice, something is done" % SEED)
    emptied()
    cut_short(first, dice)
    apply(first)
    same(had, "by an apply cut short, then whole")
    emptied()
    played(had)
    same(had, "by cloonix -")
    print("      %d lines, the same three times" % len(had))
    return first


# a value of 0 or off that is not what the item has when it is made
ZEROS = """add cnt tisubVc eth=2 %s
add tap tisubVt
add a2b tisubVa
add lte tisubVe enbs=2 ues=2
add nr tisubVn gnbs=2 ues=2
add sat tisubVs terminals=2
plug tisubVc eth0 tisubVl
plug tisubVa A tisubVl
cnf tisubVc x=0 y=0
cnf tisubVt x=0 y=0
cnf tisubVc eth0 angle=0
cnf tisubVa B angle=0
cnf tisubVc map x=0 y=0 power=0
cnf tisubVe enb1 x=600 y=0
cnf tisubVe pdn1 nat=off
cnf tisubVe ho=off
cnf tisubVe hyst=0
cnf tisubVe ue1 x=0 y=0
cnf tisubVn dn1 nat=off
cnf tisubVn gnb2 x=0 y=0
cnf tisubVn inactive=0
cnf tisubVs rle_crc=off
cnf tisubVs st1 cra=0
cnf tisubVs gw1 fca=0""" % CNT_ROOTFS


def zeros(where):
    emptied()
    played(["cloonix cli %s %s" % (NET, l) for l in ZEROS.split("\n")])
    wait_answer("tisubVc")
    had, path = now(), os.path.join(where, "zeros", "lab.yml")
    ssh("tisubVc", "ip addr add 10.60.0.1/24 dev eth1")
    r = cli("dump", "lab", path)
    must(r, "dump lab")
    if "tisubVc has eth1 10.60.0.1/24, on no link" not in r.stderr:
        raise Fail("an address on no link is not in the file, not said: %s"
                   % r.stderr)
    emptied()
    apply(path)
    same(had, "by apply")
    if "nothing to do" not in apply(path):
        raise Fail("applied twice, something is done")


def spoiled(text, dice):
    rows = text.split("\n")
    for _ in range(dice.choice((1, 1, 2, 3))):
        i, how = dice.randrange(len(rows)), dice.randrange(8)
        row = rows[i]
        at = dice.randrange(len(row) + 1)
        if how == 0 and len(rows) > 1:
            rows.pop(i)
        elif how == 1:
            rows.insert(i, dice.choice(rows))
        elif how == 2:
            rows[i] = " " * dice.randrange(9) + row.lstrip()
        elif how == 3:
            rows[i] = row.partition(":")[0] + ": " + dice.choice(FRAG)
        elif how == 4:
            rows[i] = row.partition(":")[0] + ":"
        elif how == 5:
            words = row.split(" ")
            words[dice.randrange(len(words))] = dice.choice(FRAG)
            rows[i] = " ".join(words)
        else:
            rows[i] = row[:at] + dice.choice(FRAG) + row[at + dice.randrange(3):]
    return "\n".join(rows)


def by_hand(path):
    dice, had = random.Random(SEED), now()
    with open(path) as f:
        text = f.read()
    hand = os.path.join(os.path.dirname(path), "hand.yml")
    clients, wrong, taken = Clients(CLOONIX), [], 0
    show("%d times the lab spoiled, apply %s --dry" % (SPOILED, hand))
    try:
        for i in range(SPOILED):
            with open(hand, "w") as f:
                f.write(spoiled(text, dice))
            r = clients.run("cli", NET, "apply", hand, "--dry")
            taken += not r.returncode
            if r.returncode not in (0, 1, 2) or "itself broke" in r.stderr or \
               "Error: " in r.stderr or \
               r.returncode and not r.stderr.strip():
                keep = "/tmp/tisub_spoiled_%d_%d.yml" % (SEED, i)
                shutil.copy(hand, keep)
                wrong.append("%s: exit %d %s" % (keep, r.returncode,
                                                 r.stderr.strip()[-400:]))
    finally:
        clients.close()
    if wrong:
        raise Fail("%d of %d:\n%s" % (len(wrong), SPOILED, "\n".join(wrong[:8])))
    if sorted(now()) != sorted(had):
        raise Fail("apply --dry has changed the net")
    print("      %d of %d taken as they are" % (taken, SPOILED))


def lab_random():
    print("      LAB_SEED=%d" % SEED)
    where, paths = tempfile.mkdtemp(prefix="tisub_random_"), []
    try:
        steps(*[("round %d" % nb, lambda nb=nb: paths.append(
            round_trip(where, nb))) for nb in range(ROUNDS)],
              ("zeros", lambda: zeros(where)),
              ("by_hand", lambda: by_hand((paths + [os.path.join(
                  where, "zeros", "lab.yml")])[0])), mend=emptied)
    finally:
        emptied()
        shutil.rmtree(where, ignore_errors=True)


if __name__ == "__main__":
    run("a net at random, given back", lab_random)
