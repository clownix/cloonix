#!/usr/bin/env python3
"""sub_cli_monkey - lines of the client drawn at random from its own grammar
and spoiled as a user does. On a third net of this machine, its log in a
socket of the test, as sub_daemon_lost; skipped in a toy.

  alone     MONKEY_SECS (40) of lines one after the other, each spoiled or not:
            a word missing, twice, moved, in capitals, with a slip, empty, in
            utf-8, in no utf-8, very long, a number negative, huge or with
            letters, a file missing, empty, binary, not readable, a directory;
            stdin empty, a file or closed. Each ends, by 0 or a refusal with
            its sentence, no traceback; one refused has changed nothing
  crowd     a third of that time, three at once, ctrl-c at any moment, stdout
            a pipe that its reader has closed or a disk that is full
  ctrl_c    the program itself, stopped from its first instruction on
  coherent  dump json, topo and drawing name the items of dump commands, each
            cable of it is in the json; del all leaves nothing

MONKEY_SEED plays the same dice again: it is printed.
"""
import random
import shlex
import signal
import tempfile
import warnings
from sublib import *
import sub_daemon_lost as lost
from sub_net_stop import free_net

SECS = env_i("MONKEY_SECS", 40)
SEED = env_i("MONKEY_SEED", int(time.time()) % 100000)
NAMES = ["tisubZ%d" % i for i in range(7)]
LANS = ["tisubZl%d" % i for i in range(3)]
KINDS = ("cnt", "cnt", "tap", "nat", "a2b", "sat", "lte", "nr", "bt")
# they end by a ctrl-c
ENDLESS = ("sniff", "open", "outage", "trace", "wait")
CLIENT = COMP = DICE = WHERE = None
FILES = ("none.yml", "empty.yml", "binary.yml", "closed.yml", "dir", "wrong.yml",
         "lab.yml", "checks.txt")
LAB = """nodes:
    tisubZ5: {image: %s}
links:
    tisubZl2: [tisubZ5 10.9.0.1/24]
tests:
    - tisubZ5 true
"""


def endless(word):
    """That verb, written short or not."""
    return len(word) > 2 and any(v.startswith(word.lower()) for v in ENDLESS)


def files():
    """Those a line may name, in the directory where it is typed."""
    for name, data in (("empty.yml", b""), ("binary.yml", bytes(range(256)) * 9),
                       ("closed.yml", b"nodes:\n"), ("lab.yml", (
                           LAB % CNT_ROOTFS).encode()),
                       ("wrong.yml", (LAB % CNT_ROOTFS).replace("tisubZ5 10",
                                      "tisubZ 10").encode()),
                       ("checks.txt", b"tisubZ0 true within 1\n")):
        with open(os.path.join(WHERE, name), "wb") as f:
            f.write(data)
    os.chmod(os.path.join(WHERE, "closed.yml"), 0)
    os.mkdir(os.path.join(WHERE, "dir"))


def itf():
    return DICE.choice(("eth0", "eth0", "eth1", "A", "B", "gw1", "st1", "pdn1",
                        "dn1", "ue1", "wlan0", "0"))


def setting():
    """The words after cnf <name>, from the tables of the client."""
    kind = DICE.choice(sorted(COMP.COMPLETE_CNF))
    keys = [k for k in COMP.COMPLETE_CNF[kind] if "=" in k or k == "show"]
    more = [k for k in COMP.COMPLETE_MAP_KEYS if "=" in k and "path" not in k]
    return DICE.choice((
        [DICE.choice(keys)], [itf(), DICE.choice(keys)],
        [itf(), DICE.choice(list(COMP.COMPLETE_SNIFF))],
        ["map"] + DICE.sample(more, 2), ["map", "off"],
        ["map", "path=" + DICE.choice(FILES)],
        [DICE.choice(("A2B", "B2A")), "delay=3", "loss=%d" % DICE.randrange(9)],
        ["profile=" + DICE.choice(FILES)], ["x=%d" % DICE.randrange(500), "y=7"],
        ["note=" + DICE.choice(("here", "a b", "l'été", '"'))],
        ["link=down"], ["link=up"], ["angle=90"],
        [itf(), "ip=10.9.0.%d/24" % DICE.randrange(256)]))


