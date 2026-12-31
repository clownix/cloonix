# cloonix_demo.py -- "cloonix cli <net> demo [name]": list the demos, play
# one.
import os
import re
import sys

# those of a toy are in it, whatever this machine has
TOY_DEMOS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__))), "rootfs/cloonix/cloonfs/share/cloonix/demos")
DEMO_DIR = os.environ.get("CLOONIX_DEMO_DIR") or (
    TOY_DEMOS if os.path.isdir(TOY_DEMOS) else "/usr/share/cloonix/demos")

def demo_files(sub):
    """The playable files of one directory."""
    try:
        return sorted(f for f in os.listdir(sub)
                      if not f.startswith(".")
                      and os.path.isfile(os.path.join(sub, f))
                      and f.endswith(".py"))
    except OSError:
        return []

def demo_list():
    """What can be played: all.py, then <area>/<demo>.py"""
    try:
        areas = sorted(n for n in os.listdir(DEMO_DIR)
                       if not n.startswith(".") and n != "lib")
    except OSError:
        return []
    return demo_files(DEMO_DIR) + [
        os.path.join(a, f) for a in areas
        for f in demo_files(os.path.join(DEMO_DIR, a))]

# The ways a docstring can open, longest first.
QUOTES = ['r"""', "r'''", 'r"', '"""', "'''", '"', "'"]

def demo_summary(path):
    """The one line a demo says about itself, after "<name> - " in the head of
    its docstring."""
    try:
        with open(path) as f:
            f.readline()
            head = f.readline().strip()
    except OSError:
        return ""
    for quote in QUOTES:
        if head.startswith(quote):
            head = head[len(quote):]
            break
    _, sep, rest = head.partition(" - ")
    head = (rest if sep else head).strip().rstrip(".")
    if len(head) > 52:
        head = head[:52].rsplit(" ", 1)[0] + "..."
    return head

def demo_target(rest):
    """The demo name of the words of the guide, joined with slashes."""
    return "/".join(w for w in rest if w)

# What the next word of a demo name is called, one per level of demos/.
DEMO_PLACES = ("<area>", "<demo>")

def demo_place(prefix):
    """What to call the place reached."""
    depth = len([w for w in prefix.split("/") if w])
    under = demo_level(prefix)
    if under and all(w.endswith(".py") for w in under):
        return DEMO_PLACES[-1]
    return DEMO_PLACES[min(depth, len(DEMO_PLACES) - 1)]

def demo_level(prefix):
    """What lies directly under one place of demos/, as {word: its line}; a
    level holding a single directory is walked through."""
    prefix = prefix.strip("/")
    prefix = (prefix + "/") if prefix else ""
    depth = prefix.count("/")
    under = {}
    for name in demo_list():
        if not name.startswith(prefix):
            continue
        parts = name.split("/")
        under.setdefault(parts[depth], []).append(name)
    if len(under) == 1:
        word = list(under)[0]
        if len(under[word]) > 1:
            return dict(("%s/%s" % (word, w), line)
                        for w, line in demo_level(prefix + word).items())
    out = {}
    for word in sorted(under):
        held = under[word]
        if len(held) == 1 and len(held[0].split("/")) <= depth + 2:
            out[word] = demo_summary(os.path.join(DEMO_DIR, held[0]))
        else:
            children = sorted(set(n.split("/")[depth + 1] for n in held))
            line = ", ".join(children)
            out[word] = line if len(line) <= 52 else line[:49] + "..."
    return out

def demo_find(want):
    """The file a name asks for, or None: routing/frrmix.py, frrmix.py, frrmix,
    or an area that holds one."""
    for ext in ("", ".py"):
        cand = os.path.join(DEMO_DIR, want + ext)
        if os.path.isfile(cand):
            return cand
    hits = demo_under(want)
    if len(hits) == 1:
        return os.path.join(DEMO_DIR, hits[0])
    if hits:
        return None
    for name in demo_list():
        base = os.path.basename(name)
        if base == want or os.path.splitext(base)[0] == want:
            return os.path.join(DEMO_DIR, name)
    return None

