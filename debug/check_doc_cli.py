#!/usr/bin/env python3
"""Every 'cloonix cli <net> ...' line of the docs, parsed by the client.

The line is expanded and turned into its wire json by the client's own
code, offline: a verb, a keyword or an argument count the client refuses
is a doc that no longer matches the code; a number of cnf <name> map
outside the bounds map.c takes is refused too. Lines with a <placeholder>
are checked up to the verb only. The cli calls of the demos whose words are
known before the run, literals and the constants of the module, and the
commands they write out whole, {NET} read as nemo, are checked the same
way. The forms the client still takes from older
scripts, and the forms of before the redesign, are refused anywhere in the
tree: the docs, their figures, the demos, the tests and the scripts.
    ./check_doc_cli.py
"""
import ast
import glob
import html
import io
import os
import re
import shlex
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
DOCS = [os.path.join(ROOT, "httpdoc", "*.html"),
        os.path.join(ROOT, "httpdoc", "xdoc_user", "**", "*.rst"),
        os.path.join(ROOT, "httpdoc", "xdoc_toy", "**", "*.rst"),
        os.path.join(ROOT, "httpdoc", "xdoc_toy", "**", "*.inc"),
        os.path.join(ROOT, "httpdoc", "xdoc_dev", "**", "*.rst")]
# Where the older forms are looked for, beyond the docs.
TREE = [os.path.join(ROOT, "httpdoc", "**", "*.svg"),
        os.path.join(ROOT, "demos", "**", "*.py"),
        os.path.join(ROOT, "debug", "**", "*.py"),
        os.path.join(ROOT, "debug", "**", "*.sh"),
        os.path.join(ROOT, "vm_create", "**", "*.sh"),
        os.path.join(ROOT, "build_tools", "**", "*.sh"),
        os.path.join(ROOT, "toy_targz", "**", "*")]
# an interface word: a plain number, where eth<i>, wlan<i>, A or B is written
NUM = r"(?:\d+|%d)"
OLDER = [
    (re.compile(r"\beth=[sv]+\b"), "eth=<letters>, eth=<n> now"),
    (re.compile(r"--vwifi"), "wlan=, wlan= now"),
    (re.compile(r"\bdel sat\b"), "del sat, del <name> now"),
    (re.compile(r"\bcnf \S+ (?:[gs][wt]\d+ )?(?:mode|margin|s2x)="),
     "mode=, margin=, s2x= of a sat: fwd_mode= rtn_mode=, fwd_margin= "
     "rtn_margin=, fwd_mc= now"),
    (re.compile(r"\bcnf (?:eth|air|snf_eth|snf_air|a2b|nat|lan|cnt|c2c) "),
     "cnf <kind> <name>, cnf <name> [<interface>] key=value now"),
    (re.compile(r"\bdir=(?:[01]|%d)\b"), "dir=, A2B or B2A now"),
    (re.compile(r"\b(?:add|del) lan\b"), "add lan, del lan: plug, unplug now"),
    (re.compile(r"\b(?:un)?plug \S+ " + NUM + r" \S"),
     "an interface by number: eth<i>, wlan<i>, A or B, none for one"),
    (re.compile(r"\bsniff (?!\S*:)\S+ " + NUM + r"\b"),
     "an interface by number: eth<i>, wlan<i>, A or B, none for one"),
    (re.compile(r"\brmall\b"), "rmall, del all now"),
    (re.compile(r"\bposition \S+ -?\d|\bposeth \S+ (?:(?:eth|wlan)\d+|[AB]|-?\d+)\b|"
                r"\"(?:position|poseth)\", "),
     "position, poseth: cnf <n> x= y=, cnf <n> [<interface>] angle= now"),
    (re.compile(r"\badd phy \S+ (?:absorb|macvlan)\b"),
     "add phy <n> absorb|macvlan: add phy <n> [--macvlan] now"),
    (re.compile(r"\bwhatip="), "whatip=: dump ip <nat> <guest> now"),
    (re.compile(r"\bcli \S+ (?:kill|norton)\b"),
     "cli <net> kill|norton, cloonix stop <net> and files now"),
    (re.compile(r"\bcloonix net (?!called\b|started\b)[\w<${%]"),
     "cloonix net, cloonix start now"),
    (re.compile(r"\bdump (?:list|atopo|ftopo)\b"),
     "dump list|atopo|ftopo, dump commands|drawing|json now"),
    (re.compile(r"--ack-wait|\bcloonix -t\b"), "--ack-wait, -t: --wait now"),
    (re.compile(r"--(?:publish|startup_env|vmount|mac_addr|install_cdrom|"
                r"added_cdrom|added_disk)="), "--<value>=, <value>= now"),
]
# a clip, then editor and patch leftovers, which are no part of the tree
LEFTOVER = (".ogg", "~", ".orig", ".rej", ".bak", ".swp", ".swo")
# the client's own lines on what it still takes, and the tests of it
OLDER_OK = re.compile(r"older scripts|76 clients|as older|still names a wlan")


