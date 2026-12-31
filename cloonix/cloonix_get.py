# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix get: the images of the guests, fetched into bulk.

    cloonix get                          what the site has, what bulk has
    cloonix get trixie frr_trixie        for add cnt
    cloonix get trixie.qcow2             for add kvm
    cloonix get docker:nginx             for add cnt, from a registry
    cloonix get ./image.tar              for add cnt, from docker save

With an image of a registry or of a file: name=<its name in bulk>;
start=<script>, started in place of the program of the image; init=<script>,
the same as the first program of the container, for a systemd of the image.

A download cut goes on where it stopped at the next get. Its sha256 is the one
of the SHA256SUMS beside it on the site; only then the image appears in bulk.
CLOONIX_DOWNLOADS=<url> takes another place laid out as the site, a server of
the room or file:///media/key/downloads.
"""
import contextlib
import fcntl
import gzip
import hashlib
import http.client
import os
import shutil
import sys
import tarfile
import time
import urllib.error
import urllib.request
import zlib

import cloonix_oci as oci

SITE = "https://clownix.net/downloads"
HERE = os.path.dirname(os.path.realpath(__file__))


def toy():
    """(its net, its <net>cmd, its bulk) when this client is that of a toy, by
    what setup.sh has written, else None."""
    top = os.path.dirname(HERE)
    try:
        with open(os.path.join(top, "config", "box.cnf")) as f:
            said = dict((w[-1], w[1]) for w in map(str.split, f)
                        if len(w) == 3 and w[0] == "bind")
        cmd = next(n for n in os.listdir(top) if n.endswith("cmd"))
        return cmd[:-3], os.path.join(top, cmd), said["/root/bulk_host"]
    except (OSError, KeyError, StopIteration):
        return None


BULK = (toy() or [""] * 3)[2] or "/var/lib/cloonix/bulk"
CNT_DIRS = ("cnt_bulk", "cnt_demo_bulk")
KVM_DIRS = ("kvm_bulk", "kvm_demo_bulk")
PIECE = 1 << 20
TRIES = 5
Refused = oci.Refused


def site():
    return (os.environ.get("CLOONIX_DOWNLOADS") or SITE).rstrip("/")


class Held(Refused):
    """Bulk has it: nothing to do, nothing wrong."""


def size_text(n):
    return "%.1f GB" % (n / (1 << 30)) if n >= 1 << 30 else \
        "%d MB" % max(1, n / (1 << 20))


def names_of(asked):
    """(the name in bulk, the file on the site, the directories it may be
    in) of trixie, trixie.tar.gz, trixie.qcow2 or trixie.qcow2.gz"""
    name = os.path.basename(asked)
    for end in (".tar.gz", ".gz"):
        if name.endswith(end):
            name = name[:-len(end)]
    if not name or name.startswith("."):
        raise Refused("%s is not the name of an image" % asked)
    kvm = name.endswith(".qcow2")
    dirs = KVM_DIRS if kvm else CNT_DIRS
    stem = name[:-len(".qcow2")] if kvm else name
    if stem.endswith("_trixie"):
        dirs = dirs[::-1]
    return name, name + (".gz" if kvm else ".tar.gz"), dirs


def good_name(name):
    """A name that add cnt takes for an image of bulk."""
    return bool(name) and oci.bulk_name(name, "") == name and \
        not name.endswith((".qcow2", ".tar.gz", "_targz"))


def in_bulk(name, bulk):
    """add takes that name already."""
    if name.endswith(".qcow2"):
        return os.path.exists(os.path.join(bulk, name))
    return any(os.path.exists(os.path.join(bulk, name + end))
               for end in ("", ".tar.gz"))


class SafeRedirect(urllib.request.HTTPRedirectHandler):
    """From https to https only."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if req.full_url.startswith("https:") and \
                not newurl.startswith("https:"):
            raise urllib.error.HTTPError(
                newurl, code, "sent out of https, to %s" % newurl, headers, fp)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


