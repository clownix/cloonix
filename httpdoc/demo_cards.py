"""The buttons of the user book and the pages of the toy book, made at build
time from the lists the Demo picker reads: demos/packages for the bundle,
every toy_targz/<toy>_demo/packages for the toys. Written under doc/gen of
the book, which no one edits: a demo added to a list is a button at the next
build. conf.py of xdoc_user calls make_user, that of xdoc_toy make_toy.

A bundle demo links to its section in the demo chapters of the user book; a
toy demo to its section in the page of its toy, which holds the docstring of
its script, or, for a script not written yet, its line in the text of the
toy, doc/toy_<name>.inc.
"""
import ast
import html
import os
import re
from docutils.nodes import make_id

def find_root(start):
    d = os.path.abspath(start)
    while d != os.path.dirname(d):
        if os.path.isfile(os.path.join(d, "demos", "packages")):
            return d
        d = os.path.dirname(d)
    raise RuntimeError("demo_cards: no demos/packages above %s" % start)

def read_packages(path):
    """[(title, [(demo, line)])], the comments left out."""
    out = []
    for ln in open(path).read().split("\n"):
        if not ln.strip() or ln.startswith("#"):
            continue
        m = re.match(r"^(\d+)\s+(.*)$", ln)
        if m:
            out.append((m.group(2).strip(), []))
            continue
        demo, _, line = ln.strip().partition(" ")
        if not out:
            raise RuntimeError("demo_cards: %s: demo before package" % path)
        out[-1][1].append((demo, line.strip()))
    return out

def headings(rst, under):
    """[(title, id)] of the sections of one level of a chapter."""
    lines = open(rst).read().split("\n")
    out = []
    for i in range(1, len(lines)):
        if (re.match(r"^%s{4,}$" % re.escape(under), lines[i])
                and lines[i - 1].strip()
                and not re.match(r"^%s+$" % re.escape(under), lines[i - 1])
                and not (i >= 2 and re.match(r"^%s{4,}$" % re.escape(under),
                                             lines[i - 2]))):
            out.append((lines[i - 1].strip(), make_id(lines[i - 1].strip())))
    return out

def demo_targets(doc):
    """{demo: "<chapter>.html#<id>"}, as check_demos.py reads the
    sections: "routing/frrspider.py and frrspider_bgp.py" names two."""
    found = {}
    for f in sorted(os.listdir(doc)):
        if not re.match(r"^demos(-\w+)?\.rst$", f):
            continue
        for title, sid in headings(os.path.join(doc, f), "="):
            if ".py" not in title:
                continue
            names = re.findall(r"[\w/]+\.py", title)
            area = names[0].rsplit("/", 1)[0] + "/" if "/" in names[0] else ""
            for n in names:
                n = n if "/" in n or not area else area + n
                found[n] = "%s.html#%s" % (f[:-4], sid)
    return found

# the accent and the icon of a package of demos/packages, and of a toy
PKG_STYLE = {
    "The first network": "acc-green i-play",
    "The cloonix items": "acc-blue i-layers",
    "One wire, and what rides it": "acc-blue i-lan",
    "Addresses, names, time": "acc-cyan i-globe",
    "Routing": "acc-blue i-router",
    "Encryption and tunnels": "acc-red i-lock",
    "The edge": "acc-red i-shield",
    "Services": "acc-purple i-chat",
    "Staying up": "acc-green i-check",
    "Overlays and the real network": "acc-cyan i-layers",
    "Wifi": "acc-green i-wifi",
    "Satellites": "acc-amber i-sat",
    "Cellular": "acc-purple i-cell",
    "5G": "acc-purple i-cell",
    "Ships and aircraft": "acc-cyan i-plane",
}
TOY_STYLE = {
    "frr": "acc-blue i-router", "bird": "acc-blue i-router",
    "suricata": "acc-red i-shield", "bind": "acc-cyan i-globe",
    "asterisk": "acc-purple i-phone", "strongswan": "acc-red i-lock",
    "ovs": "acc-blue i-lan", "transport": "acc-cyan i-layers",
    "housekeeping": "acc-green i-clock", "sat": "acc-amber i-sat",
    "lte": "acc-purple i-cell", "wifi": "acc-green i-wifi",
}
# a demo of cloonix/ by its subject
DEMO_STYLE = {
    "all.py": "i-play", "cloonix/cnt.py": "i-cnt", "cloonix/kvm.py": "i-vm",
    "cloonix/a2b.py": "i-lan", "cloonix/sat.py": "acc-amber i-sat",
    "cloonix/lte.py": "acc-purple i-cell", "cloonix/nr.py": "acc-purple i-cell",
    "cloonix/snf.py": "i-capture",
    "cloonix/tap.py": "i-lan", "cloonix/nat.py": "i-globe",
    "cloonix/c2c.py": "i-layers", "cloonix/nginx.py": "i-globe",
    "cloonix/mount.py": "i-disk", "cloonix/limit.py": "i-clock",
    "cloonix/systemd.py": "i-cnt", "cloonix/cntwifi.py": "acc-green i-wifi",
    "cloonix/kvmwifi.py": "acc-green i-wifi",
    "cloonix/cntkvmwifi.py": "acc-green i-wifi", "cloonix/phy.py": "i-lan",
    "cloonix/realnet.py": "i-globe",
}

