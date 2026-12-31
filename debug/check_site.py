#!/usr/bin/env python3
"""The web site and the figures of the three books.

- every local link and image of httpdoc/*.html exists (downloads/ is filled
  on the server, build-user, build-toy and build-dev by httpdoc/cmd: skipped
  when not built)
- no page, no image of the pages, no address of clownix.net in the texts has an
  underscore in its name, downloads/ apart
- each page has a title and a description of its own, and what a link to it
  shows elsewhere: og:title, og:description, og:image, a picture that exists
- every svg of xdoc_user/svg, xdoc_toy/svg and xdoc_dev/svg is well-formed
  xml and is shown by a page of its book
- every image an rst or an inc names exists
- the course table of learn.html names every demo of each package of
  demos/packages, and no other, all.py the player of the others apart
- learn.html names every exercise fix_* of demos/labs, and the pages say how
  many there are
    ./check_site.py
"""
import glob
import os
import re
import sys
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
DOC = os.path.normpath(os.path.join(HERE, "..", "httpdoc"))
LINK_RE = re.compile(r'(?:href|src)="([^"#?]+)')
IMG_RE = re.compile(r"^\s*\.\. (?:image|figure)::\s*(\S+)", re.M)


def site_links():
    bad = []
    for page in sorted(glob.glob(os.path.join(DOC, "*.html"))):
        for url in LINK_RE.findall(open(page, encoding="utf-8").read()):
            if re.match(r"^[a-z]+:", url) or url.startswith("downloads/"):
                continue
            path = os.path.normpath(os.path.join(DOC, url))
            top = os.path.relpath(path, DOC).split(os.sep)[0]
            if top in ("build-user", "build-toy", "build-dev") and \
               not os.path.isdir(os.path.join(DOC, top)):
                continue
            if not os.path.exists(path):
                bad.append("%s links %s, which does not exist"
                           % (os.path.basename(page), url))
    return bad


def site_names():
    """no underscore in the address of a page or of an image: the line under a
    link hides it. The downloads keep the names of their files."""
    bad = ["%s: an underscore in an address" % os.path.relpath(f, DOC)
           for f in sorted(glob.glob(os.path.join(DOC, "*.html")) +
                           glob.glob(os.path.join(DOC, "img", "*")) +
                           glob.glob(os.path.join(DOC, "xdoc_*", "doc", "*.rst")))
           if "_" in os.path.basename(f)]
    for f in sorted(glob.glob(os.path.join(DOC, "..", "*.md")) +
                    glob.glob(os.path.join(DOC, "*.html"))):
        for url in re.findall(r"https?://clownix\.net/[^\s)>\"'`]+",
                              open(f, encoding="utf-8").read()):
            if "_" in url and "/downloads/" not in url:
                bad.append("%s: an underscore in %s" % (os.path.basename(f), url))
    return bad


def site_heads():
    bad, seen = [], {}
    for page in sorted(glob.glob(os.path.join(DOC, "*.html"))):
        name, text = os.path.basename(page), open(page, encoding="utf-8").read()
        for what, want in (("title", r"<title>(.+?)</title>"),
                           ("description", r'name="description" content="(.+?)"'),
                           ("og:title", r'"og:title" content="(.+?)"'),
                           ("og:description", r'"og:description" content="(.+?)"'),
                           ("og:image", r'"og:image" content="https://[^/]+/(.+?)"')):
            m = re.search(want, text)
            if not m:
                bad.append("%s has no %s" % (name, what))
            elif what == "og:image" and \
                    not os.path.exists(os.path.join(DOC, m.group(1))):
                bad.append("%s shows %s, which does not exist" % (name, m.group(1)))
            elif what in ("title", "description") and \
                    seen.setdefault(m.group(1), name) != name:
                bad.append("%s has the %s of %s" % (name, what, seen[m.group(1)]))
    return bad