urllib.request.install_opener(urllib.request.build_opener(SafeRedirect))


def ask(url, start=0):
    req = urllib.request.Request(url)
    if start:
        req.add_header("Range", "bytes=%d-" % start)
    return urllib.request.urlopen(req, timeout=30)


def missing(err):
    """The site answers and has no such file."""
    if isinstance(err, urllib.error.HTTPError):
        return err.code in (403, 404)
    return isinstance(err.reason, FileNotFoundError) or \
        "No such file" in str(err.reason)


def sums_of(where):
    """{file: sha256} of a directory of the site, None without the list."""
    try:
        with ask("%s/%s/SHA256SUMS" % (site(), where)) as r:
            text = r.read(PIECE).decode("utf-8", "replace")
    except urllib.error.URLError as err:
        if missing(err):
            return None
        raise
    found = {}
    for line in text.splitlines():
        w = line.split()
        if len(w) == 2 and len(w[0]) == 64:
            found[w[1].lstrip("*")] = w[0].lower()
    return found


class Progress:
    """One line on a terminal, nothing elsewhere."""

    def __init__(self, name, total, start):
        self.name, self.total, self.start = name, total, start
        self.t0 = self.told = time.time()
        self.tty = sys.stderr.isatty()

    def at(self, done, last=False):
        now = time.time()
        if not self.tty or (now - self.told < 0.3 and not last):
            return
        self.told = now
        rate = (done - self.start) / max(now - self.t0, 0.001)
        sys.stderr.write("\r%s  %s of %s  %s/s   " % (
            self.name, size_text(done),
            size_text(self.total) if self.total else "?", size_text(rate)))
        if last:
            sys.stderr.write("\n")


def room_for(size, bulk, name):
    """Before the download: a .qcow2.gz grows some three times."""
    want = size * (4 if name.endswith(".qcow2") else 1)
    free = shutil.disk_usage(bulk).free
    if free < want:
        raise Refused("%s asks for some %s, %s has %s free"
                      % (name, size_text(want), bulk, size_text(free)))


def total_of(r, start):
    """The whole size, from the answer to a get that began at start."""
    left = r.headers.get("Content-Length")
    return start + int(left) if left and left.isdigit() else 0


def download(url, part, name, bulk, opened=ask):
    """url into part, from the end of part when it holds a beginning; a cut
    is taken up TRIES times."""
    fails = 0
    while True:
        have = os.path.getsize(part) if os.path.exists(part) else 0
        try:
            with opened(url, have) as r:
                if have and getattr(r, "status", None) != 206:
                    have = 0
                total = total_of(r, have)
                room_for(max(total - have, 0), bulk, name)
                prog = Progress(name, total, have)
                with open(part, "ab" if have else "wb") as out:
                    while True:
                        data = r.read(PIECE)
                        if not data:
                            break
                        out.write(data)
                        have += len(data)
                        fails = 0
                        prog.at(have)
                prog.at(have, last=True)
            if not total or have >= total:
                return
            why = "cut at %s of %s" % (size_text(have), size_text(total))
        except urllib.error.HTTPError as err:
            # the whole file is there already
            if err.code == 416 and have:
                return
            raise
        except (OSError, EOFError, http.client.HTTPException) as err:
            if isinstance(err, OSError) and err.errno == 28:
                raise Refused("%s is full" % bulk)
            why = str(getattr(err, "reason", err))
        fails += 1
        if fails >= TRIES:
            raise Refused("%s: %s; the same command goes on from there"
                          % (url, why))
        sys.stderr.write("%s: %s, again\n" % (name, why))
        time.sleep(fails)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for data in iter(lambda: f.read(PIECE), b""):
            h.update(data)
    return h.hexdigest()


