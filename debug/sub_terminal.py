#!/usr/bin/env python3
"""sub_terminal - what the client shows in a terminal, read as a person reads
it: a pty, a small screen that follows its sequences, keys typed.

  files      the two panes of files, a guest beside this machine: what is
             listed, F1 its keys, tab, F9 a path that is there and one that
             is not, F7, F5 a directory and a file up, F8 a no then a yes,
             into a directory and out of it, the window made smaller, F10;
             the terminal given back as it was
  here       F7 and F8 on this machine, a link taken away and not what it
             leads to, a directory that is not ours, ctrl-c in a copy
  gone       the guest deleted under its pane: each key says why, F10 leaves
  refused    files of a guest that is not there, with no terminal, of three
  guide      cloonix alone and cli <net> alone: the words that fit, tab, the
             line typed is played, a demo by its name; enter, ctrl-d and
             ctrl-c leave it
  meant      a verb misspelled: the line that is meant, played after enter,
             not after a no
  words      the progress of an scp, a program that the image has not, the
             name of a machine given to ping
  check      cloonix check on this machine: the two nets up, the images
             counted, the port of a third held by another program named with
             the net that cannot start
"""
import codecs
import fcntl
import pty
import select
import termios

from sublib import *
from sub_net_stop import held

G, O, L = "tisubTmg", "tisubTmo", "tisubTml"
D = "/tmp/tisubTm"
UP, DOWN, HOME, END = b"\x1b[A", b"\x1b[B", b"\x1b[H", b"\x1b[F"
F1, F2, F5, F7 = b"\x1bOP", b"\x1bOQ", b"\x1b[15~", b"\x1b[18~"
F8, F9, F10 = b"\x1b[19~", b"\x1b[20~", b"\x1b[21~"


