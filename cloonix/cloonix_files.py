# cloonix_files.py - the two-pane file manager of "cloonix cli <net> files".
import os
import json
import queue
import shlex
import shutil
import tempfile
import threading

ALT_ON = "\x1b[?1049h"
ALT_OFF = "\x1b[?1049l"
CLEAR = "\x1b[2J"
CUR_OFF = "\x1b[?25l"
CUR_ON = "\x1b[?25h"
NORMAL = "\x1b[0m"

BLUE = "\x1b[0;37;44m"      # a panel, and the screen behind it
DIRC = "\x1b[1;37;44m"      # a directory, white and bold
LINK = "\x1b[1;36;44m"      # a symlink, cyan
HEAD = "\x1b[1;33;44m"      # the column titles, yellow
CYAN = "\x1b[0;30;46m"      # the cursor, the top bar, the key labels
KEYNUM = "\x1b[0;37;40m"    # the digits of the key bar
DIALOG = "\x1b[0;30;47m"    # a dialog, black on light grey
DTITLE = "\x1b[1;34;47m"    # its title, blue
SHADOW = "\x1b[0;30;40m"    # what a dialog casts down and to the right

# The size column, wide enough for UP--DIR and for what human() returns.
SIZEW = 9

FKEYS = ("Help", "Reload", "", "", "Copy", "", "Mkdir", "Delete", "GoTo",
         "Quit")

HELP = (
    ("Tab", "the other pane becomes the active one"),
    ("Up Down", "move the cursor, also k and j"),
    ("PgUp PgDn", "a screenful, Home and End the ends of the list"),
    ("Enter", "open the directory under the cursor, also Right"),
    ("Backspace", "up one directory, also Left"),
    ("F5 or c", "copy what is selected into the other pane"),
    ("F7 or m", "make a directory in the active pane"),
    ("F8 or d", "delete what is selected, after a yes"),
    ("F2 or r", "read the directory again"),
    ("g or F9", "type a path to go to, in the active pane"),
    ("F1 or ?", "this"),
    ("F10 or q", "leave, q when the terminal keeps F10 for itself"),
)

def at(row, col):
    return "\x1b[%d;%dH" % (row, col)

# The frame, in the two alphabets mc has.
UNI = {"h": "\u2500", "v": "\u2502", "tl": "\u250c", "tr": "\u2510",
       "bl": "\u2514", "br": "\u2518", "lt": "\u251c", "rt": "\u2524",
       "up": "\u2534"}
ASC = {"h": "-", "v": "|", "tl": "+", "tr": "+", "bl": "+", "br": "+",
       "lt": "+", "rt": "+", "up": "+"}

def clean(text):
    """A name as the screen can take it, a control character is a ?."""
    return "".join(c if c.isprintable() else "?" for c in text)

def frame_set():
    """Which of the two alphabets the terminal can show."""
    charset = (os.environ.get("LC_ALL") or os.environ.get("LC_CTYPE") or
               os.environ.get("LANG") or "")
    if ("." in charset) and ("utf" not in charset.lower()):
        return ASC
    return UNI

# Keys, as names.
SEQ = {
    "[A": "up", "[B": "down", "[C": "right", "[D": "left",
    "[H": "home", "[F": "end",
    "OA": "up", "OB": "down", "OC": "right", "OD": "left",
    "OH": "home", "OF": "end",
    "[1~": "home", "[4~": "end", "[7~": "home", "[8~": "end",
    "[5~": "pgup", "[6~": "pgdn", "[3~": "f8", "[2~": "insert",
    "OP": "f1", "OQ": "f2", "OR": "f3", "OS": "f4",
    "[11~": "f1", "[12~": "f2", "[13~": "f3", "[14~": "f4",
    "[15~": "f5", "[17~": "f6", "[18~": "f7", "[19~": "f8",
    "[20~": "f9", "[21~": "f10",
}

