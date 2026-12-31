#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""bundle_packages.py <cloonix-bundle directory> <out directory>

The bundle as four packages, on the machine that has just made it: its
programs and its libraries as they are, nothing compiled, nothing asked of a
repository, no tool of a distribution.

    cloonix_<num>_amd64.deb              debian, ubuntu
    cloonix-<num>-1.x86_64.rpm           fedora, rocky, opensuse
    cloonix-<num>-1-x86_64.pkg.tar.xz    arch
    cloonix-<num>-r0.apk                 alpine

Only python3 is asked of the distribution, the client runs on it. The files
are where native.sh of this directory puts those of a package compiled by a
distribution, and the scripts are those of its recipes: debian/, cloonix.spec,
arch/, alpine/."""
import gzip
import hashlib
import io
import lzma
import multiprocessing
import os
import re
import stat
import struct
import sys
import tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LIBEXEC = "usr/libexec/cloonix"
SHARE = "usr/share/cloonix"
CFG = "etc/cloonix/cloonix.cfg"
AUTHORS = "Vincent Perrier and Claude.ai"
URL = "https://clownix.net"


def text(*path):
    with open(os.path.join(HERE, *path)) as f:
        return f.read()


class Entry:
    """A file, a directory or a link of the package: path has no slash at
    its head."""
    def __init__(self, path, mode, data=b"", link=None):
        self.path, self.mode, self.data, self.link = path, mode, data, link
        self.dir = stat.S_ISDIR(mode)


# ------------------------------------------------------------ what it holds

def entries(bundle):
    """{path: Entry} of the bundle, each in its place in the system."""
    out = {}

    def add(path, mode, data=b"", link=None):
        up = os.path.dirname(path)
        while up and up not in out:
            out[up] = Entry(up, stat.S_IFDIR | 0o755)
            up = os.path.dirname(up)
        out[path] = Entry(path, mode, data, link)

    def tree(src, dst):
        for d, dirs, files in os.walk(src):
            dirs[:] = sorted(x for x in dirs if x != "__pycache__")
            rel = os.path.relpath(d, src)
            at = dst if rel == "." else os.path.join(dst, rel)
            add(at, stat.S_IFDIR | 0o755)
            for name in sorted(files + [x for x in dirs if os.path.islink(
                    os.path.join(d, x))]):
                full = os.path.join(d, name)
                if os.path.islink(full):
                    add(os.path.join(at, name), stat.S_IFLNK | 0o777,
                        link=os.readlink(full))
                    continue
                run = os.stat(full).st_mode & 0o111
                with open(full, "rb") as f:
                    add(os.path.join(at, name),
                        stat.S_IFREG | (0o755 if run else 0o644), f.read())

    tree(os.path.join(bundle, "cloonfs"), LIBEXEC + "/cloonfs")
    tree(os.path.join(bundle, "insider_agents"), LIBEXEC + "/insider_agents")
    # the demos and the licences, where the users find them
    demos = LIBEXEC + "/cloonfs/share/cloonix/demos"
    licences = LIBEXEC + "/cloonfs/share/cloonix/licences"
    for p in sorted(p for p in out if p.startswith(LIBEXEC +
                                                   "/cloonfs/share")):
        e = out.pop(p)
        if p == demos or p.startswith(demos + "/"):
            add(SHARE + "/demos" + p[len(demos):], e.mode, e.data, e.link)
        elif p == licences or p.startswith(licences + "/"):
            add("usr/share/doc/cloonix/licences" + p[len(licences):], e.mode,
                e.data, e.link)
    # the config, which the managers of packages keep when it was changed
    cfg = out.pop(LIBEXEC + "/cloonfs/etc/cloonix.cfg")
    add(CFG, stat.S_IFREG | 0o644, cfg.data)
    add(LIBEXEC + "/cloonfs/etc/cloonix.cfg", stat.S_IFLNK | 0o777,
        link="/" + CFG)
    add("usr/bin/cloonix", stat.S_IFLNK | 0o777,
        link="../libexec/cloonix/cloonfs/bin/cloonix")
    for name in ("pre.sh", "post.sh", "remove.sh"):
        add(LIBEXEC + "/setup/" + name, stat.S_IFREG | 0o644,
            text(name).encode())
    add("usr/share/man/man1/cloonix.1.gz", stat.S_IFREG | 0o644,
        gzip.compress(text("cloonix.1").encode(), 9, mtime=0))
    for path, name in (("usr/share/doc/cloonix/LICENSE", "LICENSE"),
                       # cloonix in the menu of the desktop
                       ("usr/share/applications/cloonix.desktop",
                        "build_tools/packages/cloonix.desktop"),
                       ("usr/share/icons/hicolor/128x128/apps/cloonix.png",
                        "httpdoc/img/cloonix128.png")):
        with open(os.path.join(ROOT, name), "rb") as f:
            add(path, stat.S_IFREG | 0o644, f.read())
    add(SHARE + "/cert", stat.S_IFDIR | 0o755)
    for path, mode in ((SHARE + "/demos", 0o1777), (SHARE + "/pcap", 0o1777),
                       ("var/lib/cloonix", 0o1777),
                       ("var/lib/cloonix/bulk", 0o777)):
        add(path, stat.S_IFDIR | mode)
    # the only setuid program of cloonix
    out[LIBEXEC + "/cloonfs/bin/cloonix-suid-power"].mode = \
        stat.S_IFREG | 0o4755
    return [out[p] for p in sorted(out)]


def about():
    """What cloonix.spec says of the package."""
    spec = text("cloonix.spec")
    head = dict(re.findall(r"^(Summary|License):\s*(.*)$", spec, re.M))
    head["about"] = re.search(r"^%description\n(.*?)\n\n", spec,
                              re.M | re.S).group(1)
    for name in ("pre", "post", "preun"):
        head[name] = re.search(r"^%%%s\n(.*?)\n(?=\n%%)" % name, spec,
                               re.M | re.S).group(1).replace(
                                   "%{_libexecdir}", "/usr/libexec")
        if "%{" in head[name]:
            sys.exit("ERROR a macro of cloonix.spec left in %%%s" % name)
    return head


# ------------------------------------------------------------------- tar

def tar_of(items, date, dot="", pax=None):
    """The bytes of a tar of these entries, all of root, all of that date;
    dot before each name, pax the headers of an entry or None."""
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w", format=tarfile.PAX_FORMAT
                      if pax else tarfile.GNU_FORMAT) as t:
        for e in items:
            i = tarfile.TarInfo(dot + e.path)
            i.mode, i.mtime = stat.S_IMODE(e.mode), date
            i.uname = i.gname = "root"
            if e.dir:
                i.type = tarfile.DIRTYPE
            elif e.link is not None:
                i.type, i.linkname = tarfile.SYMTYPE, e.link
            else:
                i.size = len(e.data)
            if pax:
                i.pax_headers = pax(e)
            t.addfile(i, io.BytesIO(e.data) if i.size else None)
    return out.getvalue()


def plain(name, data, mode=0o644):
    return Entry(name, stat.S_IFREG | mode, data.encode()
                 if isinstance(data, str) else data)


def total(items):
    return sum(len(e.data) for e in items)


def md5(e):
    return hashlib.md5(e.data).hexdigest()


# ------------------------------------------------------------------- deb

def deb(items, num, date, head):
    scripts = [plain(name, text("debian", name).replace("#DEBHELPER#\n", ""),
                     0o755) for name in ("preinst", "postinst", "prerm")]
    control = ("Package: cloonix\nVersion: %s\nArchitecture: amd64\n"
               "Maintainer: %s <%s>\nInstalled-Size: %d\nDepends: python3\n"
               "Section: net\nPriority: optional\nHomepage: %s\n"
               "Description: %s\n%s\n"
               % (num, AUTHORS, URL, total(items) // 1024 + 1, URL,
                  head["Summary"], "\n".join(
                      " " + l for l in head["about"].split("\n"))))
    sums = "".join("%s  %s\n" % (md5(e), e.path) for e in items
                   if stat.S_ISREG(e.mode))
    inside = [plain("control", control), plain("conffiles", "/%s\n" % CFG),
              plain("md5sums", sums)] + scripts
    top = Entry("", stat.S_IFDIR | 0o755)
    out = b"!<arch>\n"
    for name, data in (
            ("debian-binary", b"2.0\n"),
            ("control.tar.xz", lzma.compress(tar_of([top] + inside, date,
                                                    "./"))),
            ("data.tar.xz", lzma.compress(tar_of([top] + items, date,
                                                 "./")))):
        out += b"%-16s%-12d%-6d%-6d%-8o%-10d`\n" % (
            name.encode(), date, 0, 0, 0o100644, len(data))
        out += data + b"\n" * (len(data) % 2)
    return "cloonix_%s_amd64.deb" % num, out


# ------------------------------------------------------------------ arch

def arch(items, num, date, head):
    info = ("pkgname = cloonix\npkgbase = cloonix\nxdata = pkgtype=pkg\n"
            "pkgver = %s-1\npkgdesc = %s\nurl = %s\nbuilddate = %d\n"
            "packager = %s\nsize = %d\narch = x86_64\n%sbackup = %s\n"
            "depend = python\n"
            % (num, head["Summary"], URL, date, AUTHORS, total(items),
               "".join("license = %s\n" % l
                       for l in head["License"].split(" AND ")), CFG))
    first = [plain(".PKGINFO", info),
             plain(".INSTALL", text("arch", "cloonix.install"))]
    tree = ["#mtree", "/set type=file uid=0 gid=0"]
    for e in first + items:
        name = "./" + "".join(c if c.isalnum() or c in "/._-+@:,=~" else
                              "\\%03o" % ord(c) for c in e.path)
        line = "%s time=%d.0 mode=%o" % (name, date, stat.S_IMODE(e.mode))
        if e.dir:
            line += " type=dir"
        elif e.link is not None:
            line += " type=link link=%s" % e.link
        else:
            line += " size=%d sha256digest=%s" % (
                len(e.data), hashlib.sha256(e.data).hexdigest())
        tree.append(line)
    first.append(plain(".MTREE", gzip.compress(
        ("\n".join(tree) + "\n").encode(), mtime=0)))
    return ("cloonix-%s-1-x86_64.pkg.tar.xz" % num,
            lzma.compress(tar_of(first + items, date)))


# ---------------------------------------------------------------- alpine

def apk(items, num, date, head):
    def sha1(e):
        if e.dir:
            return {}
        data = e.data if e.link is None else e.link.encode()
        return {"APK-TOOLS.checksum.SHA1": hashlib.sha1(data).hexdigest()}

    data = gzip.compress(tar_of(items, date, pax=sha1), 9, mtime=0)
    info = ("pkgname = cloonix\npkgver = %s-r0\npkgdesc = %s\nurl = %s\n"
            "builddate = %d\npackager = %s\nsize = %d\narch = x86_64\n"
            "origin = cloonix\nlicense = %s\ndepend = python3\n"
            "datahash = %s\n"
            % (num, head["Summary"], URL, date, AUTHORS, total(items),
               head["License"], hashlib.sha256(data).hexdigest()))
    first = [plain(".PKGINFO", info)]
    for name in ("pre-install", "post-install", "pre-upgrade", "post-upgrade",
                 "pre-deinstall"):
        first.append(plain("." + name, text("alpine", "cloonix." + name),
                           0o755))
    # two gzip one after the other are one tar: the end of the first is cut
    control = tar_of(first, date).rstrip(b"\0")
    control += b"\0" * (-len(control) % 512)
    return ("cloonix-%s-r0.apk" % num,
            gzip.compress(control, 9, mtime=0) + data)


# ------------------------------------------------------------------- rpm

INT16, INT32, STRING, BIN, STRINGS, I18N = 3, 4, 6, 7, 8, 9


def rpm_header(tags, region):
    """A header of rpm: tags {number: (type, value)}, each value aligned in
    a store, all under the region that its digests are of."""
    index, store = [], b""
    for tag in sorted(tags):
        kind, v = tags[tag]
        if kind == INT16:
            store += b"\0" * (-len(store) % 2)
            data, count = struct.pack(">%dH" % len(v), *v), len(v)
        elif kind == INT32:
            store += b"\0" * (-len(store) % 4)
            data, count = struct.pack(">%dI" % len(v), *v), len(v)
        elif kind == BIN:
            data, count = v, len(v)
        elif kind == STRING:
            data, count = v.encode() + b"\0", 1
        else:
            data = b"".join(x.encode() + b"\0" for x in v)
            count = len(v)
        index.append(struct.pack(">IIII", tag, kind, len(store), count))
        store += data
    n = len(index) + 1
    head = struct.pack(">IIII", region, BIN, len(store), 16)
    store += struct.pack(">IIiI", region, BIN, -n * 16, 16)
    return (b"\x8e\xad\xe8\x01\0\0\0\0" + struct.pack(">II", n, len(store)) +
            head + b"".join(index) + store)


def cpio(items, date):
    out = io.BytesIO()

    def one(name, mode, data, ino, links):
        raw = name.encode() + b"\0"
        out.write(b"070701" + b"".join(b"%08x" % x for x in (
            ino, mode, 0, 0, links, date if ino else 0, len(data), 0, 0, 0, 0,
            len(raw), 0)))
        out.write(raw + b"\0" * (-(110 + len(raw)) % 4))
        out.write(data + b"\0" * (-len(data) % 4))

    for k, e in enumerate(items):
        one("./" + e.path, e.mode, e.data if e.link is None
            else e.link.encode(), k + 1, 2 if e.dir else 1)
    one("TRAILER!!!", 0, b"", 0, 1)
    return out.getvalue()


def rpm(items, num, date, head):
    # the directories of the system are not of the package
    items = [e for e in items if "cloonix" in e.path]
    payload = cpio(items, date)
    packed = lzma.compress(payload, format=lzma.FORMAT_XZ,
                           check=lzma.CHECK_CRC32)
    dirs = sorted(set(os.path.dirname("/" + e.path) + "/" for e in items))
    sizes = [len(e.data) if e.link is None else len(e.link) for e in items]
    n = len(items)
    # by its file: the package of opensuse has another name
    needs = [("/usr/bin/python3", 0, ""), ("/bin/sh", 0, "")] + [
        ("rpmlib(%s)" % k, 1 << 24 | 10, v) for k, v in (
            ("CompressedFileNames", "3.0.4-1"), ("FileDigests", "4.6.0-1"),
            ("PayloadFilesHavePrefix", "4.0-1"), ("PayloadIsXz", "5.2-1"))]
    needs.sort()
    tags = {
        100: (STRINGS, ["C"]),
        1000: (STRING, "cloonix"), 1001: (STRING, num), 1002: (STRING, "1"),
        1004: (I18N, [head["Summary"]]), 1005: (I18N, [head["about"]]),
        1006: (INT32, [date]), 1007: (STRING, "localhost"),
        1009: (INT32, [sum(sizes)]), 1011: (STRING, AUTHORS),
        1014: (STRING, head["License"]), 1016: (I18N, ["Unspecified"]),
        1020: (STRING, URL), 1021: (STRING, "linux"),
        1022: (STRING, "x86_64"), 1023: (STRING, head["pre"]),
        1024: (STRING, head["post"]), 1025: (STRING, head["preun"]),
        1028: (INT32, sizes), 1030: (INT16, [e.mode for e in items]),
        1033: (INT16, [0] * n), 1034: (INT32, [date] * n),
        1035: (STRINGS, [hashlib.sha256(e.data).hexdigest()
                         if stat.S_ISREG(e.mode) else "" for e in items]),
        1036: (STRINGS, [e.link or "" for e in items]),
        # a config that is kept when it was changed
        1037: (INT32, [1 | 1 << 4 if e.path == CFG else 0 for e in items]),
        1039: (STRINGS, ["root"] * n), 1040: (STRINGS, ["root"] * n),
        1044: (STRING, "cloonix-%s-1.src.rpm" % num),
        1045: (INT32, [0xffffffff] * n),
        1047: (STRINGS, ["cloonix"]),
        1048: (INT32, [x[1] for x in needs]),
        1049: (STRINGS, [x[0] for x in needs]),
        1050: (STRINGS, [x[2] for x in needs]),
        1064: (STRING, "4.18"),
        1085: (STRING, "/bin/sh"), 1086: (STRING, "/bin/sh"),
        1087: (STRING, "/bin/sh"),
        1095: (INT32, [1] * n), 1096: (INT32, list(range(1, n + 1))),
        1097: (STRINGS, [""] * n),
        1112: (INT32, [8]), 1113: (STRINGS, [num + "-1"]),
        1116: (INT32, [dirs.index(os.path.dirname("/" + e.path) + "/")
                       for e in items]),
        1117: (STRINGS, [os.path.basename(e.path) for e in items]),
        1118: (STRINGS, dirs),
        1124: (STRING, "cpio"), 1125: (STRING, "xz"), 1126: (STRING, "6"),
        5011: (INT32, [8]),
        5092: (STRINGS, [hashlib.sha256(packed).hexdigest()]),
        5093: (INT32, [8]),
        5097: (STRINGS, [hashlib.sha256(payload).hexdigest()]),
    }
    header = rpm_header(tags, 63)
    sign = rpm_header({
        269: (STRING, hashlib.sha1(header).hexdigest()),
        273: (STRING, hashlib.sha256(header).hexdigest()),
        1000: (INT32, [len(header) + len(packed)]),
        1004: (BIN, hashlib.md5(header + packed).digest()),
        1007: (INT32, [len(payload)])}, 62)
    sign += b"\0" * (-len(sign) % 8)
    lead = struct.pack(">IBBHH66sHH16s", 0xedabeedb, 3, 0, 0, 1,
                       ("cloonix-%s-1" % num).encode(), 1, 5, b"")
    return ("cloonix-%s-1.x86_64.rpm" % num, lead + sign + header + packed)


# ------------------------------------------------------------------------

def make(job):
    kind, bundle, out, num, date = job
    name, data = kind(entries(bundle), num, date, about())
    with open(os.path.join(out, name + ".new"), "wb") as f:
        f.write(data)
    os.rename(os.path.join(out, name + ".new"), os.path.join(out, name))
    return name, len(data)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    bundle, out = sys.argv[1:]
    cfg = os.path.join(bundle, "cloonfs/etc/cloonix.cfg")
    if not os.path.isfile(cfg):
        sys.exit("ERROR %s is no cloonix-bundle: no %s" % (bundle, cfg))
    with open(cfg) as f:
        num = re.search(r"^CLOONIX_VERSION=(\d+)", f.read(), re.M).group(1)
    date = int(os.environ.get("SOURCE_DATE_EPOCH") or os.stat(
        os.path.join(bundle, "cloonfs/bin/cloonix-main-server")).st_mtime)
    os.makedirs(out, exist_ok=True)
    with multiprocessing.Pool(4) as p:
        for name, size in p.imap(make, [(k, bundle, out, num, date)
                                        for k in (deb, rpm, arch, apk)]):
            print("%s %d kB" % (name, size // 1024))


if __name__ == "__main__":
    main()