class Term:
    """The client on a pty, and the screen that it draws."""

    def __init__(self, *words, rows=30, cols=100, cwd=None):
        self.line = " ".join(("cloonix",) + words)
        show(self.line + "     in a terminal")
        self.rows, self.cols, self.alt, self.cursor = rows, cols, False, True
        self.main, self.left, self.todo = None, None, ""
        self.utf8 = codecs.getincrementaldecoder("utf-8")("replace")
        self.wipe()
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            try:
                fcntl.ioctl(0, termios.TIOCSWINSZ,
                            struct.pack("HHHH", rows, cols, 0, 0))
                env = {k: v for k, v in os.environ.items()
                       if k not in ("COLUMNS", "LINES")}
                env.update(TERM="xterm", LC_ALL="C.UTF-8")
                os.chdir(cwd or "/tmp")
                os.execvpe(CLOONIX[0], CLOONIX + list(words), env)
            finally:
                os._exit(127)
        self.sane = termios.tcgetattr(self.fd)[3]

    def wipe(self):
        self.at = [[" "] * self.cols for _ in range(self.rows)]
        self.r = self.c = 0

    def put(self, text):
        """The sequences that cloonix and readline use, no more."""
        text, i = self.todo + text, 0
        self.todo = ""
        while i < len(text):
            one = text[i]
            if one == "\x1b":
                m = re.compile(r"\x1b(?:\[([?>=]?)([0-9;]*)([@-~])|[()].|"
                               r"[=>78])").match(text, i)
                if not m:
                    self.todo = text[i:]
                    return
                i = m.end()
                if m.group(3):
                    self.sequence(*m.groups())
                continue
            i += 1
            if one == "\r":
                self.c = 0
            elif one == "\n":
                self.r += 1
                if self.r == self.rows:
                    self.r -= 1
                    self.at = self.at[1:] + [[" "] * self.cols]
            elif one == "\b":
                self.c = max(0, self.c - 1)
            elif one >= " ":
                if self.c == self.cols:
                    self.c = 0
                    self.put("\n")
                self.at[self.r][self.c] = one
                self.c += 1

    def sequence(self, mark, nums, what):
        n = [int(x or 0) for x in nums.split(";")]
        if mark == "?" and n[0] == 1049:
            if what == "h":
                self.main = self.at
                self.wipe()
            elif self.main:
                self.at = self.main
            self.alt = what == "h"
        elif mark == "?" and n[0] == 25:
            self.cursor = what == "h"
        elif mark:
            return
        elif what == "H":
            n = (n + [1])[:2]
            self.r = min(max(n[0], 1), self.rows) - 1
            self.c = min(max(n[1], 1), self.cols) - 1
        elif what == "J" and n[0] == 2:
            self.at = [[" "] * self.cols for _ in range(self.rows)]
        elif what in "JK":
            self.at[self.r][self.c:] = [" "] * (self.cols - self.c)
        elif what == "G":
            self.c = min(max(n[0], 1), self.cols) - 1
        elif what in "P@":
            row, k = self.at[self.r], n[0] or 1
            new = [" "] * k
            row[self.c:] = (row[self.c + k:] + new if what == "P" else
                            new + row[self.c:])[:self.cols - self.c]
        elif what in "CD":
            self.c = min(max(self.c + (n[0] or 1) * (1 if what == "C" else
                                                     -1), 0), self.cols - 1)

    def text(self):
        return "\n".join("".join(r).rstrip() for r in self.at)

    def read(self, secs):
        """What comes within secs; False once the client has closed."""
        if self.fd is None or not select.select([self.fd], [], [], secs)[0]:
            return self.fd is not None
        try:
            got = os.read(self.fd, 65536)
        except OSError:
            got = b""
        self.put(self.utf8.decode(got))
        return bool(got)

    def shows(self, *want, off=None, secs=60):
        """Each regex of want is on the screen, off is not."""
        end, lives = time.time() + secs, True
        while True:
            text = self.text()
            miss = ["no %r" % w for w in want if not re.search(w, text, re.M)]
            if off and re.search(off, text, re.M):
                miss.append("%r still" % off)
            if not miss:
                return text
            if not lives or time.time() > end:
                raise Fail("%s: %s on the screen in %d s:\n%s"
                           % (self.line, miss[0], secs, text.rstrip()))
            lives = self.read(0.3)

    def asks(self, *want):
        """A prompt: a person never types in the same millisecond."""
        self.shows(*want)
        time.sleep(0.3)

    def typed(self, keys, *want, **kw):
        """keys typed, then want on the screen"""
        os.write(self.fd, keys)
        return self.shows(*want, **kw)

    def again(self, keys, *want):
        """Typed once more each 5 s, as a person does: a key typed before its
        question is dropped, a ctrl-c just before a call that waits is lost."""
        for _ in range(11):
            try:
                return self.typed(keys, *want, secs=5)
            except Fail:
                pass
        return self.typed(keys, *want)

    def lines_mode(self, secs=60):
        """The program has left the raw mode: a ctrl-c is a signal again."""
        end = time.time() + secs
        while not termios.tcgetattr(self.fd)[3] & termios.ISIG:
            if time.time() > end:
                raise Fail("%s: still in raw mode after %d s" % (self.line, secs))
            self.read(0.05)

    def size(self, rows, cols):
        self.rows, self.cols = rows, cols
        self.wipe()
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ,
                    struct.pack("HHHH", rows, cols, 0, 0))

    def ends(self, code, secs=60, again=b""):
        """It ends by code, the terminal as it was; again, keys typed once
        more each 3 s, as a person does whose key fell between two modes."""
        end, nb = time.time() + secs, 1
        while True:
            pid, st = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                break
            if time.time() > end:
                raise Fail("%s: still there after %d s:\n%s"
                           % (self.line, secs, self.text().rstrip()))
            if again and time.time() > end - secs + 3 * nb:
                nb += 1
                os.write(self.fd, again)
            self.read(0.2)
        self.pid = 0
        while select.select([self.fd], [], [], 0)[0] and self.read(0):
            pass
        got = os.waitstatus_to_exitcode(st)
        text = self.text().rstrip()
        if got != code or "Traceback" in text or "itself broke" in text:
            raise Fail("%s: exit %d, %d wanted:\n%s" % (self.line, got, code,
                                                        text))
        if self.alt or not self.cursor:
            raise Fail("%s: ended in the full screen or with no cursor"
                       % self.line)
        return text

    def close(self):
        if self.pid:
            os.kill(self.pid, 9)
            os.waitpid(self.pid, 0)
        os.close(self.fd)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def there(path):
    return ssh(G, "cat '%s' 2>&1; ls -d '%s' 2>&1" % (path, path),
               check=False, quiet=True)