class Keyboard:
    """A thread reads stdin into a queue, whose timeout tells the escape key
    from an arrow."""

    def __init__(self):
        self.q = queue.Queue()
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        while True:
            try:
                # os.read, not sys.stdin: a daemon thread parked in a BufferedReader deadlocks at exit.
                data = os.read(0, 1024)
            except (OSError, ValueError):
                break
            if not data:
                break
            for b in data:
                self.q.put(b)

    def _get(self, timeout=None):
        try:
            return self.q.get(timeout=timeout)
        except queue.Empty:
            return None

    def drain(self):
        while self._get(0) is not None:
            pass

    def key(self):
        b = self._get()
        if b is None:
            return "quit"
        if b != 0x1b:
            if b in (13, 10):
                return "enter"
            if b == 9:
                return "tab"
            if b in (8, 127):
                return "back"
            if b == 3:
                return "quit"        # raw mode: ctrl-c arrives here
            if b >= 0xc0:            # utf-8: the bytes that follow are there
                more = 1 + (b >= 0xe0) + (b >= 0xf0)
                got = [self._get(0.05) or 0 for _ in range(more)]
                return bytes([b] + got).decode("utf-8", "replace")
            return chr(b)
        nxt = self._get(0.05)
        if nxt is None:
            return "esc"
        seq = chr(nxt)
        if seq not in ("[", "O"):
            return "esc"
        while len(seq) < 8:
            if (len(seq) >= 2) and (seq[-1].isalpha() or seq[-1] == "~"):
                # Modifiers come as extra parameters ("[21;3~" for F10+alt): drop them.
                if ";" in seq:
                    if seq[-1] == "~":
                        seq = seq.split(";")[0] + "~"
                    else:
                        seq = seq[0] + seq[-1]
                return SEQ.get(seq, "unknown")
            nxt = self._get(0.05)
            if nxt is None:
                return "unknown"
            seq += chr(nxt)
        return "unknown"

# One directory, read from wherever it is.
def host_list(path):
    rows = []
    path = os.path.abspath(os.path.expanduser(path))
    for name in os.listdir(path):
        full = os.path.join(path, name)
        try:
            st = os.lstat(full)
        except OSError:
            continue
        if os.path.islink(full):
            kind = "l"
        elif os.path.isdir(full):
            kind = "d"
        else:
            kind = "f"
        rows.append({"name": name, "type": kind, "size": st.st_size})
    return rows, path

def guest_list(cli, mkleg, path):
    """One LIST on a leg of its own."""
    with cli.Cxp(mkleg()) as cxp:
        cxp.send(cli.OP_LIST, {"path": path})
        rows, real = [], path
        while True:
            got = cxp.recv()
            if got is None:
                raise IOError("the guest closed the listing")
            op, payload = got
            if op == cli.OP_GENTRY:
                one = json.loads(payload.decode("utf-8", "replace"))
                # a name is joined to a path of this machine by a copy
                if "/" in one["name"] or one["name"] in ("", ".", ".."):
                    raise IOError("the guest lists a name that is a path: %r"
                                  % one["name"])
                rows.append(one)
            elif op == cli.OP_EXIT:
                try:
                    real = json.loads(payload.decode()).get("path") or path
                except ValueError:
                    pass
                return rows, real
            elif op == cli.OP_ERROR:
                raise IOError(cli.guest_says(payload))

class Pane:
    """A directory, a cursor in it, where the window onto it starts; mkleg is
    None for this machine."""

    def __init__(self, tag, lister, mkleg=None):
        self.tag = tag
        self.label = tag        # what the top bar says over this panel
        self.lister = lister
        self.mkleg = mkleg
        self.host = mkleg is None
        self.path = ""
        self.rows = []
        self.cur = 0
        self.top = 0

    def load(self, path=None, keep=None):
        """Read a directory, the cursor on the name keep."""
        want = self.path if path is None else path
        rows, real = self.lister(want)
        rows.sort(key=lambda e: (e.get("type") != "d", e["name"].lower()))
        self.path = real
        self.rows = [{"name": "..", "type": "d", "size": 0}] + rows
        self.cur = 0
        if keep:
            for i, e in enumerate(self.rows):
                if e["name"] == keep:
                    self.cur = i
                    break
        self.top = 0

    def entry(self):
        return self.rows[self.cur] if self.rows else None

    def child(self, name):
        return os.path.join(self.path, name)

    def up(self):
        """To the parent, the cursor on the directory just left."""
        self.load(os.path.dirname(self.path) or "/",
                  keep=os.path.basename(self.path))

    def move(self, delta, height):
        if not self.rows:
            return
        self.cur = max(0, min(len(self.rows) - 1, self.cur + delta))
        if self.cur < self.top:
            self.top = self.cur
        if self.cur >= self.top + height:
            self.top = self.cur - height + 1

