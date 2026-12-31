# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_apply.py - a lab as a file, lab.yml:

    apply <file> [--dry] [--only] [--test]   the net made to be the file
    dump lab [<file>]                        the net that runs, as such a file
    test <file>.yml                          the tests of the file

A file is a lab.yml, its directory, or both in a tar; - is a pipe.
The file becomes the lines dump commands would give, and what the net has not
of them is done. The files of containerlab are read too."""
import contextlib
import hashlib
import io
import ipaddress
import json
import os
import re
import shlex
import sys
import tarfile
import tempfile
import time
import zlib

from cloonix_demo import DEMO_DIR

# the client module, cloonix_lab.py and cloonix_reach.py
CL = LAB = REACH = None
NETS = None


# --- the part of yaml that a file of a lab uses ---

class Wrong(Exception):
    """A mistake: (line of the file, what it is)."""


class Word(str):
    """A text and its line."""
    at = 0


class Map(dict):
    at = 0


class Rows(list):
    at = 0


QUOTED = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\'\'|[^\'])*\'')
KEY = re.compile(r'(%s|[^\s"\'\[\]{}#,]\S*?)\s*:(?=\s|$)' % QUOTED.pattern)
DASH = re.compile(r"-(?=\s|$)")
ANCHOR = re.compile(r"([&*])([^\s,\[\]{}]+)\s*")
# the values of a file, those of an alias counted each time it is used
VALUES_MAX = 100000


def put_at(thing, at):
    thing.at = at
    return thing


def unquoted(text, at):
    if QUOTED.fullmatch(text):
        if text[0] == "'":
            return put_at(Word(text[1:-1].replace("''", "'")), at)
        try:
            return put_at(Word(json.loads(text, strict=False)), at)
        except ValueError:
            return put_at(Word(re.sub(r"\\(.)", r"\1", text[1:-1])), at)
    return None if text in ("", "~", "null") else put_at(Word(text), at)


def named_key(key, at):
    return unquoted(key[1], at) or put_at(Word(key[1]), at)


def bare(raw):
    """The line without its comment, a # in quotes kept."""
    i = 0
    while i < len(raw):
        if i == 0 or raw[i - 1] in " \t[{,":
            if raw[i] == "#":
                raw = raw[:i]
                break
            quoted = QUOTED.match(raw, i)
            if quoted:
                i = quoted.end()
                continue
        i += 1
    return raw.rstrip()


def past(text, i):
    while text[i] in " \t\n":
        i += 1
    return i


class Reader:
    """Indentation, lists, [ ] and { }, quotes, | and >, comments, & * and <<;
    Word, Map, Rows or None, each with its line."""

    def __init__(self, text):
        self.rows, self.i = text.splitlines(), 0
        # {name: (what it is, how many values it holds)}
        self.anchors, self.count = {}, 0

    def alias(self, name, at):
        if name not in self.anchors:
            raise Wrong(at, "*%s: no &%s above it" % (name, name))
        thing, size = self.anchors[name]
        self.count += size
        if self.count > VALUES_MAX:
            raise Wrong(at, "*%s: more than %d values in the file"
                        % (name, VALUES_MAX))
        return thing

    def merged(self, out):
        """A Map and what its << brings, its own keys first."""
        more = out.pop("<<", None)
        for one in more if isinstance(more, Rows) else [more or Map()]:
            for k, v in names(one, "<<").items():
                out.setdefault(k, v)
        return out

    def whole(self):
        row = self.look()
        tree = self.block(row[1]) if row else None
        row = self.look()
        if row:
            raise Wrong(row[0], "not lined up with the lines above it")
        return tree

    def spaced(self, row):
        """l1:[a, b], or name:x at the beginning of a line."""
        if re.match(r"[\w.-]+:[^\s:/]" if not row[1] else
                    r"[\w.-]+:[\[{\"']", row[2]):
            raise Wrong(row[0], "a space is wanted after the colon of %s"
                        % row[2])

    def look(self):
        """(line, indentation, text) of the next line that says something."""
        while self.i < len(self.rows):
            raw = bare(self.rows[self.i])
            body = raw.lstrip(" ")
            if body[:1] == "\t":
                raise Wrong(self.i + 1, "a tab at its beginning, spaces are "
                                        "wanted")
            if body and body != "---":
                return self.i + 1, len(raw) - len(body), body
            self.i += 1
        return None

    def block(self, indent):
        row = at, _, body = self.look()
        if DASH.match(body):
            return self.dashes(indent, at)
        if KEY.match(body):
            return self.keys(indent, at)
        self.spaced(row)
        self.i += 1
        return self.value(body, at, indent - 1)

    def dashes(self, indent, at):
        out = put_at(Rows(), at)
        while True:
            row = self.look()
            if not row or row[1] != indent or not DASH.match(row[2]):
                return out
            rest = row[2][1:].lstrip()
            if KEY.match(rest) or DASH.match(rest):
                deep = indent + len(row[2]) - len(rest)
                self.rows[self.i] = " " * deep + rest
                out.append(self.block(deep))
            else:
                self.i += 1
                out.append(self.value(rest, row[0], indent))

    def keys(self, indent, at):
        out = put_at(Map(), at)
        while True:
            row = self.look()
            if not row or row[1] != indent or DASH.match(row[2]):
                return self.merged(out)
            at, _, body = row
            key = KEY.match(body)
            if not key:
                self.spaced(row)
                raise Wrong(at, "a name and its colon wanted, as pc1:, not %s"
                            % body)
            name = named_key(key, at)
            if name in out:
                raise Wrong(at, "%s is there twice, first line %d"
                            % (name, next(k for k in out if k == name).at))
            self.i += 1
            out[name] = self.value(body[key.end():].strip(), at, indent, True)

    def value(self, rest, at, indent, key=False):
        """What follows a key or a dash, on its line or under it."""
        self.count += 1
        mark = ANCHOR.match(rest)
        if mark:
            rest, before = rest[mark.end():], self.count
            if mark[1] == "*" and not rest:
                return self.alias(mark[2], at)
            if mark[1] == "*" or KEY.match(rest):
                raise Wrong(at, "%s is not read after %s, on one line"
                            % (rest, mark[0].strip()))
            got = self.value(rest, at, indent, key)
            self.anchors[mark[2]] = got, self.count - before
            return got
        if not rest:
            row = self.look()
            if row and (row[1] > indent or
                        key and row[1] == indent and DASH.match(row[2])):
                return self.block(row[1])
            return None
        if re.fullmatch(r"[|>][-+]?", rest):
            return self.literal(rest[0], at, indent)
        if rest[0] == "!":
            raise Wrong(at, "the %s of yaml is not read here" % rest[0])
        if rest[0] in "[{":
            return self.brackets(rest, at, indent)
        while not QUOTED.fullmatch(rest):
            row = self.look()
            if not row or row[1] <= indent or KEY.match(row[2]) or \
               DASH.match(row[2]):
                break
            rest += " " + row[2]
            self.i += 1
        return unquoted(rest, at)

    def literal(self, kind, at, indent):
        rows = []
        while self.i < len(self.rows):
            raw = self.rows[self.i].rstrip()
            if raw and len(raw) - len(raw.lstrip(" ")) <= indent:
                break
            rows.append(raw)
            self.i += 1
        deep = min([len(r) - len(r.lstrip(" ")) for r in rows if r] or [0])
        text = ("\n" if kind == "|" else " ").join(r[deep:] for r in rows)
        return put_at(Word(text.strip("\n ")), at)

    def brackets(self, text, at, indent):
        while True:
            try:
                got, end = self.flow(text, 0, at)
                break
            except IndexError:
                row = self.look()
                if not row or row[1] <= indent and row[2][0] not in "]}":
                    raise Wrong(at, "its %s is not closed" % text[0])
                text += "\n" + row[2]
                self.i += 1
        if text[end:].strip():
            raise Wrong(at, "%s is after the end of its %s"
                        % (text[end:].strip(), text[0]))
        return got

    def flow(self, s, i, at):
        """(the value that begins at s[i], where it ends), an IndexError when
        its end is not in s."""
        line = at + s.count("\n", 0, i)
        self.count += 1
        mark = ANCHOR.match(s, i)
        if mark and mark[1] == "*":
            return self.alias(mark[2], line), mark.end()
        if mark:
            before = self.count
            got, i = self.flow(s, mark.end(), at)
            self.anchors[mark[2]] = got, self.count - before
            return got, i
        if s[i] in "[{":
            close = "]" if s[i] == "[" else "}"
            out, i = put_at(Rows() if close == "]" else Map(), line), i + 1
            while True:
                i = past(s, i)
                if s[i] == close:
                    return self.merged(out) if close == "}" else out, i + 1
                i = self.member(out, s, i, at)
                i = past(s, i)
                if s[i] == ",":
                    i += 1
                elif s[i] != close:
                    raise Wrong(at + s.count("\n", 0, i), "a comma or %s "
                                "wanted at %s" % (close, s[i:]))
        quoted = QUOTED.match(s, i)
        if quoted:
            return unquoted(quoted[0], line), quoted.end()
        end = i
        while s[end] not in ",[]{}":
            end += 1
        return unquoted(" ".join(s[i:end].split()), line), end

    def member(self, out, s, i, at):
        line = at + s.count("\n", 0, i)
        if s[i] == ",":
            raise Wrong(line, "nothing before a comma")
        if isinstance(out, Rows):
            got, i = self.flow(s, i, at)
            out.append(got)
            return i
        key = KEY.match(s, i)
        if not key:
            if "}" not in s[i:]:
                raise IndexError
            raise Wrong(line, "a name and its colon wanted at %s; a text with "
                        "a comma goes between quotes" % s[i:])
        i = past(s, key.end())
        if s[i] in ",}":
            out[named_key(key, line)] = None
            return i
        out[named_key(key, line)], i = self.flow(s, i, at)
        return i