def demo_course():
    """[(demo, its line)] of the list, those written for this toy alone when it
    is a toy of one subject."""
    try:
        with open(os.path.join(DEMO_DIR, "packages"), encoding="utf-8") as f:
            rows = re.findall(r"^(\w+/\S+\.py) +(.*)", f.read(), re.M)
    except OSError:
        return []
    return [r for r in rows if "_demo/" in r[0]] or rows

def demo_under(want):
    """The demos a directory holds, empty when the name is not one."""
    if not want:
        return []
    return [n for n in demo_list()
            if n == want or n.startswith(want.rstrip("/") + "/")]

def demo_about(word):
    """The demos whose docstring holds a word that begins so."""
    found, rx = [], re.compile(r"\b" + re.escape(word), re.I)
    for name in demo_list() if len(word) > 2 else ():
        try:
            with open(os.path.join(DEMO_DIR, name), encoding="utf-8") as f:
                doc = f.read().split('"""')[1:2]
        except (OSError, ValueError):
            continue
        if doc and rx.search(doc[0]):
            found.append(name)
    return found


def demo_resolve(want):
    """demo_find, and a word about why when it comes back empty."""
    path = demo_find(want)
    if path:
        return path
    hits = demo_under(want)
    if hits:
        sys.stderr.write("%s holds several demos, name one:\n" % want)
        for f in hits:
            sys.stderr.write("  %s\n" % f)
    return None

def run(net, argv):
    """Play a demo, or list them with no name."""
    import shutil
    import signal
    import subprocess
    # beside this file, on the path of the client
    from cloonix_apply import labs
    if not argv:
        found = demo_list()
        if not found:
            sys.stderr.write("no demo in %s\n" % DEMO_DIR)
            return 1
        print("demos in %s:" % DEMO_DIR)
        for f in found:
            print("  %s" % f)
        if labs():
            print("labs, a net each and its tests:")
            for name in labs():
                print("  cloonix cli %s apply %s --only --test" % (net, name))
        return 0

    want = demo_target(argv)
    path = want
    if not os.path.isfile(path):
        path = demo_resolve(want)
        if not path and want in labs():
            sys.stderr.write("%s is a lab, not a demo:\ncloonix cli %s apply "
                             "%s --only --test\n" % (want, net, want))
            return 1
        if not path:
            if not demo_under(want):
                import difflib
                about = demo_about(want)
                near = difflib.get_close_matches(want, [
                    os.path.basename(n)[:-3] for n in demo_list()], 1)
                sys.stderr.write("no demo called '%s'%s\n" % (
                    want, ", it is a subject of:" if about else
                    ", %s meant?" % near[0] if near else ""))
                for name in about:
                    sys.stderr.write("  %-28s %s\n" % (name, demo_summary(
                        os.path.join(DEMO_DIR, name))))
            return 1
    with open(path) as f:
        first = f.readline()
    # A demo is a python programme and must say so on its first line.
    if not (first.startswith("#!") and "python" in first):
        sys.stderr.write("%s does not start with a python shebang: a demo "
                         "is a\npython programme and opens with "
                         "#!/usr/bin/env python3\n" % path)
        return 1
    # Run through this interpreter: no shebang or execute bit needed.
    print(">>> %s %s" % (path, net), flush=True)
    cmd = [sys.executable, path, net]
    # its lines of cloonix by this client, that of a toy is not in the PATH
    own = os.path.join(os.path.dirname(os.path.realpath(__file__)), "cloonix")
    if os.path.realpath(shutil.which("cloonix") or "") != own:
        os.environ.setdefault("CLOONIX_CLIENT", own)
    # a ctrl-c is the demo's, which has things to put back: subprocess.call
    # would kill it a quarter of a second after
    was = signal.signal(signal.SIGINT, lambda *_: None)
    try:
        rc = subprocess.call(cmd)
    except OSError as err:
        sys.stderr.write("cannot run %s: %s\n" % (path, err))
        rc = 1
    finally:
        signal.signal(signal.SIGINT, was)
    print("[DONE ok=%d ko=%d]" % (0 if rc else 1, 1 if rc else 0))
    return rc
