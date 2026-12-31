# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_learn.py - cloonix learn: the exercises fix_* one after the other,
each a network with a fault inside. The same line typed again plays the tests:
they hold and the next one comes, or a hint does. What is done is kept in the
home."""
import contextlib
import glob
import io
import json
import os
import re
import shutil
import sys

# what each is about, the simple ones first
PATH = {"fix_old_name": "names", "fix_half_lan": "masks",
        "fix_wrong_door": "the gateway", "fix_wrong_page": "the lan, arp",
        "fix_no_answer": "routes", "fix_going_round": "routes, the ttl",
        "fix_lost_half": "precise routes", "fix_red_alone": "switches, vlans",
        "fix_closed_port": "a firewall", "fix_big_page": "packet sizes",
        "fix_deaf_router": "OSPF", "fix_idle_session": "BGP"}
KEPT = os.path.join(os.environ.get("XDG_STATE_HOME") or os.path.expanduser(
    "~/.local/state"), "cloonix", "learn.json")

# the client module, cloonix_apply.py and cloonix_try.py; the names of PATH
# that are there; {done: [names], now: the one in hand, net: where, asked: its
# checks}
CL = AP = TRY = None
NAMES, WAS = [], {"done": [], "now": "", "net": "", "asked": 0}


def keep(**what):
    WAS.update(what)
    try:
        os.makedirs(os.path.dirname(KEPT), exist_ok=True)
        with open(KEPT, "w", encoding="utf-8") as f:
            json.dump(WAS, f)
    except OSError as err:
        CL.fault("what is done is not kept", err)


def text_of(name):
    with open(os.path.join(AP.LABS, name, "lab.yml"), encoding="utf-8") as f:
        return f.read()


def following(last=""):
    """The first not done after that one, else after the one in hand."""
    last = last or WAS["now"]
    at = NAMES.index(last) + 1 if last else 0
    return next((n for n in NAMES[at:] + NAMES[:at] if n not in WAS["done"] and
                 n != last), "")


def listing():
    print("Each exercise is a network with a fault, to find and to repair:")
    for nb, name in enumerate(NAMES, 1):
        print("%2d %-5s %-17s %-16s %s" % (
            nb, "done" if name in WAS["done"] else
            "now" if name == WAS["now"] else "", name, PATH[name],
            "".join(re.findall(r"find the fault: (.*)", text_of(name)))))
    nb = len(WAS["done"])
    print("%d of %d done%s" % (nb, len(NAMES), ", what is next:\ncloonix learn"
                               if nb < len(NAMES) else "."))
    return 0


def look(lab):
    """The next hint of the lines of its try, then the answer."""
    nb, hints = WAS["asked"] - 1, [t for t in lab.tries if "answer" not in t[0]]
    if nb >= len(hints):
        print("\nThe answer, when you have searched:\ncloonix learn answer")
        return
    print("\nWhere to look: %s" % hints[nb][0])
    for one in hints[nb][1]:
        print("cloonix cli %s %s" % (AP.LAB.NET, one))


def held():
    with AP.LAB.door() as door:
        return {w[5] for w in CL.commands_now(door) if w[3:4] == ["add"]}


def made(lab, name, *flags):
    """The net made to be the exercise, True when it is; its lines are shown
    when it is not: the fault is among them."""
    out, err = (io.TextIOWrapper(io.BytesIO(), "utf-8", "replace",
                                 write_through=True) for _ in "oe")
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = AP.apply_lab(lab, name, flags, None)
    except SystemExit:
        code = 1
    said = err.buffer.getvalue().decode("utf-8", "replace")
    # a command that the image has not: another fault than that of the exercise
    if code or "is not whole" in said:
        sys.stderr.write(said)
        return False
    return True


def begin(lab, name, net):
    """The network of an exercise in the place of what the net holds."""
    there = held()
    # those of the exercise in hand may go unasked
    ours = re.findall(r"^    (\w+):", text_of(WAS["now"]), re.M) if \
        WAS["now"] and net == WAS["net"] else ()
    if there.difference(ours) and not TRY.yes(
            "%s holds %s: deleted, for the exercise?" % (
                net, " ".join(sorted(there)[:8]))):
        return CL.fault("%s holds a network, left as it is: %s" % (
            net, " ".join(sorted(there)[:8])), "", (
                "cloonix cli %s del all" % net, "cloonix learn " + name))
    print("%s, %s\n\n%s\n" % (name, PATH[name], lab.about.partition(
        "find the fault: ")[2]))
    try:
        AP.images(lab, False)
    except SystemExit:
        return CL.fault("%s wants an image that is not got; another one" % name,
                        "", ("cloonix learn " + (following(name) or "list"),),
                        CL.EXIT_REFUSED)
    print("its network is being made on %s ..." % net, flush=True)
    keep(now=name, net=net, asked=0)
    if there and CL.do_msg(*CL.resolve(net, AP.NETS), ["del", "all"], 15, False,
                           None, AP.NETS, net) or not made(lab, name, "--only"):
        return CL.fault("%s is not made, why is above; another one" % name, "",
                        ("cloonix learn " + (following() or "list"),),
                        CL.EXIT_REFUSED)
    AP.play(lab)
    print("\nFind why, and repair it in the machine at fault; a shell in one of "
          "%s:\ncloonix cli %s ssh %s\nThen, or for a hint:\ncloonix learn" % (
              " ".join(lab.nodes), net, [*lab.nodes][0]))
    return 0


def check(lab, name):
    """The tests of the one in hand; when they hold, what it was, the next."""
    print("%s, %s" % (name, PATH[name]))
    # what a ctrl-c has cut is finished, what was typed is left
    if not made(lab, name) or AP.play(lab):
        keep(asked=WAS["asked"] + 1)
        look(lab)
        print("Then again:\ncloonix learn")
        return CL.EXIT_REFUSED
    print("\nBravo, %s is repaired. What it was:\n%s\n" % (
        name, answer(name).partition("\n\n")[0]))
    keep(done=[n for n in NAMES if n in WAS["done"] + [name]])
    after = following()
    if not after:
        return listing()
    print("%d of %d done, the next is about %s:\ncloonix learn" % (
        len(WAS["done"]), len(NAMES), PATH[after]))
    return 0


def answer(name):
    with open(glob.glob(os.path.join(AP.LABS, name, "*", "answer"))[0],
              encoding="utf-8") as f:
        return f.read().strip()


def run(client, nets, words):
    global CL, AP, TRY
    CL, word = client, " ".join(words).replace("next", "")
    AP, TRY = (CL.needed(n, "learn") for n in ("cloonix_apply", "cloonix_try"))
    NAMES.extend(n for n in PATH if n in AP.labs())
    with contextlib.suppress(OSError, ValueError, TypeError):
        with open(KEPT, encoding="utf-8") as f:
            WAS.update(json.load(f))
    now = WAS["now"] = WAS["now"] if WAS["now"] in NAMES else ""
    if not NAMES:
        print("The exercises are in the plain toy, not in this one:\nwget %s/"
              "cloonix-toy.tar.xz\ntar xf cloonix-toy.tar.xz\n./cloonix-toy/bin"
              "/cloonix learn" % CL.needed("cloonix_get", "learn").site())
        return CL.EXIT_LOCAL
    if word == "list":
        return listing()
    if word == "answer" and now:
        print("%s\n\nThen:\ncloonix learn" % answer(now))
        return 0
    if word.isdigit() and 0 < int(word) <= len(NAMES):
        word = NAMES[int(word) - 1]
    if word not in ("", "again", *NAMES):
        return CL.fault("no exercise is called %s%s" % (
            word, CL.near(word, NAMES)), "",
                        ("cloonix learn", "cloonix learn list"))
    CL.toy_set_up("", nets)
    get = CL.needed("cloonix_get", "learn")
    toy = get.toy()
    if toy and not get.in_bulk(TRY.IMAGE, get.BULK):
        AP.IMAGE = "self_rootfs"
    if toy and shutil.which("cloonix") is None:
        print("export PATH=%s:$PATH\n" % CL.HERE)
    if not toy and not CL.find_cloonfs():
        return CL.do_start(["nemo"], nets)
    net = TRY.the_net(CL, nets, "" if toy or WAS["net"] not in nets else
                      WAS["net"], toy)
    if not CL.probe_net(nets[net], 2)[0] and TRY.client(CL, "start", net) \
            .returncode:
        return CL.EXIT_REFUSED
    CL.ctx_set(net=net, nets=nets, argv=["learn"])
    AP.load(CL, (*CL.resolve(net, nets), net), nets)
    name = word if word in NAMES else now if word or now not in WAS[
        "done"] else ""
    name = name or following()
    if not name:
        return listing()
    with AP.lab_at(os.path.join(AP.LABS, name)) as lab:
        if name == now and word != "again" and name not in WAS["done"] and \
           set(lab.nodes) <= held():
            return check(lab, name)
        return begin(lab, name, net)