def t_files():
    ssh(G, "rm -rf %s; mkdir -p %s/old" % (D, D))
    with tempfile.TemporaryDirectory(prefix="tisub_term") as here:
        os.mkdir(os.path.join(here, "box"))
        for name in ("box/in", "hello"):
            with open(os.path.join(here, name), "w") as f:
                f.write("of " + name)
        with Term("cli", NET, "files", G, cwd=here) as t:
            text = t.shows("F1 for the keys", G + "   guest", r"/box .*SUB-DIR",
                           r" hello .* 8 B", "2 items", "10Quit")
            row = next(l for l in text.splitlines() if "hello" in l)
            if row.index("hello") > 50:
                raise Fail("this machine is not at the left:\n" + text)
            t.typed(F1, "the other pane becomes", "< Ok >",
                    "q when the terminal keeps F10 for itself")
            t.typed(b" ", "2 items", off="becomes")
            t.typed(b"\t" + F9, "Change directory")
            t.typed(b"\x7f" * 40 + D.encode() + b"\r", D, "/old .*SUB-DIR",
                    "1 item ")
            t.typed(b"g/none\r", "none.*No such file")
            t.typed(F7 + b"a b\r", "created a b", "/a b .*SUB-DIR")
            # to this machine: the directory, then the file
            t.typed(b"\t" + HOME + DOWN + F5, "copied box", "││/box ")
            t.typed(END + F5, "copied hello", "││ hello ")
            for name in ("box/in", "hello"):
                if "of " + name not in there(D + "/" + name):
                    raise Fail("F5 of %s: %s" % (name, there(D + "/" + name)))
            t.typed(b"\t" + END + F8, 'Delete "hello"')
            t.typed(b"n", "left alone")
            t.typed(b"dy", "deleted hello", "3 items")
            if "No such" not in there(D + "/hello"):
                raise Fail("F8 of hello: %s" % there(D + "/hello"))
            t.typed(HOME + DOWN + b"\r", D + "/a b ", "0 items")
            t.typed(b"\x7f", D + " ", "3 items")
            t.size(20, 70)
            text = t.typed(F2, "/a b .*SUB-DIR", "3 items", "10Quit")
            if len(text.splitlines()) > 20 or "guest" not in \
                    text.splitlines()[0]:
                raise Fail("a window of 20 x 70:\n" + text)
            os.write(t.fd, F10)
            t.ends(0)
            if termios.tcgetattr(t.fd)[3] != t.sane:
                raise Fail("files leaves the terminal with no echo")
            if sorted(os.listdir(here)) != ["box", "hello"]:
                raise Fail("files changed this side: %s" % os.listdir(here))


def t_here():
    """The pane of this machine, and a ctrl-c in a copy that hangs: a fifo
    that nobody writes."""
    with tempfile.TemporaryDirectory(prefix="tisub_term") as here:
        path = lambda name: os.path.join(here, name)
        os.mkdir(path("box"))
        os.symlink("box", path("zlink"))
        os.mkfifo(path("pipe"))
        if os.getuid():
            os.mkdir(path("ashut"), 0)
        with Term("cli", NET, "files", G, cwd=here) as t:
            t.shows("F1 for the keys", "@zlink")
            if os.getuid():
                t.typed(HOME + DOWN + b"\r", "Permission denied: .*ashut")
            t.typed(F7 + "é t".encode() + b"\r", "created é t", "/é t ")
            t.typed(F8 + b"y", "deleted é t", off="/é t ")
            t.typed(END + F8 + b"y", "deleted zlink", off="@zlink")
            if sorted(set(os.listdir(here)) - {"ashut"}) != ["box", "pipe"]:
                raise Fail("the directory after F7 and F8: %s"
                           % os.listdir(here))
            t.typed(END + F5, off="10Quit")
            t.lines_mode()
            t.again(b"\x03", "that failed, press a key")
            t.again(b" ", "pipe was not copied", "10Quit")
            t.typed(HOME + DOWN * 2 + b"q" if os.getuid() else b"q")
            t.ends(0)