def older_forms():
    """(path, line, text, why) of every older form in the tree."""
    for pat in DOCS + TREE:
        for path in sorted(glob.glob(pat, recursive=True)):
            if not os.path.isfile(path) or path.endswith(LEFTOVER) or \
               path.endswith("check_doc_cli.py"):
                continue
            try:
                lines = open(path, encoding="utf-8").read().split("\n")
            except UnicodeDecodeError:
                continue
            for nb, line in enumerate(lines, 1):
                if "cloonix" not in line and "cli(" not in line and \
                   "sniff" not in line and "eth=" not in line:
                    continue
                if OLDER_OK.search(line) or \
                   (nb > 1 and OLDER_OK.search(lines[nb - 2])):
                    continue
                for rx, why in OLDER:
                    if rx.search(line):
                        yield path, nb, line.strip(), why
                        break


# Handled by the client without the wire json of to_json.
OWN_PATH = {"ssh", "scp", "files", "sniff", "trace", "demo", "rpc"}
# those of cloonix_lab.py: at least that many words after them
LAB_WORDS = {"open": 2, "outage": 2, "wait": 1, "test": 1, "apply": 1}
# The refusals the docs show on purpose, as the client answers them.
SHOWN_REFUSED = {"nemo sn", "nemo add cnt", "nemo titi"}
LINE_RE = re.compile(r"cloonix\s+cli\s+(\S+)\s+(.*)")
# A shell operator or rst markup ends the command; a column of comment is
# tried away too, since two spaces also align the words of a command.
CUT_RE = re.compile(r"\s(\||;|&&|\|\||>|>>|2>|#|then)\s|`|\*|\)$")
COMMENT_RE = re.compile(r"\s{3,}")


def load_client():
    sys.path.insert(0, os.path.join(ROOT, "cloonix"))
    import cloonix_client
    return cloonix_client


SRC = os.path.join(ROOT, "cloonix", "cloonsrc")


def define(rel, name):
    text = open(os.path.join(SRC, rel)).read()
    return float(re.search(r"#define\s+%s\s+(-?\d+)" % name, text).group(1))


def map_bounds():
    """{key: (low, high)} of the numbers of cnf <name> map, as map.c takes
    them"""
    m = define("glob_include/map_move.h", "MAP_MAX_M")
    alt = define("glob_include/map_move.h", "MAP_MAX_ALT")
    climb = define("glob_include/map_move.h", "MAP_MAX_CLIMB")
    return {"x": (-m, m), "y": (-m, m), "alt": (0, alt),
            "climb": (-climb, climb),
            "speed": (0, define("glob_include/map_move.h", "MAP_MAX_KMH")),
            "heading": (0, 360),
            "power": (define("glob_include/radio_wifi.h", "RADIO_POWER_MIN"),
                      define("glob_include/radio_wifi.h", "RADIO_POWER_MAX"))}


MAP_BOUNDS = map_bounds()


def map_refusal(words):
    """why the server refuses a number of cnf <name> map, None when none"""
    if len(words) < 3 or words[0] != "cnf" or words[2] != "map":
        return None
    for w in words[3:]:
        k, _, v = w.partition("=")
        if k not in MAP_BOUNDS:
            continue
        lo, hi = MAP_BOUNDS[k]
        try:
            ok = lo <= float(v) <= hi
        except ValueError:
            ok = False
        if not ok:
            return "%s: %g..%g in map.c" % (w, lo, hi)
    return None


class Dyn(Exception):
    """a value known only when the demo runs"""