def line():
    """The words of a right line, or nearly, after cloonix."""
    name, other, lan = DICE.choice(NAMES), DICE.choice(NAMES), DICE.choice(LANS)
    kind, file = DICE.choice(KINDS), DICE.choice(FILES)
    more = {"cnt": ["eth=%d" % DICE.randrange(1, 4), CNT_ROOTFS],
            "nat": DICE.choice(([], ["publish=%d:80" % DICE.randrange(20000,
                                                                      29000)])),
            "sat": DICE.choice(([], ["gateways=2", "terminals=3"])),
            "lte": DICE.choice(([], ["enbs=2", "ues=3"])),
            "nr": DICE.choice(([], ["gnbs=2", "dns=2"]))}.get(kind, [])
    if DICE.random() < 0.05:
        return DICE.choice((["list", "0"], ["help"], ["help", "cnf"],
                            ["version"], ["cli", lost.X], ["cli"], ["check"],
                            ["--cfg", file, "list", "0"], ["learn", "list"]))
    words = DICE.choice((
        ["add", kind, name] + more, ["add", kind, name] + more,
        ["add", kind, name] + more, ["plug", name, itf(), lan],
        ["plug", name, itf(), lan], ["plug", name, lan],
        ["plug", name, itf(), other, itf()], ["unplug", name, itf()],
        ["unplug", name, itf(), lan], ["cnf", name] + setting(),
        ["cnf", name] + setting(), ["cnf", name] + setting(),
        ["cnf", lan, "stp=on"], ["del", name], ["del", name, other],
        ["dump", DICE.choice(list(COMP.COMPLETE_DUMP))], ["dump", "lans", lan],
        ["dump", "ip", name, other], ["dump", "lab", "new%d.yml" %
                                      DICE.randrange(99)],
        ["dump", "lab", file], ["dump", "commands", "--ip"], ["why", name],
        ["why", name, other], ["why", name, "10.9.0.1", "80"], ["wait", name],
        ["open", name, "80"], ["outage", name, "10.9.0.1"],
        ["ssh", name, "echo", "a b"], ["ssh", name, "nosuch"],
        ["scp", file, name + ":/tmp"], ["scp", name + ":/etc/hosts", file],
        ["sniff", name, itf()], ["sniff", name, itf(), "--count", "icmp"],
        ["sniff", name, "--pcap"], ["trace", "lan"], ["trace", "probe", name],
        ["apply", file], ["apply", file, "--dry"], ["test", file], ["demo"],
        ["demo", "tisubNo/none.py"], ["save", "tisubNo", "tisubNo"],
        ["help", "cnf"], ["rpc", '{"fctident":"list_pid_req","tid":0}']))
    return ["cli", lost.X] + words


def slip(word):
    """One word as fingers type it, or as nobody should."""
    at = DICE.randrange(len(word) + 1)
    key, eq, value = word.partition("=")
    how = DICE.randrange(12)
    if how < 4:
        return (word[:at] + word[at + 1:], word[:at] + "e" + word[at:],
                word[:at] + word[at:at + 2][::-1] + word[at + 2:],
                word.swapcase())[how]
    if how < 7:
        some = DICE.choice(("-1", "0", "99999999999", "9" * 40, "12a", "1.5",
                            "1e9", "nan", "²", "٣", "", "/", ":", "%s", "$HOME"))
        if eq:
            return key + "=" + some
        return word.rstrip("0123456789") + some
    return DICE.choice((
        "", " ", "\n", "=", "-", "--", "--nosuch", "'", '"%s"' % word, word + " ",
        "é" + word, "漢字", "\udcff" + word, "a" * 64, "a" * 300, "b" * 70000,
        word + "\n" + word, word + "\t", "../" + word, word + "/", "*",
        "tisubZ[", key + "=", "all" if word in NAMES else word + "\\"))


def spoiled(words):
    """The line with a mistake or two, the net named as it is most often."""
    words = list(words)
    for _ in range(DICE.choice((1, 1, 1, 2, 3))):
        first = 2 if len(words) > 2 and DICE.random() < 0.9 else 0
        at = DICE.randrange(first, len(words)) if words else 0
        how = DICE.randrange(8)
        if not words or how == 0:
            words.insert(at, slip(DICE.choice(NAMES)))
        elif how == 1:
            words.pop(at)
        elif how == 2:
            words.insert(at, words[at])
        elif how == 3:
            to = DICE.randrange(first, len(words))
            words[at], words[to] = words[to], words[at]
        else:
            words[at] = slip(words[at])
    return words


def allowed(words):
    """Nothing for the interfaces of the host, for its images or for the life
    of the net."""
    said = " ".join(words).lower()
    return not any(w in said for w in ("phy", "start", "stop", "kill", "try",
                                       "docker:")) and \
        words[:1] not in (["get"], ["report"], ["-"]) and \
        "--completion" not in words and \
        (words + [""] * 3)[2] not in ("save", "sav") or "tisubNo" in said


