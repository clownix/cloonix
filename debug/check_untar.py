#!/usr/bin/env python3
"""check_untar - untar.c and gz.c of the main server, compiled with the
sanitizers, on archives made here: the formats of tar (ustar, gnu, pax), long
names, links, holes, an entry given twice, the levels of gzip and several
members in one file, a plain tar; the tree is that of the archive. Then what
is refused with its reason: a name that goes up, a link that leads out, a
file cut at every size, one bit changed, a xz. No net, no root.

    python3 debug/check_untar.py [<image>.tar.gz ...]   those too, against tar
"""
import gzip
import io
import os
import random
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "../cloonix/cloonsrc/uml_cloonix_switch/src")
MAIN = """#include <stdio.h>
#include "untar.h"
int main(int argc, char **argv)
{
  char said[400];
  int result = (argc == 3) ? untar(argv[1], argv[2], said, 400) : 2;
  if (said[0])
    printf("%s\\n", said);
  return result ? 1 : 0;
}
"""
nb_ok = nb_ko = 0


def told(ok, what, more=""):
    global nb_ok, nb_ko
    nb_ok += bool(ok)
    nb_ko += not ok
    print("%s %s%s" % ("ok  " if ok else "KO  ", what, more if not ok else ""))


def tree(top):
    seen = {}
    for where, dirs, files in os.walk(top):
        for f in dirs + files:
            path = os.path.join(where, f)
            st = os.lstat(path)
            v = [stat.filemode(st.st_mode), st.st_mtime_ns]
            if stat.S_ISDIR(st.st_mode) and st.st_mtime_ns % 10**9:
                # made for its files, the archive does not name it
                v[1] = 0
            if stat.S_ISLNK(st.st_mode):
                v.append(os.readlink(path))
            elif stat.S_ISREG(st.st_mode):
                with open(path, "rb") as fd:
                    v += [st.st_nlink, hash(fd.read())]
            seen[os.path.relpath(path, top)] = v
    return seen


def erase(top):
    for where, dirs, _ in os.walk(top):
        for d in dirs:
            if not os.path.islink(os.path.join(where, d)):
                os.chmod(os.path.join(where, d), 0o700)
    shutil.rmtree(top)


def run(prog, archive, work):
    out = os.path.join(work, "out")
    if os.path.lexists(out):
        erase(out)
    os.mkdir(out)
    r = subprocess.run([prog, archive, out], capture_output=True, text=True,
                       timeout=120)
    if "Sanitizer" in r.stderr or "runtime error" in r.stderr:
        print(r.stderr[:3000])
        raise SystemExit("KO   a fault of the program on %s" % archive)
    return r.returncode, r.stdout.strip(), out


def add(tar, name, data=b"", mode=0o644, mtime=1700000000, **more):
    info = tarfile.TarInfo(name)
    info.mode, info.mtime, info.size = mode, mtime, len(data)
    for key, val in more.items():
        setattr(info, key, val)
    tar.addfile(info, io.BytesIO(data))


def archive(fmt, seed=1):
    rnd = random.Random(seed)
    out = io.BytesIO()
    words = [b"cloonix", b"a net", b"0123456789", b"\0" * 40, b"\n"]
    with tarfile.open(fileobj=out, mode="w", format=fmt) as t:
        add(t, "./", mode=0o755, type=tarfile.DIRTYPE)
        add(t, "./dev/", mode=0o755, type=tarfile.DIRTYPE)
        add(t, "./dev/null", mode=0o666, type=tarfile.CHRTYPE, devmajor=1,
            devminor=3)
        add(t, "./shut/", mode=0o555, type=tarfile.DIRTYPE)
        add(t, "./shut/in", b"x", mode=0o400)
        add(t, "./bin/su", b"s" * 700, mode=0o4755)
        add(t, "usr/lib/", mode=0o1777, type=tarfile.DIRTYPE)
        add(t, "lib", type=tarfile.SYMTYPE, linkname="/usr/lib")
        add(t, "lib/through", b"by the link\n")
        add(t, "hard", type=tarfile.LNKTYPE, linkname="./bin/su")
        add(t, "pipe", mode=0o600, type=tarfile.FIFOTYPE)
        add(t, "twice", b"first")
        add(t, "twice", b"second", mode=0o600)
        add(t, "was_link", type=tarfile.SYMTYPE, linkname="nowhere")
        add(t, "was_link", b"a file now")
        if fmt != tarfile.USTAR_FORMAT:
            add(t, "long/" + "n" * 90 + "/" + "m" * 180, b"long", mtime=7)
            add(t, "far", type=tarfile.SYMTYPE, linkname="k" * 300)
        for i in range(60):
            add(t, "d%d/f%d" % (i % 7, i), b"".join(
                rnd.choice(words) if rnd.random() < .7 else
                rnd.randbytes(rnd.randrange(60))
                for _ in range(rnd.randrange(1500))))
        add(t, "big", rnd.randbytes(70000) + b"\0" * 900000)
    return out.getvalue()