def value(node, env):
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.Name) and node.id in env:
        return env[node.id]
    if isinstance(node, ast.BinOp) and isinstance(node.op, (ast.Mod, ast.Add)):
        a, b = value(node.left, env), value(node.right, env)
        return a % b if isinstance(node.op, ast.Mod) else a + b
    if isinstance(node, (ast.Tuple, ast.List)):
        return tuple(value(e, env) for e in node.elts)
    if isinstance(node, ast.Dict):
        return {value(k, env): value(v, env)
                for k, v in zip(node.keys, node.values)}
    if isinstance(node, ast.Subscript):
        return value(node.value, env)[value(node.slice, env)]
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
        return -value(node.operand, env)
    raise Dyn()


def demo_calls():
    """(path, line, words) of every cli call of the demos whose words are
    known before the run: literals and the constants of the module"""
    for pat in (os.path.join(ROOT, "demos", "**", "*.py"),
                os.path.join(ROOT, "toy_targz", "**", "*.py")):
        for path in sorted(glob.glob(pat, recursive=True)):
            tree = ast.parse(open(path, encoding="utf-8").read())
            env, net_first = {}, False
            for n in tree.body:
                if isinstance(n, ast.FunctionDef) and n.name == "cli":
                    net_first = bool(n.args.args)
                if not isinstance(n, ast.Assign):
                    continue
                try:
                    v = value(n.value, env)
                except Exception:
                    continue
                for t in n.targets:
                    if isinstance(t, ast.Name):
                        env[t.id] = v
                    elif isinstance(t, ast.Tuple) and \
                            isinstance(v, tuple) and len(v) == len(t.elts):
                        env.update((e.id, x) for e, x in zip(t.elts, v)
                                   if isinstance(e, ast.Name))
            for n in ast.walk(tree):
                if not (isinstance(n, ast.Call) and
                        getattr(n.func, "id", None) == "cli"):
                    continue
                args = n.args[1:] if net_first else n.args
                try:
                    if any(isinstance(a, ast.Starred) for a in args):
                        raise Dyn()
                    words = [str(value(a, env)) for a in args]
                except Exception:
                    continue
                yield path, n.lineno, words
            # the commands written out whole, run() blocks and the hints:
            # an f-string read with {NET} the net nemo, a line holding
            # another value left
            for n in ast.walk(tree):
                if isinstance(n, ast.JoinedStr):
                    text = "".join(
                        p.value if isinstance(p, ast.Constant) else
                        "nemo" if (isinstance(p, ast.FormattedValue) and
                                   getattr(p.value, "id", "") == "NET")
                        else "\x00" for p in n.values)
                elif isinstance(n, ast.Constant) and isinstance(n.value, str):
                    text = n.value
                else:
                    continue
                for nb, line in enumerate(text.split("\n")):
                    if "\x00" in line:
                        continue
                    m = WRITTEN_RE.match(line.strip())
                    if not m:
                        continue
                    try:
                        words = shlex.split(COMMENT_RE.split(m.group(1))[0])
                    except ValueError:
                        continue
                    yield path, n.lineno + nb, words


# a demo command written out whole, {NET} read as nemo
WRITTEN_RE = re.compile(r"^cloonix (?:--\S+ \S+ )*cli nemo (.+)$")


def doc_lines():
    for pat in DOCS:
        for path in sorted(glob.glob(pat, recursive=True)):
            text = open(path, encoding="utf-8").read()
            if path.endswith(".html"):
                text = html.unescape(re.sub(r"<[^>]+>", "", text))
            text = text.replace("\\\n", " ")
            for nb, line in enumerate(text.split("\n"), 1):
                m = LINE_RE.search(line)
                if m:
                    yield path, nb, m.group(1), m.group(2)


def check(cl, net, rest):
    """None when the client takes the line, else why not."""
    rest = CUT_RE.split(" " + rest + " ")[0].strip()
    if ("%s %s" % (net, rest)) in SHOWN_REFUSED:
        return None
    why = check_one(cl, net, rest)
    if why and COMMENT_RE.search(rest):
        if not check_one(cl, net, COMMENT_RE.split(rest)[0]):
            return None
    return why