# --- the lab of a file ---

TOP_KEYS = ("name", "about", "defaults", "addresses", "nodes", "links",
            "items", "cnf", "tests", "try")
NODE_KEYS = ("image", "kvm", "ram", "cpu", "eth", "env", "add", "run", "frr",
             "at")
NAME = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,62}$")
# the settings of an a2b that 0 takes away
A2B_ZERO = ("delay", "loss", "rate", "silentms", "jitter", "burstms",
            "framems", "damams", "reorder")
# {the part of a cnf: the settings that dump commands does not show when off};
# the 0 of another, of a cell or of a place, is a value to give
NOT_SHOWN = {"A2B": A2B_ZERO + ("profile",), "B2A": A2B_ZERO + ("profile",),
             "map": ("alt", "climb", "speed", "heading", "gps", "follow", "ais",
                     "adsb", "path"),
             "": ("link", "sniff", "stp", "cpu", "ram", "note", "bt", "at",
                  "fading")}
VENDORS = {"srlinux": "get_srlinux.sh", "ceos": "get_ceos.sh"}
# what apply leaves in a machine it has given files or a run
STAMP = "/etc/cloonix_lab"
# the labs that come with cloonix, a directory each
LABS = os.path.join(DEMO_DIR, "labs")
# a router: it forwards, FRR and these daemons of it are up, with the frr.conf
# they were given: under load the vtysh -b that its start does is too early
FRR = ("sysctl -qw net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1; "
       'sed -Ei "s/^(%s)=no/\\1=yes/" /etc/frr/daemons; '
       "/usr/lib/frr/frrinit.sh restart; for i in $(seq 30); do "
       'vtysh -c "show run" | grep -q "$(grep -m1 ^router '
       '/etc/frr/frr.conf)" && exit; sleep 1; vtysh -b; done; exit 1')


class Node:
    """A machine of the file, its eths counted as its links are read."""

    def __init__(self, name, at):
        self.name, self.at, self.kind = name, at, "cnt"
        self.asked = self.image = ""
        self.words, self.run = [], []
        # (file or directory here, where in the machine)
        self.puts = []
        self.eth = self.wlan = self.next = 0
        # {interface: {"ip" or "ip6" or "gw" or "gw6": value}}
        self.sets = {}

    def add(self):
        size = [w for w in self.words if re.match("(ram|cpu)=", w)]
        return ["add", self.kind, self.name] + size + \
            ["eth=%d" % self.eth, self.image] + \
            [w for w in self.words if w not in size] + \
            ["wlan=%d" % self.wlan] * bool(self.wlan)

    def made(self):
        """What its files and its run are, in few characters, "" for none."""
        if not self.puts and not self.run:
            return ""
        said = hashlib.sha256(json.dumps(self.run).encode())
        for path, there in files_of(self):
            said.update(there.encode())
            if os.path.islink(path):
                said.update(os.readlink(path).encode())
            elif os.path.isfile(path):
                said.update(b"%d" % os.access(path, os.X_OK))
                with open(path, "rb") as f:
                    said.update(f.read())
        return said.hexdigest()[:16]


def files_of(node):
    """[(a file here, its name in the machine)] of what is put in it."""
    out = []
    for here, there in node.puts:
        if there == "/":
            base = os.path.dirname(here)
            out += [(os.path.join(d, f), "/" + os.path.relpath(
                os.path.join(d, f), base))
                    for d, _, files in os.walk(here) for f in files]
        else:
            out.append((here, there))
    return sorted(out)


class Lab:
    def __init__(self, path, packed=False):
        self.path, self.packed = path, packed
        self.name = self.about = ""
        self.nodes, self.items = {}, {}
        # each [words of the command], line of the file
        self.adds, self.plugs, self.cnfs = [], [], []
        # [[(node, interface) ...] of a link], those of a2b joined
        self.links = []
        self.tests = []
        self.tries = []
        self.wrong, self.told = [], []

    def bad(self, at, what):
        """The first mistake of a line says enough of it."""
        if at not in [w[0] for w in self.wrong]:
            self.wrong.append((at, what))

    def keys(self, given, known, what):
        """The Map given, its keys not known said."""
        given = names(given, what, known[0])
        for k in given:
            if k not in known:
                self.bad(k.at, "%s is not a word of %s%s; they are: %s"
                         % (k, what, CL.near(k, known), " ".join(known)))
        return given

    def texts(self, given, what, at):
        """The lines of a list, or the one there is."""
        rows = given if isinstance(given, Rows) else \
            [] if given is None else [given]
        wrong = [r for r in rows if not isinstance(r, Word)]
        if wrong:
            self.bad(getattr(wrong[0], "at", 0) or at,
                     "%s: a line of text wanted, between quotes when it holds "
                     "a colon and a space" % what)
        return [r for r in rows if isinstance(r, Word) and r.strip()]

    def text(self, given, key, default=""):
        got = given.get(key)
        if got is None or isinstance(got, Word):
            return got or default
        self.bad(got.at, "%s: one text wanted" % key)
        return default


def names(given, what, like="pc1"):
    """What is given is names and what each is, or nothing."""
    if given is None or isinstance(given, Map):
        return given or Map()
    raise Wrong(given.at, "%s: names wanted, each with its colon%s, as %s:"
                % (what, " and no dash" * isinstance(given, Rows), like))


def unpack(path, place):
    """A lab in one file: a tar, or the text of a lab.yml by a pipe."""
    try:
        with contextlib.nullcontext(sys.stdin.buffer) if path == "-" else \
                open(path, "rb") as f:
            data = f.read()
        if path == "-" and not tarfile.is_tarfile(io.BytesIO(data)):
            with open(os.path.join(place, "lab.yml"), "wb") as f:
                f.write(data)
            return
        with tarfile.open(fileobj=io.BytesIO(data)) as tar:
            for one in tar:
                if one.isdir():
                    continue
                name = os.path.normpath(one.name)
                if not one.isfile() or not CL.safe_rel_path(name):
                    raise ValueError("%s: a link, or out of it" % one.name)
                here = os.path.join(place, name)
                os.makedirs(os.path.dirname(here), exist_ok=True)
                with open(here, "wb") as f:
                    f.write(tar.extractfile(one).read())
                os.chmod(here, 0o755 if one.mode & 0o100 else 0o644)
    # what a damaged one raises is of many kinds
    except (OSError, ValueError, EOFError, tarfile.TarError,
            zlib.error) as err:
        raise SystemExit(CL.fault("%s cannot be read" % path, err))


def file_of(place):
    """The lab.yml of a directory, or its only file of yaml."""
    names = sorted(n for n in os.listdir(place)
                   if n.endswith((".yml", ".yaml")))
    if "lab.yml" not in names and len(names) != 1:
        raise SystemExit(CL.fault("no lab.yml in %s" % place,
                                  "there: %s" % " ".join(names)
                                  if names else ""))
    return os.path.join(place, "lab.yml" if "lab.yml" in names else names[0])


def labs():
    try:
        return sorted(n for n in os.listdir(LABS)
                      if os.path.exists(os.path.join(LABS, n, "lab.yml")))
    except OSError:
        return []


@contextlib.contextmanager
def lab_at(path):
    """The Lab of a path, from its directory; that of a lab in one file is
    made for the time it is used."""
    start = os.getcwd()
    # the name of no file here: a lab that comes with cloonix
    name = re.sub(r"(/lab)?\.ya?ml$|/$", "", path).rpartition("/")[2]
    if not os.path.exists(path) and name in labs():
        path = os.path.join(LABS, name)
    with tempfile.TemporaryDirectory(prefix="cloonix_lab_") as place:
        packed = path == "-" or path.endswith(CL.LAB_PACKS)
        try:
            if packed:
                unpack(path, place)
                inside = [os.path.join(place, n) for n in os.listdir(place)]
                os.chdir(inside[0] if len(inside) == 1 and
                         os.path.isdir(inside[0]) else place)
                path = file_of(".")[2:]
            yield read(path, packed)
        finally:
            os.chdir(start)


def read(path, packed=False):
    """The Lab of a file, SystemExit when it has mistakes, all of them said.
    The names of files in it are from its directory, which becomes ours."""
    if os.path.isdir(path):
        path = file_of(path)
    lab = Lab(path, packed)
    try:
        # the mark that a windows editor puts first is left out
        with open(path, encoding="utf-8-sig") as f:
            text = f.read()
    except (OSError, ValueError) as err:
        raise SystemExit(CL.fault(
            "%s cannot be read" % path + ": it is no file and no lab" * (
                not os.path.exists(path)), "%s%s" % (
                getattr(err, "strerror", None) or err, labs() and
                "\nthe labs that come with cloonix%s: %s" % (
                    CL.near(path, labs()), " ".join(labs())) or "")))
    os.chdir(os.path.dirname(path) or ".")
    # printed, one is a command to the terminal
    odd = re.search("[\0-\x08\x0b-\x1f\x7f-\x9f]", text)
    if odd:
        lab.bad(text.count("\n", 0, odd.start()) + 1,
                "a control character, %r" % odd.group())
        say_wrong(lab)
    clab = re.search(r"^topology\s*:", text, re.M)
    try:
        tree = names(Reader(from_env(text) if clab else text).whole(), path)
        containerlab(lab, tree) if clab else own(lab, tree)
        finish(lab)
        beyond(lab)
    except Wrong as err:
        lab.bad(*err.args)
    say_wrong(lab)
    return lab