def tiles(items, toy=False, cls=""):
    """items: [(href, name, text)] or [(href, name, text, classes)]; cls,
    the accent and the icon of them all"""
    out = ['<div class="%s">' % " ".join(
        ["tiles"] + (["toy"] if toy else []) + ([cls] if cls else []))]
    for it in items:
        href, name, text = it[:3]
        mine = it[3] if len(it) > 3 and it[3] else ""
        out.append('<a class="%s" href="%s"><b>%s</b><span>%s</span></a>'
                   % (" ".join(["tile"] + ([mine] if mine else [])),
                      html.escape(href), html.escape(name), html.escape(text)))
    out.append("</div>")
    return out

def raw(lines):
    return [".. raw:: html", ""] + ["   " + l for l in lines] + [""]

def section(title, under):
    return [title, under * len(title), ""]

def toy_list(chapter):
    """[[name, tarball, text]] of the list of the toys, in its order."""
    out = []
    for ln in open(chapter).read().split("\n"):
        m = re.match(r"^    (cloonix-(\w+)-toy\.tar\.xz)\s+(.*)$", ln)
        if m:
            out.append([m.group(2), m.group(1), m.group(3).strip()])
        elif out and re.match(r"^ {20,}\S", ln):
            out[-1][2] += " " + ln.strip()
        elif out:
            break
    return out

def chapter_lines(path):
    """{script: text} of the demo list of the text of one toy."""
    out, last = {}, None
    if not os.path.isfile(path):
        return out
    for ln in open(path).read().split("\n"):
        m = re.match(r"^    (\w+\.py)\s{2,}(.*)$", ln)
        if m:
            last = m.group(1)
            out[last] = m.group(2).strip()
        elif last and re.match(r"^ {20,}\S", ln):
            out[last] += " " + ln.strip()
        else:
            last = None
    return out

def docstring(path):
    try:
        return ast.get_docstring(ast.parse(open(path).read()))
    except (OSError, SyntaxError):
        return None

def bundle_demos(text, target, lines):
    """The demos of the bundle a toy carries, named in its line of the list:
    "routing/frrspider.py, frrspider_bgp.py" names two."""
    out, area = [], ""
    for n in re.findall(r"[\w/]+\.py", text):
        if "/" in n:
            area = n.rsplit("/", 1)[0] + "/"
        else:
            n = area + n
        if n in target:
            out.append((USER_FROM_GEN + target[n], n, lines[n]))
    return out

# build-toy/doc/gen/<page>.html to build-user/doc/
USER_FROM_GEN = "../../../build-user/doc/"

def toy_page(root, doc, name, tarball, text, pkgs, carried):
    # a toy of demos of the bundle only has no package of its own
    head = pkgs[0][0] if pkgs else text.split(":")[0]
    title = "%s: %s" % (tarball[:-len(".tar.xz")], head)
    out = section(title, "=")
    out += [text, ""]
    out += raw(tiles([("../using.html", "Get it and run it",
                       "the download, the start, the kernel modules of some "
                       "demos")], toy=True, cls="i-box"))
    inc = os.path.join(doc, "toy_%s.inc" % name)
    if os.path.isfile(inc):
        out += [".. include:: ../toy_%s.inc" % name, ""]
    if carried:
        out += raw(['<h3 class="tiles-head">The demos of the bundle it '
                    'carries</h3>'] + tiles(carried, cls="i-play"))
    demos = [(d, l) for _, ds in pkgs for d, l in ds]
    if demos:
        out += raw(['<h3 class="tiles-head">%s</h3>' % html.escape(head)]
                   + tiles([("#" + make_id(d), d.split("/", 1)[1], l)
                            for d, l in demos], toy=True,
                           cls=TOY_STYLE.get(name, "")))
    lines = chapter_lines(inc)
    for d, l in demos:
        out += section(d, "-")
        out += [l, ""]
        ds = docstring(os.path.join(root, "toy_targz", d))
        if ds:
            out += ["::", ""] + ["    " + x if x.strip() else ""
                                 for x in ds.split("\n")] + [""]
        else:
            base = os.path.basename(d)
            if base in lines:
                out += [lines[base], ""]
            out += ["The script of this demo is not written yet.", ""]
    return "\n".join(out) + "\n"

