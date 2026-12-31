#!/usr/bin/env python3
"""sub_pasted - the lines that the README, the news, the site and the user
book give to copy, played as a reader pastes them: page by page, each from an
empty net, in the order of the page, in bash, from an empty directory.

    ./sub_pasted.py [net] [peer] [page...]          defaults: nemo mito

  whole      a page of WHOLE: every line of it ends well, on a machine that
             has what it asks
  the rest   a line that names an item its page did not make, made by a demo
             or drawn on the canvas, is counted and left; any other refusal
             fails
  toy        the pages of the site alone; with no image, a container is made of
             the files of the toy
  files      the text of a lab in the page is written in its lab.yml

Not played: a line with a <placeholder>, a demo, a download, what opens a
browser, another net, a disk of bulk written by --persistent, an image that a
save makes in bulk, cloonix start, stop, try, learn and check, that other suites play.
"""
import html

from sublib import *

TREE = os.environ.get("TESTITALL_TREE", os.path.normpath(os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..")))
DOC = "httpdoc/xdoc_user/doc/"
# the pages that make the net they speak of
PAGES = (["README.md", "depeche_linuxfr_cloonix_102.md", "announce_102_en.md"] +
         ["httpdoc/%s.html" % x for x in ("start", "commencer", "index")] +
         [DOC + x + ".rst" for x in (
             "overview", "first-demo", "interface", "items", "wired", "a2b",
             "speed", "radio", "wifi", "bt", "sat", "satellites", "lte",
             "cellular", "nr", "fiveg")])
WHOLE = ("README.md", "start.html", "commencer.html", "overview.rst",
         "first-demo.rst", "speed.rst", "nr.rst")
IMAGE = "docker:nginx"      # a download: trixie in its place
WORK = os.path.join(tempfile.gettempdir(), "tisub_pasted")
BLOCK = {".md": r"```[^\n]*\n(.*?)```", ".html": r"<pre[^>]*>(.*?)</pre>",
         ".rst": r"(?:::|code-block:: \w+)\n\n((?:[ ]{3,}[^\n]*\n|\n)+)"}
OTHERS = re.compile(r"cli \S+ (?:demo|web|open|trace)\b|cloonix (?:start|stop|"
                    r"get|try|learn|check|demo|completion|atop)\b|cli fido |--persistent|"
                    r" save \w+ \w+$")
ENDLESS = re.compile(r" sniff |tcpdump")
# what a machine may lack: a kvm, a radio, the cap of a cpu, an image, ipv6
HERE_NOT = re.compile(r"No hardware virtualisation|host module missing|"
                      r"no /sys/fs/cgroup|no cgroup of its own|no image \w+|"
                      r"a kvm has 1 to \d+ cpus|is not in /\S+/bulk|wireshark: command not found|"
                      r"Address family not supported|Operation not supported|"
                      r"name resolution|not known")
# an item that the page does not make, a file of its reader
ORPHAN = re.compile(r"(?:of|has) that name|called|named|is captured|"
                    r"[Nn]o such file|no kvm or cnt|not a directory|"
                    r"has no wlan|100% packet loss|address by dhcp|"
                    r"no machine of the net|needs a terminal|"
                    r"the nat knows no address|"
                    r"anycast_web bgp_two")


def blocks(path):
    """The blocks of a page, their text as a reader sees it."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    ext = os.path.splitext(path)[1]
    for m in re.finditer(BLOCK[ext], text, re.S):
        body = m.group(1)
        if ext == ".html":
            body = html.unescape(re.sub(r"<[^>]+>", "", body))
        lines = body.split("\n")
        left = min((len(x) - len(x.lstrip()) for x in lines if x.strip()),
                   default=0)
        yield text[:m.start()].count("\n") + 1, "\n".join(
            x[left:] for x in lines)


def commands(body):
    """The cloonix lines of a block, with no prompt and no comment."""
    for line in re.sub(r"\\\n\s*", "", body).split("\n"):
        line = re.sub(r"^\$ ", "", line)
        if not re.match(r"(?:\./bin/)?cloonix ", line):
            continue
        yield re.split(r"\s{3,}|\s+# ", line.removeprefix("./bin/"))[0].strip()


def played(line):
    """None when the line ends well, else its words."""
    env = dict(os.environ, LC_ALL="C.UTF-8", PATH=os.path.dirname(CLOONIX[-1]) + ":" +
               os.environ["PATH"])
    line = re.sub(r"\bcli nemo\b", "cli " + NET, line).replace(IMAGE, "trixie")
    if not in_bulk("trixie", images()):
        line = re.sub(r" trixie\b(?!\.)", " self_rootfs", line)
    # what a save writes goes with the page
    line = line.replace(" /tmp/", " %s/" % WORK)
    show(line)
    endless = ENDLESS.search(line)
    try:
        r = subprocess.run(["bash", "-c", line], cwd=WORK, env=env, text=True,
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, errors="replace",
                           timeout=4 if endless else 240)
    except subprocess.TimeoutExpired:
        return None if endless else "no end in 240 s"
    return (r.stdout.strip()[-400:] or "exit %d" % r.returncode) \
        if r.returncode else None


def page(path):
    name, bad, nb, left = os.path.basename(path), [], 0, 0
    since, whole = time.monotonic(), name in WHOLE
    erase(NET)
    os.mkdir(WORK)
    for at, body in blocks(path):
        m = re.match(r"# (\w+\.yml)\n", body)
        if m or re.match(r"nodes:\n", body):
            with open(os.path.join(WORK, m.group(1) if m else "lab.yml"), "w") as f:
                f.write(body.replace(IMAGE, "trixie"))
            continue
        for line in commands(body):
            if re.search(r"<\w|\.\.\.", line) or OTHERS.search(line):
                continue
            t = time.monotonic()
            words = played(line)
            if time.monotonic() - t > 5:
                show("   in %d s" % (time.monotonic() - t))
            if words and HERE_NOT.search(words):
                # what follows may need it
                left, whole = left + 1, False
                show("   left: " + words.split("\n")[-1])
            elif words and not whole and ORPHAN.search(words):
                left += 1
                show("   left: " + words.split("\n")[-1])
            elif words:
                bad.append("%s:%d  %s\n%s" % (name, at, line, words))
                show("KO " + bad[-1])
            else:
                nb += 1
    print("%s: %d lines end well, %d name what the page does not make, %d s" % (
        name, nb, left, time.monotonic() - since), flush=True)
    shutil.rmtree(WORK)
    return bad


def sub_pasted():
    asked = sys.argv[3:]
    if not os.path.exists(os.path.join(TREE, PAGES[0])):
        raise Skip("the pages are not beside debug/")
    shutil.rmtree(WORK, ignore_errors=True)
    bad = []
    try:
        for name in PAGES:
            # a toy: the pages that speak of one
            if TOY and not asked and name.startswith(DOC):
                continue
            if not asked or os.path.basename(name) in asked:
                bad += page(os.path.join(TREE, name))
    finally:
        shutil.rmtree(WORK, ignore_errors=True)
        erase(NET)
    if bad:
        raise Fail("%d lines of the pages fail:\n%s" % (len(bad),
                                                        "\n".join(bad)))


if __name__ == "__main__":
    run("the lines of the pages, as a reader pastes them", sub_pasted)