def beyond(lab):
    """What a machine is given that is not of the directory of the lab, said:
    a lab made by another may name any file of the user."""
    top = os.path.join(os.path.realpath("."), "")
    for node in lab.nodes.values():
        given = [one.partition(":")[0] for w in node.words
                 if w.startswith("vmount=")
                 for one in re.split("[, ]", w[len("vmount="):])]
        given += [here for here, there in node.puts if there != "/"]
        given = [os.path.realpath(one) for one in given if one]
        given = [one for one in given if not one.startswith(top)]
        if given:
            lab.told.append("%s is given %s of this machine"
                            % (node.name, ", ".join(given)))


def say_wrong(lab):
    if not lab.wrong:
        return
    for at, what in sorted(lab.wrong, key=lambda w: w[0]):
        sys.stderr.write("%s:%d: %s\n" % (lab.path, at, what))
    sys.stderr.write("cloonix: nothing done, %d mistake%s in %s\n"
                     % (len(lab.wrong), "s" * (len(lab.wrong) > 1), lab.path))
    raise SystemExit(CL.EXIT_LOCAL)


def own(lab, tree):
    """The format of cloonix."""
    under = ""
    for k in tree:
        if k in TOP_KEYS:
            under = k if k in ("nodes", "links", "items") and \
                tree[k] is None else ""
        elif under:
            raise Wrong(k.at, "%s: some spaces are wanted before it, it is one "
                        "of %s:" % (k, under))
    lab.keys(tree, TOP_KEYS, "a lab")
    lab.name, lab.about = lab.text(tree, "name"), lab.text(tree, "about")
    defaults = lab.keys(tree.get("defaults"), NODE_KEYS, "defaults")
    for name, words in names(tree.get("items"), "items", "nat1").items():
        named(lab, name)
        if not isinstance(words, Word) or not words.strip():
            lab.bad(name.at, "%s: what is typed after add, as nat or a2b"
                    % name)
            continue
        kind, rest = words.split()[0], words.split()[1:]
        if kind not in CL.ADD_KINDS or kind in ("cnt", "kvm"):
            lab.bad(name.at, "%s: %s is no item%s; they are: %s" % (
                name, kind, CL.near(kind, CL.ADD_KINDS),
                " ".join(k for k in CL.ADD_KINDS if k not in ("cnt", "kvm"))))
        lab.items[name] = (kind, rest)
    for name, given in names(tree.get("nodes"), "nodes").items():
        named(lab, name)
        if name in lab.items:
            lab.bad(name.at, "%s is an item too" % name)
        # nat: nat, or {kind: nat}
        kind = given.get("kind") if isinstance(given, Map) and \
            len(given) == 1 else given
        if isinstance(kind, Word) and kind.strip() and \
           kind.split()[0] in CL.ADD_KINDS and kind not in ("cnt", "kvm"):
            lab.items[name] = (kind.split()[0], kind.split()[1:])
            continue
        if isinstance(given, Word):
            given = Map({put_at(Word("image"), given.at): given})
        machine(lab, name, lab.keys(given, NODE_KEYS, "a node"), defaults)
    for name, ends in names(tree.get("links"), "links", "lan1").items():
        named(lab, name)
        if name in lab.items or name in lab.nodes:
            lab.bad(name.at, "%s is a node or an item too" % name)
        link(lab, name, lab.texts(ends, name, name.at))
    if lab.text(tree, "addresses"):
        give_addresses(lab, tree["addresses"])
    for one in lab.texts(tree.get("cnf"), "cnf", 0):
        words = split(lab, typed(one))
        words = words[words[:1] == ["cnf"]:]
        ways = lab.items.get("".join(words[:1]), "")[:1] == ("a2b",) and \
            CL.a2b_ways(words[0], words[1:])
        lab.cnfs += [(["cnf"] + way, one.at) for way in ways or [words]]
    lab.tests = [(t.at, str(t)) for t in lab.texts(tree.get("tests"), "tests",
                                                   0)]
    given = tree.get("try")
    if given and not isinstance(given, Map):
        given = Map({"to try": given})
    for what, lines in (given or {}).items():
        lines = [typed(one) for one in lab.texts(lines, what, 0)]
        lab.tries.append((what, lines))
        for one in lines:
            verb = one.partition(" ")[0]
            if verb not in CL.CLI_VERBS:
                lab.bad(one.at, "%s is no verb of cloonix cli%s"
                        % (verb, CL.near(verb, CL.CLI_VERBS)))
    # with --only it would empty the net
    if not (lab.nodes or lab.items or lab.tests or lab.tries or lab.wrong):
        lab.bad(1, "no machine in it: a line nodes:, then pc1: under it")


def typed(text):
    """What is after cloonix cli <net>, given or not."""
    return put_at(Word(re.sub(r"^cloonix cli \S+ +", "", text)), text.at)


def split(lab, text):
    try:
        return shlex.split(text)
    except ValueError as err:
        lab.bad(text.at, "%s: %s" % (text, str(err).lower()))
        return []


def named(lab, name):
    if not NAME.match(name) or name in ("all", "bulk", "cloonix", "lan",
                                        "map"):
        lab.bad(name.at, "%s cannot be a name: letters, digits, _ - . and 63 "
                "of them at most, not all, bulk, cloonix, lan nor map" % name)


def frr_run(daemons):
    return FRR % ("|".join(daemons) or "[a-z0-9]*d")


def frr_of(run):
    """The daemons of a run that is ours, else None."""
    head, tail = FRR.split("%s")
    if run.startswith(head) and run.endswith(tail):
        return run[len(head):len(run) - len(tail)].replace("|", " ")
    return None


# of a node whose file gives none
IMAGE = "trixie"


def machine(lab, name, given, defaults):
    """A node: its image, its words after add, its files, its run."""
    node = lab.nodes[name] = Node(name, name.at)
    keys = Map((k, v) for k, v in defaults.items()
               if not (k in ("image", "kvm") and
                       (given.get("image") or given.get("kvm"))))
    if given.get("frr") and "frr" not in str(keys.get("image", "")):
        keys.pop("image", None)                 # a default without the daemons
    keys.update(given)
    node.asked = lab.text(keys, "kvm") or lab.text(keys, "image", IMAGE)
    if " " in node.asked:
        lab.bad(node.asked.at, "the image of %s is one word, not %s: a comma "
                "or a colon is missing" % (name, node.asked))
    if lab.text(keys, "kvm") or node.asked.endswith(".qcow2"):
        node.kind = "kvm"
    for key in ("ram", "cpu"):
        if not keys.get(key):
            continue
        if node.kind == "kvm":
            node.words.append("%s=%s" % (key, lab.text(keys, key)))
        else:
            lab.cnfs.append((["cnf", name, "%s=%s"
                              % (key, lab.text(keys, key))], keys[key].at))
    if keys.get("frr"):
        if not (keys.get("image") or keys.get("kvm")):
            node.asked = put_at(Word("frr_trixie"), name.at)
        node.run = [frr_run(lab.text(keys, "frr").split())]
    if keys.get("env"):
        environment(lab, node, names(keys["env"], "env", "DEBUG"))
    for one in lab.texts(keys.get("add"), "add", name.at):
        node.words += split(lab, one)
    for word in list(node.words):
        if re.match(r"(eth|wlan)=\d+$", word):
            node.words.remove(word)
            key, _, nb = word.partition("=")
            setattr(node, key, int(nb))
    eth = lab.text(keys, "eth", "0")
    if not eth.isdecimal():
        lab.bad(eth.at, "eth: the number of its interfaces, not %s" % eth)
    else:
        node.eth = max(node.eth, int(eth))
    node.run += [str(r) for r in lab.texts(keys.get("run"), "run", name.at)]
    if keys.get("at"):
        at = " ".join(lab.texts(keys["at"], "at", name.at)).replace(",", " ")
        if not re.match(r"-?\d+ +-?\d+$", at):
            lab.bad(keys["at"].at, "at: its place on the canvas, as at: 100 "
                                   "-50")
        else:
            lab.cnfs.append((["cnf", name] + ["%s=%s" % k for k in
                                              zip("xy", at.split())],
                             keys["at"].at))
    for one in sorted(os.listdir(name)) if os.path.isdir(name) else ():
        path = os.path.join(name, one)
        node.puts.append((path, "/" if os.path.isdir(path) and
                          not os.path.islink(path) else "/" + one))


def environment(lab, node, env):
    words = ["%s=%s" % (k, v or "") for k, v in env.items()]
    for w in words:
        if re.search(r"[\s,]", w):
            lab.bad(env.at, "env of %s: no space and no comma in %s"
                    % (node.name, w))
    if words:
        node.words.append("startup_env=" + ",".join(words))


# in the place of an address: what a nat or a machine of the lan gives
DHCP = "dhcp"


def fixed(sets, key="ip"):
    """The address the file gives, "" on none."""
    return sets.get(key, "").replace(DHCP, "")


def link(lab, name, ends):
    """A lan and its ends, or an a2b between two when it has settings."""
    sets = [e for e in ends if "=" in e.split()[0] or
            e.split()[0] in CL.A2B_DIR]
    ends = [e for e in ends if e not in sets]
    lans = [name] * len(ends)
    if sets:
        if len(ends) != 2:
            lab.bad(name.at, "%s: a link with %s has two ends, it has %d; a "
                    "lan of more, with an a2b of items: before it"
                    % (name, sets[0], len(ends)))
        lans = ([name + "_a", name + "_b"] + lans)[:max(2, len(ends))]
        lab.items[name] = ("a2b", [])
        lab.plugs += [(["plug", str(name), side, lan], name.at)
                      for side, lan in zip("AB", lans)]
        words = " ".join(sets).split()
        lab.cnfs += [(["cnf"] + one, sets[0].at)
                     for one in CL.a2b_ways(str(name), words)]
        for word in words:
            if not CL.a2b_ways("", [word]) and word not in CL.A2B_DIR:
                lab.bad(sets[0].at, "%s is no setting of a link%s; they are: "
                        "%s profile, after A2B or B2A for one way" % (
                            word, CL.near(word, CL.A2B_SETTINGS),
                            " ".join(CL.A2B_SETTINGS)))
    met = []
    for lan, end in zip(lans, ends):
        itf = cabled(lab, end, lan)
        if itf:
            met.append(itf)
    lab.links.append(met)