def wanted(got):
    """what tarfile and tar would not say the same way"""
    return (got.get("twice", [0])[0] == "-rw-------" and
            got.get("was_link", [""])[0] == "-rw-r--r--" and
            got.get("usr/lib/through") is not None and
            got.get("bin/su", [0, 0, 0])[2] == 2 and
            got.get("bin/su", [""])[0] == "-rwsr-xr-x" and
            got.get("shut", [""])[0] == "dr-xr-xr-x" and
            got.get("usr/lib", [0, 0])[1] == 1700000000 * 10**9 and
            "dev/null" not in got and "dev" in got)


def put(work, name, data):
    path = os.path.join(work, name)
    with open(path, "wb") as fd:
        fd.write(data)
    return path


def good(prog, work):
    first = None
    for what, fmt in (("gnu", tarfile.GNU_FORMAT), ("pax", tarfile.PAX_FORMAT),
                      ("ustar", tarfile.USTAR_FORMAT)):
        raw = archive(fmt)
        ways = [("level %d" % n, gzip.compress(raw, n)) for n in (0, 1, 6, 9)]
        cut = len(raw) // 3
        ways += [("two members", gzip.compress(raw[:cut]) +
                  gzip.compress(raw[cut:])),
                 ("zeros after", gzip.compress(raw) + bytes(999)),
                 ("not compressed", raw)]
        for how, data in ways:
            rc, said, out = run(prog, put(work, "a.tar.gz", data), work)
            got = tree(out)
            if fmt != tarfile.USTAR_FORMAT:
                first = first or got
            same = fmt == tarfile.USTAR_FORMAT or got == first
            told(rc == 0 and wanted(got) and same, "%s, %s" % (what, how),
                 ": %d %s" % (rc, said))


def holes(prog, work):
    src = os.path.join(work, "holes")
    os.mkdir(src)
    with open(src + "/f", "wb") as fd:
        for i in range(40):
            fd.seek(i * 300000)
            fd.write(b"%d" % i * 3000)
        fd.truncate(20000000)
    path = os.path.join(work, "h.tar.gz")
    subprocess.run(["tar", "--format=gnu", "-S", "-czf", path, "-C", src, "."],
                   check=True)
    rc, said, out = run(prog, path, work)
    same = rc == 0 and open(out + "/f", "rb").read() == \
        open(src + "/f", "rb").read()
    told(same, "tar -S", ": %s" % said)
    subprocess.run(["tar", "--format=posix", "-S", "-czf", path, "-C", src,
                    "."], check=True)
    rc, said, _ = run(prog, path, work)
    told(rc and "--sparse" in said, "tar -S in pax refused, the way said",
         ": %d %s" % (rc, said))


def one(name, **more):
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as t:
        for n, m in ((name, more),):
            add(t, n, m.pop("data", b""), **m)
    return gzip.compress(out.getvalue())