class Line:
    """A line that runs, in a process that has the client loaded already."""

    def __init__(self, words, out="file", stdin=os.devnull, ctrl_c=None):
        self.words, self.ctrl_c = words, ctrl_c
        self.out, self.err = tempfile.TemporaryFile(), tempfile.TemporaryFile()
        self.begun = time.time()
        sys.stdout.flush()
        # a ctrl-c waits for the try of the child
        signal.pthread_sigmask(signal.SIG_BLOCK, (signal.SIGINT,))
        self.pid = os.fork()
        if self.pid == 0:
            self.child(out, stdin)
        signal.pthread_sigmask(signal.SIG_UNBLOCK, (signal.SIGINT,))

    def child(self, out, stdin):
        rc = 3
        try:
            signal.pthread_sigmask(signal.SIG_UNBLOCK, (signal.SIGINT,))
            os.chdir(WHERE)
            os.dup2(os.open(stdin, os.O_RDONLY), 0)
            if out == "gone":
                rfd, wfd = os.pipe()
                os.close(rfd)
            else:
                wfd = self.out.fileno() if out == "file" else \
                    os.open(out, os.O_WRONLY)
            os.dup2(wfd, 1)
            os.dup2(self.err.fileno(), 2)
            sys.argv = ["cloonix"] + self.words
            try:
                CLIENT.run()
            except SystemExit as end:
                rc = end.code or 0
                for one in (sys.stdout, sys.stderr):
                    try:
                        one.flush()
                    except (OSError, ValueError):
                        pass
        except KeyboardInterrupt:
            # before the client had it, or once it was over
            rc = 130
        except BaseException:
            traceback.print_exc()
            sys.stderr.flush()
        finally:
            os._exit(rc)

    def __str__(self):
        text = shlex.join(self.words).encode("utf-8", "backslashreplace") \
            .decode()
        return "cloonix " + (text if len(text) < 300 else
                             "%s... %d characters" % (text[:200], len(text)))

    def ended(self):
        """True once it is; its ctrl-c on the way."""
        pid, status = os.waitpid(self.pid, os.WNOHANG)
        life = time.time() - self.begun
        if pid:
            self.rc = os.waitstatus_to_exitcode(status)
            self.out.seek(0)
            self.err.seek(0)
            self.said = self.out.read().decode(errors="replace")
            self.why = self.err.read().decode(errors="replace")
            self.out.close()
            self.err.close()
            return True
        if self.ctrl_c is not None and life > self.ctrl_c:
            os.kill(self.pid, signal.SIGINT)
            self.ctrl_c = None
            self.begun = time.time()
        elif self.ctrl_c is None and life > 150:
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
            self.rc, self.said, self.why = None, "", "it has not ended"
            return True
        return False

    def played(self):
        while not self.ended():
            time.sleep(0.002)
        return self

    def wrong(self):
        """What is wrong in the way it ended, or None."""
        if self.rc is None:
            return self.why
        for one in ("Traceback", "itself broke", "Exception ignored",
                    "undecodable answer", "NO ANSWER", "gave none",
                    "(none given)"):
            if one in self.why:
                return one
        # that of a guest is any, 255 its link, as for the true scp
        if self.rc not in (0, 1, 2, 130) and self.words[2:3] != ["ssh"] and \
           (self.rc, self.words[2:3]) != (255, ["scp"]):
            return "exit %s" % self.rc
        if self.rc not in (0, 130) and not (self.why + self.said).strip():
            return "exit %d and not a word" % self.rc
        return None


def now():
    got = Line(["cli", lost.X, "dump", "commands"]).played()
    if got.rc:
        raise Fail("dump commands: exit %s %s" % (got.rc, got.why))
    return got.said.splitlines()


def changed(had, has):
    """What is in one alone, less the late end of a del before: the setting
    of a lan whose last cable is gone."""
    there = {w for l in has if " add " in l or " plug " in l
             for w in l.split()[4:]}
    return sorted(("come: " if l in has else "gone: ") + l
                  for l in set(had) ^ set(has)
                  if l in has or " cnf " not in l or l.split()[4] in there)


def draw():
    while True:
        words = line()
        right = DICE.random() < 0.35
        if not right:
            words = spoiled(words)
        if allowed(words):
            return words, right


def told(faults, nb, what):
    if faults:
        raise Fail("%d of %d lines, MONKEY_SEED=%d:\n%s" % (
            len(faults), nb, SEED, "\n".join(faults[:12])))
    print("      %d lines %s" % (nb, what))


def t_alone():
    faults, nb, end = [], 0, time.time() + SECS
    said = {0: 0, 1: 0, 2: 0, 130: 0}
    had, before = now(), None
    while time.time() < end:
        words, right = draw()
        one = Line(words, stdin=DICE.choice((os.devnull, os.devnull, os.path.join(
            WHERE, "binary.yml"), WHERE)), ctrl_c=0.7 if any(
                endless(w) for w in words) else None).played()
        nb += 1
        said[one.rc] = said.get(one.rc, 0) + 1
        why = one.wrong()
        has = now()
        verb = (words + [""] * 3)[2]
        # those that do several things say which are done
        if not why and one.rc in (1, 2) and changed(had, has) and \
           verb not in ("del", "apply") and "sniffed, done now" not in one.why:
            why = "refused, and the net has changed: %s, after %s" % (
                changed(had, has)[:4], before)
        if not why and right and one.rc == 0 and verb in ("add", "del") and \
           any(l.split()[3:6:2] == ["add", words[4 if verb == "add" else 3]]
               for l in has) == (verb == "del"):
            why = "exit 0, and dump commands has not followed"
        had, before = has, one
        if why:
            faults.append("%s\n    %s: %s" % (one, why, (one.why or one.said)
                                              .strip()[-600:]))
    print("      exits: %s" % said)
    told(faults, nb, "one after the other")