def t_gone():
    add_cnt(O, "v")
    wait_answer(O)
    with tempfile.TemporaryDirectory(prefix="tisub_term") as here:
        with open(os.path.join(here, "hello"), "w") as f:
            f.write("x")
        with Term("cli", NET, "files", O, cwd=here) as t:
            t.shows("F1 for the keys")
            delete(O)
            for keys in (b"\t" + F2, HOME + b"\r", F7 + b"new\r"):
                t.typed(b"\t\t", off="no machine")
                t.typed(keys, "no machine of that name in the net *$")
            t.typed(b"\t" + END + F5, "that failed, press a key")
            t.again(b" ", "10Quit")
            os.write(t.fd, b"q")
            t.ends(0)


def t_refused():
    with Term("cli", NET, "files", "tisubNo") as t:
        said = t.ends(2)
    if "tisubNo" not in said and "name_not_found" not in said:
        raise Fail("files of nobody: " + said)
    for words, text in (((G,), "files needs a terminal"),
                        ((G, G, G), "files wants a guest name, or two"),
                        ((), "files wants a guest name")):
        r = cli("files", *words)
        if r.returncode != 2 or text not in r.stderr:
            raise Fail("files %s: exit %d, %s" % (words, r.returncode,
                                                  r.stderr))


def t_guide():
    with Term() as t:
        t.asks("a first network, from nothing", r"^cloonix$")
        t.typed(b"lis\t", "^cloonix list")
        t.typed(b"0\r", r"\| %s +127" % NET)
        t.ends(0)
    with Term("cli", NET) as t:
        t.asks("copy files to or from a guest", r"^cloonix cli %s$" % NET)
        t.typed(b"dum\tcom\t", "^cloonix cli %s dump commands" % NET)
        t.typed(b"\r", "^cloonix cli %s add cnt %s" % (NET, G))
        t.ends(0)
    # the demos, a place of the name at each tab
    with tempfile.TemporaryDirectory(prefix="tisub_term") as here:
        os.mkdir(os.path.join(here, "tisub_area"))
        for name in ("one", "two"):
            with open(os.path.join(here, "tisub_area", name + ".py"),
                      "w") as f:
                f.write("#!/usr/bin/env python3\n\"\"\"The demo %s\"\"\"\n"
                        "print('%s is' + ' played')\n" % (name, name))
        old = os.environ.get("CLOONIX_DEMO_DIR")
        os.environ["CLOONIX_DEMO_DIR"] = here
        try:
            with Term("cli", NET, "demo", "tisub_area") as t:
                t.asks(r"^cloonix cli %s demo tisub_area <demo>" % NET,
                       r"one\.py +The demo one", r"two\.py +The demo two")
                t.typed(b"tw\t", r"demo tisub_area two\.py")
                t.typed(b"\r", "two is played")
                t.ends(0)
        finally:
            os.environ.pop("CLOONIX_DEMO_DIR")
            if old:
                os.environ["CLOONIX_DEMO_DIR"] = old
    # ctrl-u first: a ctrl-d ends an empty line only
    for keys in (b"\r", b"\x15\x04", b"\x03"):
        with Term("cli", NET, "add") as t:
            t.asks("add container box", r"^cloonix cli %s add$" % NET)
            os.write(t.fd, keys)
            t.ends(2, again=keys)