def cabled(lab, end, lan):
    """An end: <name> [<interface>] [<address>/<mask>|dhcp] [gw <address>];
    the (node, interface) of a machine."""
    words = end.split()
    # r1:eth0 as containerlab has it
    name, colon, itf = words[0].rpartition(":")
    if colon and CL.is_iface(itf):
        words[:1] = name, itf
    name, words = words[0], words[1:]
    itf = words.pop(0) if words and CL.is_iface(words[0]) else ""
    node = lab.nodes.get(name)
    if not node:
        if name not in lab.items:
            lab.bad(end.at, "%s is no node and no item of the file%s"
                    % (name, CL.near(name, list(lab.nodes) + list(lab.items))))
        elif words:
            lab.bad(end.at, "%s: %s is for a machine" % (end, words[0]))
        elif not itf and lab.items[name][0] in ("a2b", "sat", "lte", "nr"):
            lab.bad(end.at, "%s: its interface too, as %s %s" % (end, name, {
                "a2b": "A", "sat": "gw1", "lte": "pdn1", "nr": "dn1"}[
                    lab.items[name][0]]))
        lab.plugs.append((["plug", name] + [itf] * bool(itf) + [str(lan)],
                          end.at))
        return None
    if not itf:
        itf = "eth%d" % node.next
    if itf in node.sets:
        lab.bad(end.at, "%s of %s is on two links" % (itf, name))
    nb = int(itf.lstrip("ethwlan")) if itf[:3] in ("eth", "wla") else 0
    if itf.startswith("eth"):
        node.next, node.eth = nb + 1, max(node.eth, nb + 1)
    elif itf.startswith("wlan"):
        node.wlan = max(node.wlan, nb + 1)
    else:
        lab.bad(end.at, "%s: a machine has eth0, eth1 or wlan0" % end)
    node.sets[itf] = {}
    lab.plugs.append((["plug", name, itf, str(lan)], end.at))
    words = " ".join(re.sub("^(gw|ip)=", r"\1 ", w) for w in words).split()
    while words:
        gw = words[0] == "gw"
        if words[0] in ("gw", "ip"):
            words.pop(0)
        if not words:
            lab.bad(end.at, "%s: an address after gw" % end)
            break
        address(lab, node, itf, words.pop(0), gw, end.at)
    return node, itf


def address(lab, node, itf, text, gw, at):
    ip = None
    try:
        if text == DHCP and not gw:
            value = text
        elif gw:
            ip = ipaddress.ip_address(text.split("/")[0])
            value = str(ip)
        else:
            ip = LAB.address_of(text)
            value = "%s/%d" % (ip.ip, ip.network.prefixlen)
    except ValueError as err:
        lab.bad(at, "%s of %s: %s" % (
            text, node.name, "not an address" if gw or not err.args[1:] else
            "%s, as %s/%s%s" % (*err.args, CL.near(text, [DHCP]))))
        return
    key = ("gw" if gw else "ip") + ("6" if ip and ip.version == 6 else "")
    if key in node.sets[itf]:
        lab.bad(at, "%s of %s has two of that kind, %s and %s: one here, the "
                "other by its run" % (itf, node.name, node.sets[itf][key],
                                      value))
    node.sets[itf][key] = value


def give_addresses(lab, pool):
    """A /24 of the pool for each link that has no address and no nat, and
    for a machine of one link its first machine of several as its gw."""
    try:
        nets = iter(list(ipaddress.IPv4Network(str(pool)).subnets(
            new_prefix=24)))
    except ValueError:
        return lab.bad(pool.at, "addresses: a network of 24 bits or less, as "
                                "10.0.0.0/16")
    nats = {p[0][-1] for p in lab.plugs
            if lab.items.get(p[0][1], ("",))[0] == "nat"}
    for ends in lab.links:
        if not ends or any(n.sets[i] for n, i in ends) or \
           any(p[0][-1] in nats for p in lab.plugs
               if p[0][1:3] == [ends[0][0].name, ends[0][1]]):
            continue
        net = next(nets, None)
        if net is None or len(ends) > 254:
            return lab.bad(pool.at, "addresses: %s has not enough of them"
                           % pool)
        for nb, (node, itf) in enumerate(ends, 1):
            node.sets[itf]["ip"] = "%s/24" % net[nb]
        for node, itf in ends:
            roads = [n for n, _ in ends if len(n.sets) > 1]
            if len(node.sets) == 1 and roads:
                node.sets[itf]["gw"] = next(
                    n.sets[i]["ip"] for n, i in ends
                    if n is roads[0]).split("/")[0]


def finish(lab):
    """What needs the whole file, then each line as the client reads it."""
    for node in lab.nodes.values():
        if node.asked.startswith("docker:"):
            try:
                node.image = CL.needed("cloonix_oci", node.asked).Registry(
                    str(node.asked)).name
            except Exception as err:
                lab.bad(node.at, "%s: %s" % (node.asked, err))
        else:
            node.image = str(node.asked)
        lab.adds.append((node.add(), node.at))
        if "--no_qemu_ga" in node.words and (node.made() or
                                             any(node.sets.values())):
            lab.bad(node.at, "%s: with --no_qemu_ga nothing in it answers, no "
                    "address, no file and no run can be given" % node.name)
        for itf, sets in node.sets.items():
            for v in ("", "6"):
                ip, gw = fixed(sets, "ip" + v), sets.get("gw" + v)
                net = ip and ipaddress.ip_interface(ip).network
                if net and gw and ipaddress.ip_address(gw) not in net:
                    lab.bad(node.at, "the gw %s of %s is not in the network "
                            "of its %s, %s" % (gw, node.name, itf, net))
    # {address: (its machine, its link)}; two homes behind their nat may have
    # the same
    seen = {}
    for nb, ends in enumerate(lab.links):
        for node, ip in [(n, n.sets[i][k].split("/")[0]) for n, i in ends
                         for k in ("ip", "ip6") if fixed(n.sets[i], k)]:
            if ip not in seen:
                seen[ip] = node.name, nb
            elif seen[ip][1] == nb:
                lab.bad(node.at, "%s is the address of %s and of %s"
                        % (ip, seen[ip][0], node.name))
            else:
                lab.told.append("on two links, the same address: %s of %s and "
                                "of %s" % (ip, seen[ip][0], node.name))
        nets = {ipaddress.ip_interface(n.sets[i]["ip"]).network: n.name
                for n, i in ends if fixed(n.sets[i])}
        if len(nets) > 1:
            lab.told.append("on one link, in two networks: %s" % ", ".join(
                "%s in %s" % (n, net) for net, n in nets.items()))
    lab.adds += [(["add", kind, str(name)] + rest, name.at)
                 for name, (kind, rest) in lab.items.items()]
    for words, at in lab.adds + lab.plugs + lab.cnfs:
        why = refusal(words)
        if why:
            lab.bad(at, why)
    for at, raw in lab.tests:
        try:
            guest = LAB.check_of(raw)[1]
            if guest != "cloonix" and guest not in lab.nodes:
                lab.bad(at, "%s is no node of the file%s"
                        % (guest, CL.near(guest, lab.nodes)))
        except LAB.BadCheck as err:
            lab.bad(at, "%s: %s" % err.args[:2])


def refusal(words):
    """Why the client refuses these words, "" when it does not."""
    try:
        return "" if CL.to_json(words, NETS, LAB.NET) else \
            "a word is missing or not known: %s" % CL.spoken(words)
    except SystemExit as err:
        return str(err.code).split("\n")[0]


# --- the files of containerlab ---

CLAB_IMAGES = {"nokia_srlinux": "srlinux", "srl": "srlinux",
               "arista_ceos": "ceos", "ceos": "ceos"}
CLAB_FRR = "quay.io/frrouting/frr:containerlab-10.7.1"
CLAB_KEYS = ("kind", "image", "binds", "env", "exec", "startup-config",
             "group", "daemons")
CLAB_LISTS = ("binds", "exec", "daemons")
CONFIGS = {"frr": "/etc/frr/frr.conf", "ceos": "/mnt/flash/startup-config",
           "srlinux": "/tmp/startup.cfg"}


def from_env(text):
    """${NAME:=value} as the shell has it."""
    return re.sub(r"\$\{(\w+)(?::?[-=]([^}]*))?\}",
                  lambda m: os.environ.get(m[1]) or m[2] or "", text)