def gunzip(src, dst):
    """dst from src, or src read to its end when dst is None: a gzip holds
    the checksum of what it carries."""
    try:
        with gzip.open(src) as f, open(dst or os.devnull, "wb") as out:
            shutil.copyfileobj(f, out, PIECE)
        if not os.path.getsize(src):
            raise EOFError
    except EOFError:
        raise Refused("its end is missing")
    except (gzip.BadGzipFile, zlib.error) as err:
        raise Refused("it is damaged: %s" % err)


def find(name, file, dirs):
    """(url, sha256 or None) of the file, in the first directory that has
    it."""
    listed = False
    for where in dirs:
        sums = sums_of(where)
        url = "%s/%s/%s" % (site(), where, file)
        if sums is not None:
            listed = True
            if file in sums:
                return url, sums[file]
            continue
        try:
            with ask(url):
                return url, None
        except urllib.error.URLError as err:
            if not missing(err):
                raise
    raise Refused("%s has no %s%s%s" % (
        site(), file, ", its images:\ncloonix get" if listed else "",
        "" if name.endswith(".qcow2") else
        "\nthe one of Docker Hub:\ncloonix get docker:%s" % name))


def put(part, name, file, bulk, want):
    """The file whole and checked, under the name add takes, at once."""
    if not want:
        sys.stderr.write("WARNING: the site gives no SHA256SUMS for %s, its "
                         "own checksum only is read\n" % file)
    try:
        if name.endswith(".qcow2"):
            big = os.path.join(bulk, ".get_" + name)
            oci.own_only(big)
            try:
                gunzip(part, big)
                os.chmod(big, 0o644)
                os.replace(big, os.path.join(bulk, name))
            finally:
                if os.path.exists(big):
                    os.unlink(big)
            os.unlink(part)
        else:
            if not want:
                gunzip(part, None)
            os.chmod(part, 0o644)
            os.replace(part, os.path.join(bulk, file))
    except Refused as err:
        os.unlink(part)
        raise Refused("%s: %s, fetch it again" % (file, err))


@contextlib.contextmanager
def alone(part, name):
    with open(part + ".lock", "a", opener=lambda path, flags: os.open(
            path, flags | os.O_NOFOLLOW, 0o666)) as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            raise Refused("another cloonix get fetches %s" % name)
        try:
            oci.own_only(part)
            yield
        finally:
            os.unlink(part + ".lock")


def get_oci(asked, name, bulk, again, own):
    """An image of a registry, or of a file of docker save."""
    def free(its):
        if in_bulk(its, bulk) and not again:
            raise Held("%s is in %s already; cloonix get --again %s makes it "
                       "anew, cloonix get %s name=<other> beside it"
                       % (its, bulk, asked, asked))

    with alone(os.path.join(bulk, ".get_docker"), "an image of a registry"):
        try:
            if oci.is_file(asked):
                oci.from_file(asked, name, bulk, free, own)
            else:
                oci.from_registry(asked, name, bulk, free, room_for, download,
                                  sha256_of, own)
        except (tarfile.TarError, EOFError, zlib.error) as err:
            raise Refused("%s cannot be read: %s" % (asked, err))
        except (OSError, ValueError, KeyError,
                http.client.HTTPException) as err:
            raise Refused("%s: %s" % (asked, getattr(err, "reason", err)))


def get_one(asked, bulk, again):
    name, file, dirs = names_of(asked)
    if name == "self_rootfs" and toy():
        raise Held("self_rootfs is in the toy itself, nothing to fetch: cloonix "
                   "cli %s add cnt <name> eth=1 self_rootfs" % toy()[0])
    if in_bulk(name, bulk) and not again:
        print("%s is in %s already; cloonix get --again %s fetches it anew"
              % (name, bulk, name))
        return
    part = os.path.join(bulk, ".get_" + file)
    with alone(part, name):
        url, want = find(name, file, dirs)
        print(url, flush=True)
        for last in (False, True):
            download(url, part, name, bulk)
            if not want or sha256_of(part) == want:
                break
            # a beginning of an older image, then the end of this one
            os.unlink(part)
            if last:
                raise Refused("%s: its sha256 is not the one of "
                              "SHA256SUMS" % url)
        put(part, name, file, bulk, want)
    print("%s is in %s: cloonix cli <net> add %s <name> ... %s"
          % (name, bulk, "kvm" if name.endswith(".qcow2") else "cnt", name))