def t_meant():
    for keys, code, on in ((b"n\r", 2, False), (b"\r", 0, True)):
        with Term("cli", NET, "pulg", G, "eth0", L) as t:
            t.shows(r"^cloonix cli %s plug %s eth0 %s$" % (NET, G, L),
                    r"this line\? \[Y/n\]")
            os.write(t.fd, keys)
            t.ends(code)
        if ("plug %s eth0 %s" % (G, L) in dump_list()) != on:
            raise Fail("%r after the line: the plug %s" % (
                keys, "is not made" if on else "is made"))
    must(cli("unplug", G, "eth0"), "unplug")


def t_words():
    with tempfile.NamedTemporaryFile(prefix="tisub_big") as f:
        f.truncate(20 << 20)
        with Term("cli", NET, "scp", f.name, G + ":/tmp/big") as t:
            text = t.ends(0)
    if not re.search(r"20\.0 MB / 20\.0 MB  100%.*\n/tmp/big$", text):
        raise Fail("scp of 20 MB says: " + text)
    ssh(G, "rm /tmp/big")
    for cmd, text in (("tisubnone x", "has no tisubnone$"),
                      ("vtysh -c 'show ver'", "has no vtysh; frr_trixie has "
                       "it: add cnt <name> eth=1 frr_trixie")):
        if has(G, cmd.split()[0]):
            continue
        with Term("cli", NET, "ssh", G, cmd) as t:
            if not re.search(text, t.ends(127)):
                raise Fail("ssh %s says: %s" % (cmd, t.text()))
    must(cli("add", "nat", O), "add nat")
    r = cli("ssh", G, "ping -c 1 -W 1 " + O)
    if r.returncode == 0 or "cloonix cli %s why %s %s\n" % (NET, G, O) not in \
            r.stderr:
        raise Fail("ping by a name: exit %d, %s" % (r.returncode, r.stderr))
    delete(O)


def checked():
    show("cloonix check")
    r = subprocess.run(CLOONIX + ["check"], capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=60)
    lines = r.stdout.splitlines()
    bad = sum(l.startswith("ko ") for l in lines)
    if r.returncode != (1 if bad else 0) or r.stderr or not lines or \
            not lines[-1].startswith("%d to repair" % bad if bad else
                                     "nothing to repair"):
        raise Fail("check: exit %d, %d ko\n%s%s" % (r.returncode, bad,
                                                    r.stdout, r.stderr))
    return r.stdout


def t_check():
    said = checked()
    up = re.search(r"^ok   ports +up: ([^;\n]*)", said, re.M)
    if not up or NET not in up.group(1).split():
        raise Fail("check does not see %s up:\n%s" % (NET, said))
    one = re.search(r"^ok   \S+bulk +(\d+) image", said, re.M)
    full = [n for n in os.listdir(BULK) if n[0] != "." and (
        n.endswith((".qcow2", ".tar.gz")) or
        os.path.exists(os.path.join(BULK, n, "bin")))]
    if full and (not one or int(one.group(1)) != len(full)):
        raise Fail("check: %d images in %s:\n%s" % (len(full), BULK, said))
    free = re.search(r"free: (\S+)", said)
    if not free:
        raise Skip("no net of the config is free")
    third = free.group(1)
    with held(cfg_value(third, "cloonix_web")):
        said = checked()
    if not re.search(r"^ko   port %s +taken by another program: the net %s "
                     r"cannot start\nsudo ss" % (cfg_value(
                         third, "cloonix_web"), third), said, re.M):
        raise Fail("check, the web port of %s taken:\n%s" % (third, said))


def sub_terminal():
    clean(G, O)
    try:
        add_cnt(G, "v")
        wait_answer(G)
        steps(t_files, t_here, t_gone, t_refused, t_guide, t_meant, t_words, t_check)
        delete(G)
    finally:
        clean(G, O)


if __name__ == "__main__":
    run("what a terminal shows", sub_terminal)