def containerlab(lab, tree):
    """The nodes and the links of a file of containerlab. Its eth0 is a port
    of management: it stays, on no lan, so that eth1 is eth1."""
    topo = names(tree.get("topology"), "topology", "nodes")
    lab.name = lab.text(tree, "name")
    odd = [k for k in tree if k not in ("name", "topology", "mgmt")]
    groups, kinds = (names(topo.get(k), k) for k in ("groups", "kinds"))
    defaults, bridges = names(topo.get("defaults"), "defaults"), set()
    for name, given in names(topo.get("nodes"), "nodes").items():
        named(lab, name)
        given = names(given, name, "kind")
        group = names(groups.get(lab.text(given, "group")), "group")
        kind = lab.text(Map(defaults, **Map(group, **given)), "kind", "linux")
        keys = Map()
        for more in (defaults, names(kinds.get(kind), kind), group, given):
            for k, v in more.items():
                if k in CLAB_LISTS:
                    v = keys.get(k, []) + lab.texts(v, k, k.at)
                if k == "env":
                    v = put_at(Map(keys.get(k, ()), **names(v, k)), k.at)
                keys[k] = v
        odd += [k for k in keys if k not in CLAB_KEYS]
        if kind in ("bridge", "ovs-bridge"):
            bridges.add(name)
        elif kind not in ("linux", "frr") and kind not in CLAB_IMAGES:
            lab.bad(name.at, "%s: its kind %s has no image for cloonix; read "
                    "are: linux frr bridge %s" % (name, kind,
                                                  " ".join(CLAB_IMAGES)))
        else:
            clab_node(lab, name, kind, keys)
    links = topo.get("links")
    for nb, one in enumerate(links if isinstance(links, Rows) else (), 1):
        clab_link(lab, nb, names(one, "links", "endpoints"), bridges)
        odd += [k for k in one or () if k not in ("endpoints", "ipv4", "ipv6",
                                                  "type")]
    if odd:
        lab.told.append("%s: not used here: %s"
                        % (lab.path, " ".join(sorted(set(map(str, odd))))))


def clab_node(lab, name, kind, keys):
    node = lab.nodes[name] = Node(name, name.at)
    node.asked = CLAB_IMAGES.get(kind) or "docker:" + lab.text(
        keys, "image", CLAB_FRR if kind == "frr" else "alpine")
    own_kind = CLAB_IMAGES.get(kind, kind)
    if own_kind in ("linux", "frr"):
        node.eth = node.next = 1
    if keys.get("env"):
        environment(lab, node, keys["env"])
    config = lab.text(keys, "startup-config")
    binds = [b.split(":")[:2] for b in keys.get("binds") or ()]
    if any(len(b) != 2 for b in binds):
        lab.bad(name.at, "binds of %s: here:there wanted" % name)
        binds = []
    if binds and lab.packed:
        lab.bad(name.at, "binds of %s: what they name is not kept, apply its "
                "directory" % name)
    if own_kind == "frr":
        want = [str(d) for d in keys.get("daemons") or ()]
        node.run = [frr_run(want)]
    if config and own_kind in CONFIGS:
        node.puts.append((os.path.normpath(config), CONFIGS[own_kind]))
        if own_kind == "srlinux":
            node.run = [SRL_CONFIG]
        if own_kind == "ceos":
            node.run = ["Cli -p 15 -c 'configure replace "
                        "flash:startup-config'"]
    elif config:
        lab.told.append("%s: startup-config is not for a %s" % (name, kind))
    if binds:
        node.words.append("vmount=" + ",".join(
            os.path.abspath(here) + ":" + there
            for here, there in binds))
    for here, _ in node.puts + binds:
        if not os.path.exists(here):
            lab.bad(name.at, "%s: no file %s" % (name, here))
    node.run += [str(e) for e in keys.get("exec") or ()]


# a file of json is the whole configuration, another the lines of its cli
SRL_CONFIG = """\
i=0; until [ -e /etc/opt/srlinux/devices/app_ephemeral.mgmt_server.ready_for_config ]; do
i=$((i+1)); [ $i -gt 300 ] && echo SR Linux has not started && exit 1; sleep 1; done
case "$(head -c 1 /tmp/startup.cfg)" in
"{") (echo enter candidate; echo load file /tmp/startup.cfg; echo commit now) ;;
*) (echo enter candidate; cat /tmp/startup.cfg; echo; echo commit now) ;; esac |
su -s /bin/bash admin -c /opt/srlinux/bin/sr_cli"""


def clab_link(lab, nb, one, bridges):
    at, ends = one.at, one.get("endpoints")
    if not isinstance(ends, Rows) or len(ends) != 2 or None in ends:
        return lab.bad(at, "a link of containerlab is read by its two "
                           "endpoints alone")
    met = []
    for end in ends:
        if isinstance(end, Map):
            end = put_at(Word("%s:%s" % (end.get("node"),
                                         end.get("interface"))), end.at)
        name, _, itf = str(end).partition(":")
        met.append((name, itf, end.at))
    lan = next((n for n, _, _ in met if n in bridges), None) or \
        "%s-%s" % (met[0][0], met[1][0])
    if any(p[0][-1] == lan for p in lab.plugs) and lan not in bridges:
        lan += "_%d" % nb
    ips = [w for w in (one.get("ipv4"), one.get("ipv6"))
           if isinstance(w, Rows) and len(w) == 2]
    joined = []
    for i, (name, itf, at) in enumerate(met):
        if name in bridges:
            continue
        node = lab.nodes.get(name)
        port = re.match(r"(?:eth|Ethernet|e1-|ethernet-1/)(\d+)$", itf)
        if not node or not port:
            lab.bad(at, "%s: %s" % (name, "no node of that name" if not node
                                    else "its interface %s is not read" % itf))
            continue
        # e1-1 of a srlinux and eth1 of a ceos are the first port
        port = int(port[1]) - (node.asked in VENDORS)
        joined.append(cabled(lab, put_at(Word(" ".join(
            [name, "eth%d" % port] + [str(w[i]) for w in ips if w[i]])), at),
                             lan))
    lab.links.append([j for j in joined if j])


# --- what the net has not of the file ---

def differ(old, new):
    """What of two add lines is not the same, "" for nothing."""
    a, b = (CL.to_json(w, NETS, LAB.NET) or {} for w in (old, new))
    if a.pop("ports", 0) != b.pop("ports", 0) and a == b:
        return ""
    if a == b:
        return ""
    return "%s, %s in the file" % tuple(
        CL.spoken([w for w in one[1:] if w not in other]) or "nothing"
        for one, other in ((old, new), (new, old)))


def atoms(words):
    """{(name, its part, key): value} of the words of a cnf."""
    keys = [w.partition("=") for w in words[2:] if "=" in w]
    part = " ".join(w for w in words[2:] if "=" not in w)
    return dict(((words[1], part, k), v) for k, _, v in keys) or \
        {(words[1], part, ""): ""}


def held(want, have):
    """The atoms wanted are those of the net, a setting it does not show
    being off."""
    for key, value in want.items():
        got = have.get(key)
        if got is None and value in ("off", "up", "0", "") and \
           key[2] in NOT_SHOWN.get(key[1], NOT_SHOWN[""]):
            continue
        if got is None or not equal(got, value):
            return False
    return True


def equal(got, want):
    """The same number, or text, or file, which the server has in full."""
    try:
        return float(got) == float(want)
    except ValueError:
        return got.lower() == want.lower() or got == os.path.abspath(want)


def undo(key, value, lab, lans):
    """The cnf that takes away a setting of the net the file has not: those of
    an a2b, a cable cut, a cap, the stp; None for the others, which stay."""
    name, part, k = key
    if lab.items.get(name, ("",))[0] == "a2b" and part:
        if k in A2B_ZERO:
            return ["cnf", name, part, k + "=0"]
        if k == "profile":
            return ["cnf", name, part, "profile=off"]
        if "replace_" in part:
            return ["cnf", name] + part.replace(" re", " unre").split()[:2]
    if k == "link" and value == "down" and name in lab.nodes:
        return ["cnf", name, part, "link=up"]
    if k in ("cpu", "ram") and value != "0" and name in lab.nodes:
        return ["cnf", name, k + "=0"]
    if k == "stp" and name in lans:
        return ["cnf", name, "stp=off"]
    return None


class Said:
    """What a machine that runs says: its addresses, its stamp."""

    def __init__(self, out):
        self.sets = {}
        for itf, addr, mask in REACH.addresses(out):
            self.sets.setdefault(itf, []).append("%s/%s" % (addr, mask))
        for via, itf in LAB.routes(out):
            self.sets.setdefault(itf, []).append(via)
        try:
            self.stamp = dict(json.loads(out.rpartition("\nstamp ")[2]))
        except (ValueError, TypeError):
            self.stamp = {}


def same_files(node, stamp):
    """The files changed by hand in a machine are those of the file now."""
    want = dict((there, here) for here, there in files_of(node))
    if not want or set(stamp.get("files") or ()) - set(want):
        return False
    # md5sum is in every image, the root of a toy too; sha256sum is not
    code, out, _ = LAB.ask(node.name, "md5sum " + " ".join(
        map(shlex.quote, want)))
    if code != 0:
        return False
    has = dict(l.split(None, 1)[::-1] for l in out.splitlines())
    try:
        for there, here in want.items():
            with open(here, "rb") as f:
                if has.get(there) != hashlib.md5(
                        f.read(), usedforsecurity=False).hexdigest():
                    return False
    except OSError:
        return False
    return True


def strange(node, said):
    """An address of a machine that the file neither gives nor replaces."""
    return next((a for itf, some in said.sets.items() for a in some
                 if "/" in a and a.split("/")[0] not in " ".join(node.run) and
                 ("ip6" if ":" in a else "ip") not in node.sets.get(itf, ())),
                "")


ASK = ("ip -o addr show; ip route show default; ip -6 route show default; "
       "echo; printf 'stamp '; cat %s 2>/dev/null; true" % STAMP)