def refused(prog, work):
    for what, data, word in (
            ("a name that goes up", one("../out_of_it", data=b"x"), "goes up"),
            ("a name that goes up inside", one("a/../../b", data=b"x"),
             "goes up"),
            ("a hard link to nothing", one("a", type=tarfile.LNKTYPE,
                                           linkname="b"), "a link to b"),
            ("a xz", b"\xfd7zXZ\0" + bytes(2000), "but a xz"),
            ("a text", b"hello " * 500, "neither"),
            ("nothing", b"", "neither")):
        rc, said, _ = run(prog, put(work, "a.tar.gz", data), work)
        told(rc and word in said, "%s refused: %s" % (what, said))
    for name in ("p", "p/passwd"):
        out = io.BytesIO()
        with tarfile.open(fileobj=out, mode="w") as t:
            add(t, "p", type=tarfile.SYMTYPE, linkname=work)
            add(t, "p/hole", b"x")
        run(prog, put(work, "a.tar.gz", gzip.compress(out.getvalue())), work)
    told(not os.path.exists(work + "/hole"), "a link of the archive leads "
         "nowhere out of it")
    data = gzip.compress(archive(tarfile.PAX_FORMAT), 6)
    bad = 0
    for n in range(0, len(data) - 1, max(1, len(data) // 60)):
        rc, said, _ = run(prog, put(work, "a.tar.gz", data[:n]), work)
        bad += not (rc and said)
    told(not bad, "cut at 60 sizes, refused each time",
         ": %d taken" % bad)
    rnd = random.Random(5)
    bad = 0
    for _ in range(100):
        d = bytearray(data)
        d[rnd.randrange(12, len(d) - 9)] ^= 1 << rnd.randrange(8)
        rc, said, _ = run(prog, put(work, "a.tar.gz", bytes(d)), work)
        # a bit that no decoder reads: python says the same
        try:
            same = gzip.decompress(bytes(d)) == gzip.decompress(data)
        except (OSError, EOFError, zlib.error):
            same = False
        bad += not (rc and said) and not same
    told(not bad, "one bit changed, 100 times, refused each time",
         ": %d taken" % bad)
    raw = archive(tarfile.GNU_FORMAT)
    for _ in range(100):
        d = bytearray(raw)
        for _ in range(3):
            d[rnd.randrange(len(d) // 512) * 512 + rnd.randrange(512)] = \
                rnd.randrange(256)
        run(prog, put(work, "a.tar.gz", bytes(d)), work)
    told(1, "a plain tar with 3 bytes changed, 100 times: no fault")


def device(prog, work):
    """out of dev/, where nobody but root makes one: left out, told"""
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as t:
        for n in ("a/null", "a/zero"):
            add(t, n, mode=0o666, type=tarfile.CHRTYPE, devmajor=1, devminor=3)
        add(t, "after", b"x")
    rc, said, top = run(prog, put(work, "a.tar.gz", gzip.compress(
        out.getvalue())), work)
    told(rc == 0 and os.path.exists(top + "/after") and (
        os.path.exists(top + "/a/zero") or "a/null, 2 in all" in said),
        "a device out of dev/: %s" % (said or "made"), ": %d" % rc)


def image(prog, work, path):
    ref = os.path.join(work, "ref")
    os.mkdir(ref)
    subprocess.run(["tar", "--no-same-owner", "--anchored",
                    "--exclude=./dev/?*", "--exclude=dev/?*", "-p", "-xzf",
                    path, "-C", ref], check=True)
    rc, said, out = run(prog, path, work)
    a, b = tree(ref), tree(out)
    other = [k for k in set(a) | set(b) if a.get(k) != b.get(k)]
    told(rc == 0 and not other, "%s, %d entries, as tar" % (path, len(a)),
         ": %s %d differ, %s" % (said, len(other), other[:5]))
    erase(ref)


def main():
    work = tempfile.mkdtemp(prefix="untar")
    try:
        with open(work + "/main.c", "w") as fd:
            fd.write(MAIN)
        prog = work + "/untar"
        subprocess.run(["gcc", "-g", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-I", SRC, "-o", prog,
                        work + "/main.c", SRC + "/untar.c", SRC + "/gz.c"],
                       check=True)
        good(prog, work)
        holes(prog, work)
        refused(prog, work)
        device(prog, work)
        for path in sys.argv[1:]:
            image(prog, work, os.path.abspath(path))
    finally:
        if os.path.isdir(work + "/out"):
            erase(work + "/out")
        shutil.rmtree(work)
    print("[DONE ok=%d ko=%d]" % (nb_ok, nb_ko))
    sys.exit(bool(nb_ko))


if __name__ == "__main__":
    main()