def check_one(cl, net, rest):
    try:
        words = shlex.split(rest)
    except ValueError:
        return None
    if not words or net.startswith("<") or net.startswith("$") or \
       net in cl.CLI_VERBS or not re.match(r"^[A-Za-z0-9_.-]+$", net):
        return None
    try:
        words = cl.expand(["cli", net] + words)[2:]
    except (SystemExit, Exception):
        return None
    verb = words[0]
    if verb.startswith("<") or verb.startswith("$"):
        return None
    # help <verb>: a word of the client, not a verb
    if verb == "help" and words[1:2] and \
            words[1].strip("*,") in cl.CLI_VERBS:
        return None
    if verb not in cl.CLI_VERBS:
        return "no verb '%s' in the client" % verb
    # with a tty on both sides the client asks for the word that is missing
    comp = cl.load_sibling("cloonix_completion")
    if verb != "demo" and not re.search(r"[<$]|\.\.\.|…", rest) and \
       not comp.line_is_command(cl, ["cli", net] + words):
        return "typed in a terminal, it is asked for more"
    # two names: a ping followed, the client alone does it
    if verb in OWN_PATH or (verb == "why" and len(words) > 2):
        return None
    if cl.lab_line(verb, words[1:]) or verb == "apply":
        return None if len(words) > LAB_WORDS.get(verb, 0) else \
            "words are missing after %s" % verb
    if any(("<" in w) or ("$" in w) or ("..." in w) or ("…" in w)
           for w in words):
        return None
    err = io.StringIO()
    old, sys.stderr = sys.stderr, err
    # several settings of an a2b in a line, a request each; delay= alone may
    # be of a sat
    each = cl.a2b_ways(words[1], words[2:]) if verb == "cnf" and \
        len(words) > 2 and not re.match(r"delay=\D", words[2]) else []
    try:
        js = [cl.to_json([verb] + one, NETS, net if net in NETS else "nemo")
              for one in each or [words[1:]]][0]
    except SystemExit as stop:
        return "refused by the client: %s" % (stop.code or err.getvalue())
    except Exception as exc:
        return "the client broke on it: %s: %s" % (type(exc).__name__, exc)
    finally:
        sys.stderr = old
    if js is None and verb not in ("dump",):
        return "the client builds nothing from it"
    if js is None and verb == "dump" and len(words) > 1 and \
       words[1] not in cl.DUMP_REQ and words[1] not in cl.LINE_TOOLS and \
       words[1] not in ("namespaces", "reach", "lab"):
        return "no dump '%s' in the client" % words[1]
    return map_refusal(words)


NETS = {}


def main():
    cl = load_client()
    # the profile files the docs name are not on this machine: the line is
    # checked, the file is not read
    cl.text_file = lambda key, path: (path, "0 0\n")
    NETS.update(cl.parse_cfg(open(os.path.join(ROOT, "cloonix",
                                               "cloonix_config.py")).read()))
    bad = nb = 0
    for path, line, net, rest in doc_lines():
        nb += 1
        why = check(cl, net, rest)
        if why:
            bad += 1
            print("DOC CLI: %s:%d: cloonix cli %s %s\n    %s"
                  % (os.path.relpath(path, ROOT), line, net, rest.strip(),
                     why))
    dbad = dnb = 0
    for path, line, words in demo_calls():
        dnb += 1
        why = check_one(cl, "nemo", " ".join(shlex.quote(w) for w in words))
        if why:
            dbad += 1
            print("DEMO CLI: %s:%d: cloonix cli nemo %s\n    %s"
                  % (os.path.relpath(path, ROOT), line, " ".join(words), why))
    old = 0
    for path, line, text, why in older_forms():
        old += 1
        print("OLDER FORM: %s:%d: %s\n    %s"
              % (os.path.relpath(path, ROOT), line, text[:120], why))
    if bad or dbad or old:
        print("\n%d of %d cli line(s) of the docs and %d of %d cli call(s) "
              "of the demos do not match the client or the map, %d older "
              "form(s) in the tree" % (bad, nb, dbad, dnb, old))
        return 1
    print("the %d cli line(s) of the docs and the %d cli call(s) of the demos "
          "known before the run all parse in the client, the numbers of the "
          "map within its bounds" % (nb, dnb))
    return 0


if __name__ == "__main__":
    sys.exit(main())