class Plan:
    """The lines that make a net be the file."""

    def __init__(self, lab, lines, said, only=False):
        # the lines for the server, then those of each machine
        self.first, self.of, self.told = [], {}, list(lab.told)
        have = [shlex.split(l)[3:] for l in lines if l.startswith("cloonix")]
        there = dict((w[2], w) for w in have if w[0] == "add")
        gone = self.again(lab, there, have, said)
        left = [n for n in there if n not in lab.nodes and
                n not in lab.items and n not in gone]
        if only:
            gone += left
        elif left:
            self.told.append("not in %s, left as they are: %s; --only deletes "
                             "them" % (lab.path, " ".join(left)))
        self.first += [["del", n] for n in gone]
        lost = {w[-1] for w in have if w[0] == "plug" and w[1] in gone}
        have = [w for w in have if w[2 if w[0] == "add" else 1] not in gone]
        there = dict((w[2], w) for w in have if w[0] == "add")
        # a lan whose name an item takes, as a link that gets a delay
        taken = [w for w in have if w[0] == "plug" and
                 w[-1] in [a[2] for a, _ in lab.adds]]
        self.first += [["unplug"] + w[1:-1] for w in taken]
        have = [w for w in have if w not in taken]
        self.adds(lab, there)
        self.cables(lab, have, lost)
        self.settings(lab, have)
        self.new = [n for n in lab.nodes if n not in there]
        for node in lab.nodes.values():
            self.inside(node, None if node.name in self.new else
                        said.get(node.name))

    def again(self, lab, there, have, said):
        """The items made in another way than the file says."""
        gone = []
        for words, _ in lab.adds:
            name, old = words[2], there.get(words[2])
            if not old:
                continue
            why = differ(old, words)
            node = lab.nodes.get(name)
            if node and name in said and not why:
                stamp = said[name].stamp
                if stamp.get("files") and not node.puts and \
                        stamp.get("run") == node.run:
                    self.told.append("%s: its files are not beside %s, left "
                                     "as it is" % (name, lab.path))
                elif stamp and stamp.get("made") != node.made() and not (
                        stamp.get("run") == node.run and
                        same_files(node, stamp)):
                    why = "its files or its run have changed"
                elif not stamp and node.made() and strange(node, said[name]):
                    why = "it has %s, of another file" % strange(node, said[
                        name])
            if words[1] == "a2b" and not why:
                want = [w for w, _ in lab.cnfs if w[1] == name]
                kept = [w for w in have if w[:2] == ["cnf", name] and
                        w[-1].startswith(("qsize=", "bsize=")) and
                        w not in want]
                why = "%s is not in the file" % kept[0][-1] if kept else ""
            if why:
                gone.append(name)
                self.told.append("%s is made again: %s" % (name, why))
        # a link that has lost its delay is a lan of the name of its a2b
        return gone + [n for n in {w[-1] for w, _ in lab.plugs} if n in there]

    def adds(self, lab, there):
        for words, _ in lab.adds:
            old = there.get(words[2])
            if not old:
                self.first.append(words)
            elif words[1] == "nat":
                now, want = (CL.to_json(w)["ports"] for w in (old, words))
                if sorted(now.split(",")) != sorted(want.split(",")):
                    self.first.append(["cnf", words[2]] + (words[3:] or
                                                           ["publish=none"]))

    def cables(self, lab, have, lost):
        now = dict((tuple(w[1:-1]), w[-1]) for w in have if w[0] == "plug")
        want = dict((tuple(w[1:-1]), w[-1]) for w, _ in lab.plugs)
        self.first += [["unplug"] + list(k) for k in now if k not in want and
                       (k[0] in lab.nodes or k[0] in lab.items)]
        self.first += [["plug"] + list(k) + [lan] for k, lan in want.items()
                       if now.get(k) != lan]
        # on another lan, or where a gateway takes the place of another: the
        # arp table of the machine is of before
        lost &= {lan for k, lan in want.items() if k not in now and
                 lab.items.get(k[0], " ")[0] in ("nat", "lte", "nr")}
        self.moved = {k for k in now if want.get(k, now[k]) != now[k] or
                      now[k] in lost}

    def settings(self, lab, have):
        now, want = {}, {}
        lans = {w[-1] for w, _ in lab.plugs}
        for w in have:
            if w[0] == "cnf":
                now.update(atoms(w))
        for w, _ in lab.cnfs:
            want.update(atoms(w))
        undone = [undo(k, v, lab, lans) for k, v in now.items()
                  if k not in want]
        self.first += [w for w in undone if w]
        self.first += [w for w, _ in lab.cnfs if not held(atoms(w), now)]

    def inside(self, node, said):
        """The lines of one machine: its files, its addresses, its run."""
        todo, setup = [], node.made() and not (said and said.stamp)
        if setup:
            for here, there in node.puts:
                todo.append(["scp"] + ["-r"] * os.path.isdir(here) +
                            [here, "%s:%s" % (node.name, there)])
        for itf, sets in node.sets.items():
            # its address is set again, which empties its arp table
            has = said.sets.get(itf, []) if said and \
                (node.name, itf) not in self.moved else []
            if has and said.stamp.get("dhcp", {}).get(itf) in has:
                has = has + [DHCP]
            for v in ("", "6"):
                words = ["%s=%s" % (k, sets[k + v]) for k in ("ip", "gw")
                         if k + v in sets and sets[k + v] not in has]
                if words:
                    todo.append(["cnf", node.name, itf] + words)
        if setup:
            todo += [["ssh", node.name, cmd] for cmd in node.run]
        if todo:
            self.of[node.name] = todo

    def lines(self):
        wait = [["wait"] + self.new] if self.new else []
        return self.first + wait + [w for one in self.of.values()
                                    for w in one]


# --- apply ---

# a run that has not ended by then has failed; the last question of a dhcp
RUN_S, DHCP_S = 300, 10
# what it starts behind keeps the file, not the answer
RUN = ("mkdir -p /tmp; sh -c %s > /tmp/cloonix_run 2>&1; rc=$?; "
       "tail -c 4000 /tmp/cloonix_run; exit $rc")


def say(words):
    print(LAB.line(*[shlex.quote(w) for w in words]), flush=True)


def images(lab, dry):
    """Each image in bulk, got now when it is not; the lines of a --dry."""
    with LAB.door() as d:
        d.send_json(CL.DUMP_REQ["images"])
        got = {}
        while got is not None and got.get("fctident") != "images_resp":
            got = d.recv_json()
    if got is None:
        LAB.failed("no answer from the server")
    there = {i.get("name", "") for i in got.get("items") or []}
    missing = {}
    for node in lab.nodes.values():
        if not {node.image, node.image + ".tar.gz"} & there and \
           "/" not in node.image and node.image != "self_rootfs":
            missing.setdefault(node.image, node)
    here = CL.of_this_machine(LAB.IP)
    for name, node in missing.items():
        asked = str(node.asked)
        if name in VENDORS:
            lab.bad(node.at, "no image %s in bulk: vm_create/vendors/%s of "
                    "the sources gets it" % (name, VENDORS[name]))
        elif not here:
            lab.bad(node.at, "no image %s in the bulk of the machine of this "
                    "net, there: cloonix get %s" % (name, asked))
        else:
            print("cloonix get %s" % asked, flush=True)
            get = CL.needed("cloonix_get", asked)
            if not dry and get.run([asked]):
                lab.bad(node.at, "no image %s%s%s" % (
                    name, CL.near(name, there), "; on the files of the toy: "
                    "--image=self_rootfs" if name == IMAGE and get.toy()
                    else ""))
    say_wrong(lab)


def ask_all(names, dry):
    """{machine: Said} of those of the net that are in the file."""
    if not names:
        return {}
    got = REACH.in_parallel(names, lambda g: LAB.ask(g, ASK))
    mute = [g for g in names if got[g][0] is None]
    if mute and dry:
        sys.stderr.write("cloonix: no answer yet, what is in them is not "
                         "known: %s\n" % " ".join(mute))
    elif mute:
        LAB.do_wait(mute, LAB.WAIT_S)
        got.update(REACH.in_parallel(mute, lambda g: LAB.ask(g, ASK)))
    return dict((g, Said(out)) for g, (code, out, _) in got.items()
                if code is not None)


def mutate(words):
    """One line for the server, True when it is done."""
    say(words)
    # a track of a gpx is several requests
    if CL.lab_line(words[0], words[1:]):
        return LAB.map_track(words[1:]) == 0
    asked = CL.CTX["argv"]
    CL.ctx_set(argv=words)
    code = CL.do_msg(LAB.IP, LAB.PORT, LAB.PASSWD, words, 15, False, None,
                     NETS, LAB.NET)
    CL.ctx_set(argv=asked)
    return code == 0


MODULES = {"vlan": "8021q", "gre": "ip_gre", "gretap": "ip_gre",
           "mpls": "mpls_router mpls_iptunnel", "esp": "esp4"}


def modules_of(node):
    """Those of the host that the run and the files of a machine ask, and that
    are not loaded."""
    text = "\n".join(node.run)
    for here, _ in files_of(node):
        with open(here, encoding="utf-8", errors="replace") as f:
            text += f.read(100000)
    asked = " ".join(MODULES.get(k, k) for k in re.findall(
        r"\btype (bridge|vlan|vxlan|wireguard|gre|gretap|ipip|macvlan|vrf)\b",
        text) + re.findall(r"\b(mpls|esp)\b", text)).split()
    return " ".join(m for m in dict.fromkeys(asked) if not os.path.exists(
        "/sys/module/" + m)) or "8021q bridge vxlan wireguard esp4"


def offered(name, itf):
    """Asked until an address is given: a dnsmasq pings each 3 s before, one
    at a time."""
    end = time.monotonic() + DHCP_S
    while LAB.ask(name, LAB.DHCP + itf)[0] and time.monotonic() < end:
        pass