def listing(bulk):
    """Every image of the site, those of bulk marked."""
    nb = 0
    for title, dirs in (("add cnt", CNT_DIRS), ("add kvm", KVM_DIRS)):
        names = []
        for where in dirs:
            end = ".gz" if where in KVM_DIRS else ".tar.gz"
            names += [file[:-len(end)] for file in sorted(sums_of(where) or {})
                      if file.endswith(end)]
        nb += len(names)
        if names:
            print("%s, * in bulk:" % title)
            wide = max(len(n) for n in names) + 3
            across = max(1, 78 // wide)
            for i in range(0, len(names), across):
                print("".join(
                    ("* " if in_bulk(n, bulk) else "  ") + n.ljust(wide - 2)
                    for n in names[i:i + across]).rstrip())
    if not nb:
        raise Refused("%s gives no list of its images, see "
                      "https://clownix.net/downloads.html" % site())
    return 0


def ready(asked, bulk=BULK):
    """The name in bulk of docker:<image>, fetched when it is not there; None
    when it cannot be."""
    try:
        name = oci.Registry(asked).name
    except Refused as err:
        sys.stderr.write("%s\n" % err)
        return None
    return name if in_bulk(name, bulk) or not run([asked], bulk) else None


def script_of(words):
    """("start" or "init", the script) of start=<file> or init=<file>"""
    if not words:
        return None
    if len(words) > 1:
        raise Refused("one of start= and init=, once")
    key, _, path = words[0].partition("=")
    try:
        with open(os.path.expanduser(path), "rb") as f:
            text = f.read(PIECE)
    except OSError as err:
        raise Refused("%s: %s" % (words[0], err.strerror))
    if not text.startswith(b"#!"):
        raise Refused("%s: a script begins by #!, as #!/bin/sh" % words[0])
    return key, text


def run(args, bulk=BULK):
    again = "--again" in args
    wrong = [a for a in args if a.startswith("-") and a != "--again"]
    if wrong:
        sys.stderr.write("get takes names of images and --again, not %s\n"
                         % " ".join(wrong))
        return 2
    scripts = [a for a in args if a.startswith(("start=", "init="))]
    asked = [a for a in args if a != "--again" and a not in scripts and
             not a.startswith("name=")]
    names = [a[len("name="):] for a in args if a.startswith("name=")]
    if names and (len(names) > 1 or len(asked) != 1 or
                  not oci.wanted(asked[0]) or
                  not good_name(names[0])):
        sys.stderr.write("name=<letters, digits, _ - .>, with no .qcow2 or "
                         ".tar.gz, goes with one image of a registry or one "
                         "file\n")
        return 2
    if scripts and (len(asked) != 1 or not oci.wanted(asked[0])):
        sys.stderr.write("start= and init= go with one image of a registry "
                         "or one file\n")
        return 2
    try:
        if not asked:
            return listing(bulk)
        own = script_of(scripts)
        if not os.access(bulk, os.W_OK):
            raise Refused("%s cannot be written, the images go in it; this "
                          "says how:\ncloonix check" % bulk)
        rc = 0
        for one in asked:
            try:
                if oci.wanted(one):
                    get_oci(one, "".join(names), bulk, again, own)
                else:
                    get_one(one, bulk, again)
            except Held as held:
                print(held)
            except Refused as err:
                sys.stderr.write("%s\n" % err)
                rc = 1
        return rc
    except Refused as err:
        sys.stderr.write("%s\n" % err)
    except (OSError, ValueError, http.client.HTTPException) as err:
        sys.stderr.write("%s: %s\n" % (site(), getattr(err, "reason", err)))
    except KeyboardInterrupt:
        sys.stderr.write("\nstopped; the same command goes on from there\n")
    return 1