class Screen:

    def __init__(self, cli):
        self.cli = cli
        self.fr = frame_set()
        self.cols, self.lines = cli.term_size()

    def resized(self):
        cols, lines = self.cli.term_size()
        if (cols, lines) != (self.cols, self.lines):
            self.cols, self.lines = cols, lines
            return True
        return False

    def body_height(self):
        return max(1, self.lines - 8)

    def cells(self):
        """The two panel widths, together the screen."""
        left = max(20, self.cols // 2)
        return left, max(20, self.cols - left)

    def _room(self, width):
        """What is left of a panel for a name."""
        return max(4, width - SIZEW - 3)

    def _frame(self, width, corners, title, hilite=False):
        """A frame line with a word set into it: the path at the top of a
        panel, the count at the bottom."""
        h = self.fr["h"]
        room = max(4, width - 4)
        if len(title) > room:
            title = "..." + title[-(room - 3):]
        title = " %s " % title if title else ""
        pad = max(0, width - 2 - len(title))
        lead = pad // 2
        return (BLUE + self.fr[corners[0]] + h * lead
                + (CYAN if hilite else BLUE) + title + BLUE
                + h * (pad - lead) + self.fr[corners[1]])

    def _head(self, width):
        v = self.fr["v"]
        return (BLUE + v + HEAD + "%-*s" % (self._room(width), " Name")
                + BLUE + v + HEAD + "Size".center(SIZEW) + BLUE + v)

    def _row(self, pane, idx, width, active):
        """One file: the mark mc puts before a name, the name, and either a
        size or the word that stands where a size would be."""
        room = self._room(width)
        v = self.fr["v"]
        colour, name, size = BLUE, "", ""
        if idx < len(pane.rows):
            e = pane.rows[idx]
            kind = e.get("type")
            name = {"d": "/", "l": "@"}.get(kind, " ") + clean(e["name"])
            if e["name"] == "..":
                size = "UP--DIR"
            elif kind == "d":
                size = "SUB-DIR"
            else:
                size = self.cli.human(e.get("size", 0))
            colour = DIRC if kind == "d" else (LINK if kind == "l" else BLUE)
        if len(name) > room:
            name = name[:room - 1] + "~"
        name = "%-*s" % (room, name)
        size = "%*s" % (SIZEW, size[:SIZEW])
        if active and pane.rows and (idx == pane.cur):
            return BLUE + v + CYAN + name + v + size + BLUE + v
        return BLUE + v + colour + name + BLUE + v + colour + size + BLUE + v

    def _split(self, width):
        h = self.fr["h"]
        return (BLUE + self.fr["lt"] + h * self._room(width) + self.fr["up"]
                + h * SIZEW + self.fr["rt"])

    def _mini(self, pane, width):
        """The line mc keeps under a panel for whatever the cursor is on."""
        e = pane.entry()
        if not e:
            text = ""
        elif e["name"] == "..":
            text = "UP--DIR"
        else:
            what = {"d": "SUB-DIR", "l": "SYMLINK"}.get(
                e.get("type"), self.cli.human(e.get("size", 0)))
            text = "%s  %s" % (clean(e["name"]), what)
        room = max(1, width - 3)
        v = self.fr["v"]
        return BLUE + v + " " + "%-*s" % (room, text[:room]) + v

    def _keybar(self):
        cell = max(4, self.cols // 10)
        out = []
        for i, label in enumerate(FKEYS):
            room = max(4, self.cols - 9 * cell) if i == 9 else cell
            if not label:
                out.append(CYAN + " " * room)
                continue
            out.append(KEYNUM + "%2d" % (i + 1)
                       + CYAN + "%-*s" % (room - 2, label[:room - 2]))
        return "".join(out)

    def paint(self, left, right, active, message):
        wl, wr = self.cells()
        height = self.body_height()
        out = [BLUE, CLEAR, at(1, 1),
               CYAN + " %-*s" % (wl - 1, left.label[:wl - 1])
               + " %-*s" % (wr - 1, right.label[:wr - 1])]
        for pane, width, col in ((left, wl, 1), (right, wr, wl + 1)):
            act = pane is active
            count = max(0, len(pane.rows) - 1)
            out.append(at(2, col)
                       + self._frame(width, ("tl", "tr"), clean(pane.path),
                                     act))
            out.append(at(3, col) + self._head(width))
            for line in range(height):
                out.append(at(4 + line, col)
                           + self._row(pane, pane.top + line, width, act))
            out.append(at(4 + height, col) + self._split(width))
            out.append(at(5 + height, col) + self._mini(pane, width))
            out.append(at(6 + height, col) + self._frame(
                width, ("bl", "br"),
                "%d item%s" % (count, "" if count == 1 else "s")))
        out.append(at(self.lines - 1, 1) + BLUE
                   + " %-*s" % (max(0, self.cols - 1),
                                clean(message.partition("\n")[0])
                                [:self.cols - 1]))
        out.append(at(self.lines, 1) + self._keybar() + NORMAL)
        os.write(1, "".join(out).encode("utf-8", "replace"))

    def _box(self, title, width, height):
        width = max(20, min(width, self.cols - 4))
        row = max(1, (self.lines - height) // 2)
        col = max(1, (self.cols - width) // 2)
        h, v = self.fr["h"], self.fr["v"]
        head = " %s " % title
        pad = max(0, width - 2 - len(head))
        lead = pad // 2
        out = [at(row, col) + DIALOG + self.fr["tl"] + h * lead + DTITLE
               + head + DIALOG + h * (pad - lead) + self.fr["tr"]]
        for i in range(1, height - 1):
            out.append(at(row + i, col) + DIALOG + v + " " * (width - 2) + v)
        out.append(at(row + height - 1, col) + DIALOG + self.fr["bl"]
                   + h * (width - 2) + self.fr["br"])
        if (col + width + 2) <= self.cols:
            for i in range(1, height):
                out.append(at(row + i, col + width) + SHADOW + "  ")
        if (row + height) <= self.lines:
            out.append(at(row + height, col + 2) + SHADOW + " " * width)
        return out, row, col, width

    def _buttons(self, row, col, width, names):
        """The foot of a dialog, the first name the one Enter presses."""
        plain, shown = [], []
        for i, name in enumerate(names):
            one = ("[< %s >]" % name) if not i else ("[ %s ]" % name)
            plain.append(one)
            shown.append((CYAN if not i else DIALOG) + one)
        pad = max(0, (width - 2 - len("   ".join(plain))) // 2)
        return at(row, col + 1) + DIALOG + " " * pad + "   ".join(shown)

    def dialog(self, title, prompt, seed, keys):
        """One typed line: a path to go to, a name to create."""
        width = min(max(46, len(prompt) + 10), self.cols - 4)
        text = seed
        while True:
            out, row, col, width = self._box(title, width, 7)
            field = width - 6
            shown = clean(text[-field:])
            out.append(at(row + 2, col + 3) + DIALOG
                       + prompt[:width - 6])
            out.append(at(row + 3, col + 3) + CYAN + "%-*s" % (field, shown))
            out.append(self._buttons(row + 5, col, width, ("Ok", "Cancel")))
            out.append(at(row + 3, col + 3 + min(field - 1, len(shown)))
                       + CUR_ON)
            os.write(1, "".join(out).encode("utf-8", "replace"))
            k = keys.key()
            os.write(1, CUR_OFF.encode())
            if k == "enter":
                return text
            if k in ("esc", "quit"):
                return None
            if k == "back":
                text = text[:-1]
            elif (len(k) == 1) and k.isprintable():
                text += k

    def confirm(self, title, question, keys):
        """Yes or no: y or Enter, n or Esc."""
        width = min(max(46, len(question) + 10), self.cols - 4)
        out, row, col, width = self._box(title, width, 6)
        out.append(at(row + 2, col + 3) + DIALOG
                   + clean(question)[:width - 6])
        out.append(self._buttons(row + 4, col, width, ("Yes", "No")))
        os.write(1, "".join(out).encode("utf-8", "replace"))
        while True:
            k = keys.key()
            if k in ("y", "Y", "enter"):
                return True
            if k in ("n", "N", "esc", "quit", "f10"):
                return False

    def help(self, keys):
        rows = HELP[:max(1, self.lines - 6)]
        out, row, col, width = self._box("Keys", min(66, self.cols - 4),
                                         len(rows) + 4)
        for i, (key, what) in enumerate(rows):
            line = " %-11s%s" % (key, what)
            out.append(at(row + 1 + i, col + 3) + DIALOG + line[:width - 6])
        out.append(self._buttons(row + len(rows) + 2, col, width, ("Ok",)))
        os.write(1, "".join(out).encode("utf-8", "replace"))
        keys.key()

def tried(fn, *args, **kw):
    """fn done: "" or why it could not be."""
    try:
        fn(*args, **kw)
    except OSError as err:
        return "%s" % err
    return ""

def guest_exec(cli, pane, cmd, what):
    """A command in the guest of the pane: "" or why it has failed."""
    err = bytearray()
    try:
        with cli.Cxp(pane.mkleg()) as cxp:
            cxp.send(cli.OP_EXEC, {"cmd": cmd})
            rc = cxp.pump(lambda b: None, err.extend)
    except OSError as gone:
        return "%s" % gone
    return rc and (err.decode("utf-8", "replace").strip() or
                   "%s failed, code %d" % (what, rc)) or ""

def do_delete(cli, pane, entry):
    target = pane.child(entry["name"])
    whole = entry["type"] == "d" and not os.path.islink(target)
    return (tried(shutil.rmtree if whole else os.remove, target) if pane.host
            else guest_exec(cli, pane, "rm -rf " + shlex.quote(target),
                            "delete")) or "deleted %s" % entry["name"]

def do_mkdir(cli, pane, name):
    target = pane.child(name)
    return (tried(os.makedirs, target) if pane.host else guest_exec(
        cli, pane, "mkdir -p " + shlex.quote(target), "mkdir")) or \
        "created %s" % name

def run_plain(cli, keys, saved, fn):
    """fn out of the full screen, for the progress line of a transfer: what it
    returned and the new raw-mode token."""
    os.write(1, (NORMAL + ALT_OFF + CUR_ON).encode())
    # a ctrl-c is a signal from here to raw_mode_on: it stops fn, no more
    try:
        cli.raw_mode_off(saved)
        rc = fn()
    except (OSError, IOError) as err:
        os.write(2, ("%s\n" % cli.clean(err)).encode())
        rc = 2
    except KeyboardInterrupt:
        rc = 130
    while True:
        try:
            if rc:
                os.write(2, b"\n-- that failed, press a key --")
            saved = cli.raw_mode_on()
            break
        except KeyboardInterrupt:
            continue
    if rc:
        keys.drain()
        keys.key()
    os.write(1, (ALT_ON + CUR_OFF).encode())
    return rc, saved

def copy_action(cli, src, dst, entry):
    """What F5 runs: an scp up, down, or both by a directory here from one
    guest to another."""
    name = entry["name"]
    put, get = (cli.scp_put_dir, cli.scp_get_dir) if entry["type"] == "d" \
        else (cli.scp_put, cli.scp_get)
    if src.host:
        local = os.path.join(src.path, name)
        return lambda: put(dst.mkleg, local, dst.path)
    if dst.host:
        return lambda: get(src.mkleg, src.child(name), dst.path)

    def down_and_up():
        tmp = tempfile.mkdtemp(prefix="cloonix-files-")
        try:
            return get(src.mkleg, src.child(name), tmp) or put(dst.mkleg, os.path.join(tmp, name), dst.path)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    return down_and_up

def guest_pane(cli, mkleg_for, vm):
    """One guest side, opened at its home directory."""
    mkleg = mkleg_for(vm)
    pane = Pane(vm, lambda p: guest_list(cli, mkleg, p), mkleg)
    pane.load("~")
    pane.label = "%s   guest" % vm
    return pane

def run(cli, mkleg_for, vms):
    """One guest beside this machine, or two; cli is the client module,
    mkleg_for(vm) makes a leg factory."""
    try:
        if len(vms) > 1:
            left = guest_pane(cli, mkleg_for, vms[0])
            right = guest_pane(cli, mkleg_for, vms[1])
        else:
            left = Pane("host", host_list)
            left.load(os.getcwd())
            right = guest_pane(cli, mkleg_for, vms[0])
    except ConnectionError as err:
        at = cli.CTX
        return cli.fault(*cli.connect_error(at["ip"], at["port"], err,
                                            at["net"]))
    except OSError as err:
        os.write(2, ("%s\n" % cli.clean(err)).encode())
        return 2

    saved = cli.raw_mode_on()
    if saved is None:
        os.write(2, b"files needs a terminal\n")
        return 2
    keys = Keyboard()
    screen = Screen(cli)
    active, other = left, right
    message = "F1 for the keys, F5 to copy into the other pane"
    os.write(1, (ALT_ON + CUR_OFF).encode())
    try:
        while True:
            screen.resized()
            height = screen.body_height()
            active.move(0, height)
            screen.paint(left, right, active, message)
            k = keys.key()
            message, e = "", active.entry()
            many = len(active.rows)
            step = {"up": -1, "k": -1, "down": 1, "j": 1, "pgup": -height,
                    "pgdn": height, "home": -many, "end": many}.get(k)
            if k in ("quit", "q", "f10"):
                break
            if k == "tab":
                active, other = other, active
            elif k in ("f1", "?"):
                screen.help(keys)
            elif step:
                active.move(step, height)
            elif k in ("back", "left", "h") or e and e["name"] == ".." and \
                    k in ("enter", "right", "l"):
                message = tried(active.up)
            elif k in ("enter", "right", "l"):
                if e and e["type"] in ("d", "l"):
                    message = tried(active.load, active.child(e["name"]))
            elif k in ("f2", "r"):
                message = tried(active.load, keep=e and e["name"])
            elif k in ("f9", "g"):
                want = screen.dialog("Change directory", "Path:",
                                     active.path, keys)
                if want:
                    message = tried(active.load, want)
            elif k in ("f7", "m"):
                name = screen.dialog("Create a new directory", "Name:",
                                     "", keys)
                if name:
                    message = do_mkdir(cli, active, name)
                    message = tried(active.load, keep=name) or message
            elif k in ("f5", "c", "f8", "d") and (
                    not e or e["name"] == ".."):
                message = "nothing selected"
            elif k in ("f5", "c"):
                rc, saved = run_plain(cli, keys, saved,
                                      copy_action(cli, active, other, e))
                message = tried(other.load, keep=e["name"]) or (
                    "%s was not copied" if rc else "copied %s") % e["name"]
            elif k in ("f8", "d"):
                what = "directory " if e["type"] == "d" else ""
                if screen.confirm("Delete", 'Delete %s"%s" ?'
                                  % (what, e["name"]), keys):
                    message = do_delete(cli, active, e)
                    message = tried(active.load) or message
                else:
                    message = "left alone"
    finally:
        os.write(1, (ALT_OFF + CUR_ON + NORMAL).encode())
        cli.raw_mode_off(saved)
    return 0