def finish_machine(node, todo):
    """The lines of one machine, then its stamp when it has files, a run or
    an address by dhcp; True when all is done."""
    name = node.name
    try:
        for words in todo:
            say(words)
            if words[0] == "scp":
                if CL.do_scp(LAB.leg, words[1:]):
                    raise SystemExit
            elif words[0] == "cnf":
                if "ip=" + DHCP in words:
                    offered(name, words[2])
                LAB.cnf_address(words[1:])
            else:
                code, out, err = LAB.ask(name, RUN % shlex.quote(words[2]),
                                         RUN_S)
                if code != 0:
                    # the same line of a loop, once
                    why = "\n".join(dict.fromkeys(
                        (out + err).strip().splitlines())) or words[2]
                    if "modprobe" not in why and re.search(
                            "not supported|Unknown device type|Requested type "
                            "not found", why):
                        why += ("\na kernel module this host has not loaded, "
                                "on the host:\nsudo modprobe -a %s"
                                % modules_of(node))
                    LAB.failed("the run of %s has ended by %s" % (
                        name, "no answer" if code is None else
                        "exit %d" % code), why, LAB.line("ssh", name))
                lacks = re.search(".*: (command )?not found$", out, re.M)
                if lacks:
                    sys.stderr.write("cloonix: the run of %s: %s, the machine "
                                     "is not whole: another image of it?\n" % (
                                         name, lacks[0]))
        asks = [i for i, s in node.sets.items() if DHCP in s.values()] if \
            any("ip=" + DHCP in w for w in todo) else []
        if asks or todo and node.made() and any(w[0] != "cnf" for w in todo):
            got = REACH.addresses(LAB.must(
                name, "ip -o -4 addr show", "%s says no address" % name)) \
                if asks else ()
            LAB.must(name, "mkdir -p /etc; printf %%s %s > %s" % (
                shlex.quote(json.dumps({
                    "made": node.made(), "run": node.run,
                    "files": [f for _, f in files_of(node)],
                    "dhcp": {i: "%s/%s" % (a, m) for i, a, m in got
                             if i in asks}})),
                STAMP),
                     "%s has not taken its %s" % (name, STAMP))
        return True
    except (SystemExit, OSError) as err:
        if isinstance(err, OSError):
            sys.stderr.write("cloonix: %s: %s\n" % (name, err))
        return False


def do_apply(words, limit):
    global IMAGE
    flags = [w for w in words if w.startswith("--")]
    paths = [w for w in words if w not in flags] or ["lab.yml"]
    image = [f[8:] for f in flags if f.startswith("--image=")]
    odd = [f for f in flags if f not in ("--dry", "--only", "--test") and
           not f.startswith("--image=")]
    if len(paths) != 1 or odd:
        LAB.refuse("apply takes a file, --dry, --only, --test and "
                   "--image=<name>, not %s" % " ".join(odd or paths[1:]), "",
                   LAB.line("apply", "lab.yml"),
                   LAB.line("apply", "lab.yml", "--dry"))
    start = os.getcwd()
    IMAGE = (image or [IMAGE])[-1]
    with lab_at(paths[0]) as lab:
        print("# " + ": ".join(w for w in (lab.name or lab.path, lab.about)
                               if w).replace("\n", "\n# "), flush=True)
        if os.getcwd() != start and not lab.packed:
            print("cd %s" % shlex.quote(os.getcwd()), flush=True)
        code = apply_lab(lab, paths[0], flags, limit)
        if "--test" in flags and "--dry" not in flags and lab.tests:
            code = play(lab)
        # a test that does not hold too: an exercise is to be looked at
        if "--dry" not in flags:
            to_try(lab)
    return code


def to_try(lab):
    """What the file proposes then: lines to paste, or that act on a click in
    the Comments of the page."""
    mark = "#story# " * (os.environ.get("CLOONIX_DEMO_STORY") == "1")
    for n, (what, lines) in enumerate(lab.tries, 1):
        print(mark + "%d. %s" % (n, what) if mark else "# %s:" % what)
        for one in lines:
            print(mark + "cloonix cli %s %s" % (LAB.NET, one))


def play(lab):
    return LAB.play([LAB.check_of(raw) for _, raw in lab.tests])


def apply_lab(lab, path, flags, limit):
    dry = "--dry" in flags
    lines = LAB.commands()
    images(lab, dry)
    there = [g for g, w in LAB.guests_of(lines).items()
             if g in lab.nodes and "--no_qemu_ga" not in w]
    plan = Plan(lab, lines, ask_all(there, dry), "--only" in flags)
    for one in plan.told:
        sys.stderr.write("cloonix: %s\n" % one)
    if dry:
        for words in plan.lines():
            say(words)
        print("# --dry: %d lines, nothing done" % len(plan.lines())
              if plan.lines() else "# nothing to do")
        return 0
    if not plan.lines():
        print("# nothing to do, %s is the file" % LAB.NET)
        return 0
    for words in plan.first:
        if not mutate(words):
            LAB.failed("%s is not yet the file" % LAB.NET, "what is above is "
                       "done; the same line goes on from there",
                       LAB.line("apply", path, *flags))
    ready = [n for n in lab.nodes if (n in plan.new or n in plan.of) and
             "--no_qemu_ga" not in lab.nodes[n].words]
    if plan.new and ready:
        say(["wait"] + ready)
    if ready:
        LAB.do_wait(ready, limit or LAB.WAIT_S)
    failed = []
    # who asks its address, after who may give it
    asks = {n for n in plan.of if any(DHCP in s.values()
                                      for s in lab.nodes[n].sets.values())}
    for some in (set(plan.of) - asks, asks):
        done = REACH.in_parallel(some, lambda n: finish_machine(
            lab.nodes[n], plan.of[n]))
        failed += [n for n in some if not done.get(n)]
    if failed:
        LAB.failed("%s is not yet the file" % LAB.NET, "not finished: %s"
                   % " ".join(sorted(failed)), LAB.line("apply", path, *flags))
    print("# %s is the file" % LAB.NET)
    return 0


# --- dump lab ---

def quoted(text, flow=False):
    """A text as the file holds it, between quotes when yaml wants them."""
    plain = re.match(r"[A-Za-z0-9_/.+-][^\n\"'\\]*$", text) and \
        not re.search(r":(\s|$)|\s#|^-(\s|$)|\s$|^(null|~)$", text) and \
        not (flow and re.search(r"[,\[\]{}]", text))
    return text if plain else json.dumps(text, ensure_ascii=False)


def in_braces(keys):
    return "{%s}" % ", ".join("%s: %s" % k for k in keys)


def node_line(words, images, stamp, place, sets):
    """The keys of a machine, those that apply would not find alone."""
    kind, rest = words[1], words[3:]
    # its eths are counted by the links but the last ones on none
    kv = dict(w.split("=", 1) for w in rest if "=" in w and w[0] != "-")
    image = next(w for w in rest if "=" not in w and w[0] != "-")
    keys = []
    if kind == "kvm":
        keys = [("kvm", image)] + [(k, kv[k]) for k, d in
                                   (("ram", "1000"), ("cpu", "1"))
                                   if kv.get(k, d) != d]
    elif image != images:
        keys = [("image", image)]
    if int(kv.get("eth", 0)) > sets:
        keys.append(("eth", kv["eth"]))
    more = [w for w in rest if w != image and
            w.split("=")[0] not in ("ram", "cpu", "eth")]
    if more:
        keys.append(("add", quoted(shlex.join(more), True)))
    if place:
        keys.append(("at", " ".join(w.split("=")[1] for w in place)))
    run = list(stamp.get("run") or [])
    if run and frr_of(run[0]):
        keys.append(("frr", quoted(frr_of(run.pop(0)), True)))
    if run:
        keys.append(("run", quoted(run[0], True) if len(run) == 1 else
                     "[%s]" % ", ".join(quoted(r, True) for r in run)))
    return in_braces(keys) if keys else ""


def end_words(name, itf, sets):
    """The addresses and the gw of an end as the file takes them, one of each
    kind; the others, made by the programs of the machine, are told."""
    nets, kept, more = {}, [], []
    for one in sets:
        ip = ipaddress.ip_interface(one)
        gw = "/" not in one
        if gw and ip.ip in nets.get(ip.version, ()) and \
           "gw %d" % ip.version not in nets:
            nets["gw %d" % ip.version] = one
            kept.append("gw " + one)
        elif not gw and ip.version not in nets:
            nets[ip.version] = ip.network
            kept.append(one)
        else:
            more.append(one)
    if more:
        sys.stderr.write("cloonix: %s %s has %s too, which a link does not "
                         "hold: not in the file\n" % (name, itf,
                                                      " ".join(more)))
    return kept