def book_figures(book):
    bad = []
    root = os.path.join(DOC, book)
    shown = set()
    for rst in (glob.glob(os.path.join(root, "**", "*.rst"), recursive=True) +
                glob.glob(os.path.join(root, "**", "*.inc"), recursive=True)):
        for img in IMG_RE.findall(open(rst, encoding="utf-8").read()):
            path = os.path.normpath(os.path.join(root, img.lstrip("/"))
                                    if img.startswith("/") else
                                    os.path.join(os.path.dirname(rst), img))
            shown.add(path)
            if not os.path.exists(path):
                bad.append("%s names %s, which does not exist"
                           % (os.path.relpath(rst, DOC), img))
    for svg in sorted(glob.glob(os.path.join(root, "svg", "*.svg"))):
        try:
            ET.parse(svg)
        except ET.ParseError as err:
            bad.append("%s is not well-formed: %s"
                       % (os.path.relpath(svg, DOC), err))
        if os.path.normpath(svg) not in shown:
            bad.append("%s is shown by no page of %s"
                       % (os.path.relpath(svg, DOC), book))
    return bad


def exercises():
    """learn.html names every lab fix_*, the pages say how many there are."""
    names = {os.path.basename(d) for d in
             glob.glob(os.path.join(DOC, "..", "demos", "labs", "fix_*"))}
    text = open(os.path.join(DOC, "learn.html"), encoding="utf-8").read()
    bad = ["learn.html and demos/labs differ on %s" % name for name in
           sorted(names ^ set(re.findall(r"<code>(fix_\w+)</code>", text)))]
    words = {11: ("Eleven", "onze"), 12: ("Twelve", "douze"),
             13: ("Thirteen", "treize"), 14: ("Fourteen", "quatorze")}
    say = words.get(len(names), (str(len(names)),) * 2)
    for page, word in (("learn.html", say[0] + " labs come broken"),
                       ("index.html", say[0] + " more have"),
                       ("start.html", say[0].lower() + " networks with a fault"),
                       ("commencer.html", say[1] + " réseaux en panne")):
        if word not in open(os.path.join(DOC, page), encoding="utf-8").read():
            bad.append('%s does not say "%s"' % (page, word))
    return bad


def course_table():
    """Each row of the course of learn.html against demos/packages."""
    pkg, cur = {}, None
    for line in open(os.path.join(DOC, "..", "demos", "packages"),
                     encoding="utf-8"):
        m = re.match(r"^(\d+) ", line)
        if m:
            cur = int(m.group(1))
            pkg[cur] = set()
            continue
        m = re.match(r"^([a-z0-9_]+/)?([a-z0-9_]+\.py)\s", line)
        if m and cur is not None and m.group(2) != "all.py":
            pkg[cur].add((m.group(1) or "") + m.group(2))
    page = open(os.path.join(DOC, "learn.html"), encoding="utf-8").read()
    rows = re.findall(r"<tr><td><b>(\d+)</b></td><td>[^<]*</td><td><code>"
                      r"([^<]*)</code>", page)
    bad = []
    for num, code in rows:
        named, area = set(), ""
        for word in code.split():
            if "/" in word:
                area = word.split("/")[0] + "/"
                named.add(word)
            else:
                named.add(area + word)
        want = pkg.get(int(num), set())
        globbed = {w for w in named if "*" in w}
        named -= globbed
        for w in globbed:
            pat = re.compile("^" + re.escape(w).replace("\\*", ".*") + "$")
            named |= {d for d in want if pat.match(d)}
        for d in sorted(want - named):
            bad.append("learn.html, package %s: %s not in its row" % (num, d))
        for d in sorted(named - want):
            bad.append("learn.html, package %s: %s not in demos/packages"
                       % (num, d))
    if len(rows) != len(pkg):
        bad.append("learn.html: %d rows in the course, demos/packages has "
                   "%d packages" % (len(rows), len(pkg)))
    return bad


def main():
    bad = site_links() + site_names() + site_heads() + exercises() + course_table()
    for book in ("xdoc_user", "xdoc_toy", "xdoc_dev"):
        bad += book_figures(book)
    for line in bad:
        print("SITE: " + line)
    if bad:
        return 1
    print("the site links, the figures of the three books and the course of "
          "learn.html are all there")
    return 0


if __name__ == "__main__":
    sys.exit(main())