def t_crowd():
    faults, nb, end, runs = [], 0, time.time() + SECS / 3, []
    while runs or time.time() < end:
        while len(runs) < 3 and time.time() < end:
            words, _ = draw()
            runs.append(Line(words, DICE.choice(("file", "file", "gone",
                                                 "/dev/full")),
                             ctrl_c=DICE.random() if DICE.random() < 0.5 or any(
                                 endless(w) for w in words) else None))
            nb += 1
        for one in [r for r in runs if r.ended()]:
            runs.remove(one)
            why = one.wrong()
            if why:
                faults.append("%s\n    %s: %s" % (one, why, one.why.strip()
                                                  [-600:]))
        time.sleep(0.002)
    told(faults, nb, "three at once")


def t_ctrl_c():
    """The program itself, from its first instruction on."""
    faults, nb = [], 0
    for argv in ((["help"],) + (["cli", lost.X, "dump", "topo"],) * 2) * 20:
        p = subprocess.Popen(CLOONIX + argv, stdin=subprocess.DEVNULL, text=True,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        time.sleep(DICE.random() * 0.12)
        for _ in range(DICE.choice((1, 1, 2))):
            p.send_signal(signal.SIGINT)
        said = p.communicate(timeout=60)[1]
        nb += p.returncode not in (0, 1)
        # python alone has the ctrl-c before it reads the client
        if "cloonix_client" in said or "out.flush" in said or \
           p.returncode not in (0, 1, 130, -2):
            faults.append("cloonix %s, ctrl-c: exit %d %s" % (
                " ".join(argv), p.returncode, said[-300:]))
    print("      %d of 60 ended by their ctrl-c" % nb)
    told(faults, 60, "with a ctrl-c")


def t_coherent():
    # what a ctrl-c left behind it in the server ends first
    end, had = time.time() + 60, None
    while had != now():
        if time.time() > end:
            raise Fail("the net still changes, a minute after the last line")
        had = now()
        time.sleep(1)
    words = [shlex.split(l) for l in had if l]
    items = {w[5] for w in words if w[3] == "add"}
    whole = ftopo(lost.X)
    there = ti.topo_names(lost.X)
    if there != items:
        raise Fail("dump json and dump commands differ by %s" % sorted(
            there ^ items))
    text = json.dumps(whole)
    for w in words:
        if w[3] == "plug" and '"%s"' % w[-1] not in text:
            raise Fail("the lan of '%s' is not in dump json" % " ".join(w))
    for what in ("topo", "drawing"):
        got = must(cli("dump", what, net=lost.X), "dump " + what)
        lack = [n for n in items if n not in got]
        if lack:
            raise Fail("dump %s has not %s" % (what, lack))
    print("      %d items at the end" % len(items))
    erase(lost.X)
    lost.soon("nothing left of what was deleted", lambda: not [
        x for x in lost.left() if "tisubZ" in x], 60)


def cli_monkey():
    global CLIENT, COMP, DICE, WHERE
    need_bulk()
    if TOY:
        raise Skip("a toy is one net, started by its own command")
    lost.X = free_net()
    DICE = random.Random(SEED)
    CLIENT, COMP = client_modules("client", "completion")
    print("      MONKEY_SEED=%d" % SEED)
    # the thread that reads the log holds no lock that a line may want
    warnings.simplefilter("ignore", DeprecationWarning)
    with tempfile.TemporaryDirectory() as log, \
            tempfile.TemporaryDirectory() as WHERE:
        files()
        lost.log_here(log)
        try:
            lost.started()
            steps(t_alone, t_crowd, t_ctrl_c, t_coherent)
        finally:
            if lost.programs():
                lost.stopped()
            del os.environ["CLOONIX_LOG_SOCKET"]
            more = [l for l in lost.SAID if " KERR: " in l and
                    not re.search("refused|bad filter|oom_score_adj|not logged|"
                                  "json name|asked|hardware virt| TRACE ", l)]
            print("      %d lines of its log are no refusal%s" % (len(more), "".join(
                "\n        " + l[:250] for l in more[:10])))


if __name__ == "__main__":
    run("a monkey at the command line", cli_monkey)