def lab_text(net, lines, said):
    """The net as a file: an a2b apply has made between two ends as the
    settings of its link; the links in the order that gives the eths of the
    machines theirs, so few are named. The server says the last made first."""
    have = [shlex.split(l)[3:] for l in lines if l.startswith("cloonix")]
    adds = [w for w in have if w[0] == "add"][::-1]
    order = [w[2] for w in adds]
    machines = [w for w in adds if w[1] in ("cnt", "kvm")]
    names = {w[2] for w in machines}
    lans = {}
    plugs = [w for w in have if w[0] == "plug"]
    far = [w[1] for w in plugs if w[1] not in order]
    if far:
        sys.stderr.write("cloonix: made by another net, not in the file: %s\n"
                         % " ".join(far))
    for w in sorted((w for w in plugs if w[1] in order),
                    key=lambda w: order.index(w[1])):
        lans.setdefault(w[-1], []).append(w[1:-1])
    cnfs = [w for w in have if w[0] == "cnf"]
    slow = {}
    for w in adds:
        a, b = (lans.get(w[2] + end, []) for end in ("_a", "_b"))
        if w[1] == "a2b" and len(a) == len(b) == 2 and [w[2], "A"] in a and \
           [w[2], "B"] in b and any(c[1] == w[2] for c in cnfs) and \
           all(len(c) == 4 and "=" in c[3] and "profile" not in c[3]
               for c in cnfs if c[1] == w[2]):
            slow[w[2]] = [c for c in cnfs if c[1] == w[2]]
    count, links, out = dict.fromkeys(names, 0), [], []

    def in_turn(words):
        return words[0] not in names or words[1:] == ["eth%d" % count[
            words[0]]] or not words[1:] or not words[1].startswith("eth")

    def end(words):
        name, itf = words[0], "".join(words[1:])
        text = [name]
        if name in names and itf.startswith("eth"):
            if itf != "eth%d" % count[name]:
                text.append(itf)
            count[name] = int(itf[3:]) + 1
        elif itf:
            text.append(itf)
        return " ".join(text + end_words(name, itf, said[name].sets.get(
            itf, ()) if name in said else ()))

    for lan, ends in lans.items():
        a2b = lan[:-2] if lan[-2:] in ("_a", "_b") else ""
        if a2b in slow:
            if lan.endswith("_b"):
                continue
            ends = [e for l in (lan, a2b + "_b") for e in lans[l]
                    if e[0] != a2b]
            both = [c[3] for c in slow[a2b] if c[2] == "A2B" and
                    ["cnf", a2b, "B2A", c[3]] in slow[a2b]]
            text = both + [w for way in CL.A2B_DIR for c in slow[a2b]
                           if c[2] == way and c[3] not in both
                           for w in (way, c[3])]
            links.append((a2b, ends, [" ".join(text)]))
        else:
            links.append((lan, ends, []))
    while links:
        one = next((l for l in links if all(map(in_turn, l[1]))), links[0])
        links.remove(one)
        out.append("    %s: [%s]" % (one[0], ", ".join(
            [end(e) for e in one[1]] + one[2])))
    for name, one in said.items():
        lost = ["%s %s" % (itf, addr) for itf, some in one.sets.items()
                if itf.startswith(("eth", "wlan")) and
                [name, itf] not in [w[1:-1] for w in plugs] for addr in some]
        if lost:
            sys.stderr.write("cloonix: %s has %s, on no link: not in the file\n"
                             % (name, ", ".join(lost)))
    given = [w[-1] if "=" not in w[-1] else next(
        x for x in w[4:] if "=" not in x) for w in machines if w[1] == "cnt"]
    common = max(sorted(set(given)), key=given.count) if given else ""
    top = ["name: %s" % net, ""]
    if common:
        top += ["defaults:", "    image: %s" % common, ""]
    top.append("nodes:")
    places = dict((w[1], w[2:]) for w in cnfs
                  if len(w) == 4 and w[2][:2] == "x=" and w[1] in names)
    for w in machines:
        top.append(("    %s: %s" % (w[2], node_line(
            w, common, said[w[2]].stamp if w[2] in said else {},
            places.get(w[2]), count[w[2]]))).rstrip())
    if out:
        top += ["", "links:"] + out
    items = [w for w in adds if w[1] not in ("cnt", "kvm") and
             w[2] not in slow]
    if items:
        top += ["", "items:"] + ["    %s: %s" % (w[2], quoted(CL.spoken(
            [w[1]] + w[3:]))) for w in items]
    rest = [w for w in cnfs if w[1] not in slow and
            places.get(w[1]) != w[2:]]
    if rest:
        top += ["", "cnf:"] + ["    - " + quoted(shlex.join(w[1:]))
                               for w in rest]
    return "\n".join(top) + "\n"


# what is changed under /etc since the machine has started, or since apply has
# put its files: the socket of its agent, or the stamp, is of that time
HAND = ("r=%s; [ -e $r ] || r=/cloonixmnt/tmp/unix_cloonix_cxp_sock; find /etc "
        "-xdev -type f -newercm $r -printf '%%s %%p\\n' && echo && cat "
        "/proc/[0-9]*/comm 2> /dev/null; true" % STAMP)
HAND_FILES, HAND_BYTES = 40, 256 << 10
# what programs write by themselves, and what is of its users
ITS_OWN = re.compile(r"/etc/(ld\.so\.cache|machine-id|mtab|adjtime|cloonix_lab|"
                     r"(.*/)?\..*|.*(-|~|\.sav|\.lock|\.dpkg-\w+))$")
USERS = re.compile(r"/etc/(g?shadow|passwd|group|sub[ug]id|ssh/ssh_host_.*)$")
FRR_DAEMONS = ("bgpd ospfd ospf6d ripd ripngd isisd pimd pim6d ldpd nhrpd "
               "eigrpd babeld pbrd bfdd vrrpd").split()


def by_hand(name, said):
    """The files that a hand has changed under /etc of a container go with
    those that apply has put; its frr, when it is one of them."""
    code, out, err = LAB.ask(name, HAND)
    found, _, running = out.partition("\n\n" if out[:1] != "\n" else "\n")
    found = [l.split(" ", 1) for l in found.splitlines()]
    if code is None or "newercm" in err:
        sys.stderr.write("cloonix: %s: the files changed by hand in it are not "
                         "known, its find does not tell\n" % name)
        return
    old = list(said.stamp.get("files") or ())
    found = sorted((path, int(size)) for size, path in found
                   if path not in old and not ITS_OWN.match(path))
    users = [p for p, _ in found if USERS.match(p)]
    taken, left, total = [], [], 0
    for path, size in found:
        if path in users:
            continue
        if len(taken) < HAND_FILES and total + size <= HAND_BYTES and \
           re.fullmatch(r"[\w./@:+,=-]+", path):
            taken.append(path)
            total += size
        else:
            left.append(path)
    for some, what in ((taken, "taken"), (users, "left there, its users"),
                       (left, "left there, past %d files or %d KB" % (
                           HAND_FILES, HAND_BYTES >> 10))):
        if some:
            sys.stderr.write("cloonix: changed by hand in %s, %s: %s\n" % (
                name, what, CL.clean(" ".join(some[:HAND_FILES]))))
    if taken:
        said.stamp["files"] = old + taken
    daemons = [d for d in FRR_DAEMONS if d in running.split()]
    if "/etc/frr/frr.conf" in taken and daemons and not said.stamp.get("run"):
        said.stamp["run"] = [frr_run(daemons)]


def dump_lab(words):
    """The net as a file: on the screen, or in the file named with the files
    of the machines, as they are in them now, beside it or in its tar."""
    if len(words) > 1:
        LAB.refuse("dump lab takes one file, or nothing", "",
                   LAB.line("dump", "lab"), LAB.line("dump", "lab", "lab.yml"))
    while True:
        lines = LAB.commands()
        guests = LAB.guests_of(lines)
        try:
            said = ask_all([g for g in guests
                            if "--no_qemu_ga" not in guests[g]], False)
            break
        except SystemExit:
            # one deleted since: the net is read again
            if not set(guests) - set(LAB.guests_of(LAB.commands())):
                raise
    REACH.in_parallel([g for g in said if guests[g][4] == "cnt"],
                      lambda g: by_hand(g, said[g]))
    text = lab_text(LAB.NET, lines, said)
    files = dict((g, s.stamp.get("files")) for g, s in said.items()
                 if s.stamp.get("files"))
    if not words:
        print(text, end="")
        if files:
            sys.stderr.write("cloonix: with a file named, dump lab lab.yml, "
                             "the files of %s go beside it\n"
                             % " ".join(files))
        return 0
    path = words[0]
    if path == "-" and not files:
        print(text, end="")
        return 0
    if os.path.exists(path):
        LAB.refuse("%s is there already" % path)
    try:
        return keep_lab(path, text, files)
    except OSError as err:
        if path == "-":
            raise
        LAB.refuse("%s cannot be written" % path, err)


def keep_lab(path, text, files):
    if path != "-" and not path.endswith(CL.LAB_PACKS):
        code = write_lab(path, text, files)
        print("%s%s" % (path, "".join(", %s" % os.path.join(
            os.path.dirname(path), n, "") for n in files)))
        return code
    with tempfile.TemporaryDirectory(prefix="cloonix_lab_") as place:
        top = os.path.join(place, LAB.NET)
        code = write_lab(os.path.join(top, "lab.yml"), text, files)
        with contextlib.nullcontext(sys.stdout.buffer) if path == "-" else \
                open(path, "wb") as f, tarfile.open(
                    fileobj=f, mode="w|" + "gz" * (path[-4:] != ".tar")) as t:
            t.add(top, LAB.NET, filter=nobody)
    return code


def nobody(member):
    """No name of the user in what he gives away, no header for the parts of
    a second."""
    member.uid = member.gid = 0
    member.mtime = int(member.mtime)
    member.uname = member.gname = ""
    return member


def write_lab(path, text, files):
    """A lab.yml and beside it the files of its machines, got from them."""
    base, rc = os.path.dirname(path), 0
    os.makedirs(base or ".", exist_ok=True)
    for name, inside in files.items():
        for one in inside:
            # said by the machine: never out of its directory
            if not CL.safe_rel_path(one.lstrip("/")):
                sys.stderr.write("cloonix: %s: its file %s is not taken\n"
                                 % (name, one))
                rc = 1
                continue
            here = os.path.join(base, name, one.lstrip("/"))
            os.makedirs(os.path.dirname(here), exist_ok=True)
            rc |= CL.scp_get(LAB.leg(name), one, here)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return int(rc != 0)


def test_lab(words):
    with lab_at(words[0]) as lab:
        if not lab.tests:
            LAB.refuse("%s has no tests:, a list of lines as" % words[0],
                       "- pc1 ping -c 1 -W 1 10.0.0.2 within 30")
        return play(lab)


def run(client, server, nets, wait, verb, words):
    load(client, server, nets)
    if verb == "apply":
        return do_apply(words, wait)
    return test_lab(words) if verb == "test" else dump_lab(words[1:])


def load(client, server, nets):
    global CL, LAB, REACH, NETS
    CL, NETS = client, nets
    LAB = client.needed("cloonix_lab", "a lab as a file")
    REACH = LAB.speak_to(client, server)