def gen_dir(confdir):
    gen = os.path.join(confdir, "doc", "gen")
    os.makedirs(gen, exist_ok=True)
    for f in os.listdir(gen):
        os.remove(os.path.join(gen, f))
    return gen

def bundle(root, user_doc):
    """(packages of the bundle, {demo: target}), every demo checked to have
    its section."""
    target = demo_targets(user_doc)
    pkgs = read_packages(os.path.join(root, "demos", "packages"))
    for _, ds in pkgs:
        for d, _ in ds:
            if d not in target:
                raise RuntimeError("demo_cards: %s has no section in the "
                                   "demo chapters" % d)
    return pkgs, target

def make_user(confdir):
    """The demo buttons of user.rst: those of cloonix, then the others
    package by package."""
    root = find_root(confdir)
    gen = gen_dir(confdir)
    pkgs, target = bundle(root, os.path.join(confdir, "doc"))
    mine = [("doc/" + target[d], d, l, DEMO_STYLE.get(d, ""))
            for _, ds in pkgs for d, l in ds
            if d == "all.py" or d.startswith("cloonix/")]
    open(os.path.join(gen, "cards_cloonix.inc"), "w").write(
        "\n".join(raw(tiles(mine, cls="acc-blue"))))
    out = []
    for title, ds in pkgs:
        rest = [("doc/" + target[d], d, l) for d, l in ds
                if d != "all.py" and not d.startswith("cloonix/")]
        if rest:
            out += raw(['<h3 class="tiles-head">%s</h3>' % html.escape(title)]
                       + tiles(rest, cls=PKG_STYLE.get(title, "")))
    open(os.path.join(gen, "cards_net.inc"), "w").write("\n".join(out))

def make_toy(confdir):
    """The toy buttons of toy.rst and one page per toy, in the order of the
    list of doc/using.rst."""
    root = find_root(confdir)
    doc = os.path.join(confdir, "doc")
    gen = gen_dir(confdir)
    pkgs, target = bundle(root, os.path.join(root, "httpdoc", "xdoc_user",
                                             "doc"))
    lines = {d: l for _, ds in pkgs for d, l in ds}
    toys = toy_list(os.path.join(doc, "using.rst"))
    listed = set(n for n, _, _ in toys)
    for p in os.listdir(os.path.join(root, "toy_targz")):
        if (p.endswith("_demo") and p[:-5] not in listed and os.path.isfile(
                os.path.join(root, "toy_targz", p, "packages"))):
            raise RuntimeError("demo_cards: toy_targz/%s is not in the list "
                               "of doc/using.rst" % p)
    cards, pages = [], []
    for name, tarball, text in toys:
        p = os.path.join(root, "toy_targz", "%s_demo" % name, "packages")
        if not os.path.isfile(p):
            raise RuntimeError("demo_cards: %s has no %s" % (tarball, p))
        page = "toy-%s" % name
        open(os.path.join(gen, page + ".rst"), "w").write(
            toy_page(root, doc, name, tarball, text, read_packages(p),
                     bundle_demos(text, target, lines)))
        cards.append(("doc/gen/%s.html" % page, tarball[:-len(".tar.xz")],
                      text, TOY_STYLE.get(name, "")))
        pages.append("doc/gen/" + page)
    open(os.path.join(gen, "cards_toys.inc"), "w").write(
        "\n".join(raw(tiles(cards, toy=True))))
    out = [".. toctree::", "     :hidden:", "     :numbered:",
           "     :maxdepth: 1", "", "     doc/using.rst"]
    out += ["     " + p for p in pages]
    open(os.path.join(gen, "toctree_toys.inc"), "w").write("\n".join(out)
                                                          + "\n")
