#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""check_packages.py: bundle_packages.py on a bundle of a few small files, its
four packages read back by python alone: what is in each, the modes, the
digests. The managers themselves are asked by distro_baked.sh."""
import gzip
import hashlib
import io
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROG = os.path.join(HERE, "../build_tools/packages/bundle_packages.py")
SUID = "usr/libexec/cloonix/cloonfs/bin/cloonix-suid-power"
WANT = {SUID: 0o4755, "etc/cloonix/cloonix.cfg": 0o644,
        "usr/bin/cloonix": 0o777, "var/lib/cloonix/bulk": 0o777,
        "usr/share/cloonix/demos": 0o1777,
        "usr/share/cloonix/demos/a.py": 0o755,
        "usr/libexec/cloonix/setup/post.sh": 0o644}


def tar_modes(data, what):
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        got = {m.name[2:] if m.name.startswith("./") else m.name: m.mode
               for m in t.getmembers()}
    bad = {p: got.get(p) for p in WANT if got.get(p) != WANT[p]}
    if bad:
        sys.exit("ERROR %s: modes %s" % (what, bad))
    return got


def rpm_tags(data, at):
    """The header at that place: its tags {number: (type, bytes)}, its end."""
    n, size = struct.unpack(">II", data[at + 8:at + 16])
    store = data[at + 16 + n * 16:at + 16 + n * 16 + size]
    index = sorted((struct.unpack(">IIiI", data[at + 16 + k * 16:
                                               at + 32 + k * 16])
                    for k in range(n)), key=lambda x: x[2])
    ends = [x[2] for x in index[1:]] + [size]
    return {x[0]: store[x[2]:e] for x, e in zip(index, ends)}, \
        at + 16 + n * 16 + size


def main():
    tmp = tempfile.mkdtemp(prefix="check_packages_")
    try:
        b = os.path.join(tmp, "b/cloonfs")
        for d in ("bin", "etc", "share/cloonix/demos", "../insider_agents"):
            os.makedirs(os.path.join(b, d))
        for name, mode in (("bin/cloonix", 0o755), ("etc/cloonix.cfg", 0o644),
                           ("bin/cloonix-main-server", 0o755),
                           ("bin/cloonix-suid-power", 0o755),
                           ("share/cloonix/demos/a.py", 0o755)):
            with open(os.path.join(b, name), "w") as f:
                f.write("CLOONIX_VERSION=7\n")
            os.chmod(os.path.join(b, name), mode)
        out = os.path.join(tmp, "out")
        subprocess.run([sys.executable, "-B", PROG, os.path.dirname(b), out],
                       check=True, stdout=subprocess.DEVNULL)
        read = {}
        for name in ("cloonix_7_amd64.deb", "cloonix-7-1.x86_64.rpm",
                     "cloonix-7-1-x86_64.pkg.tar.xz", "cloonix-7-r0.apk"):
            with open(os.path.join(out, name), "rb") as f:
                read[name.rsplit(".", 1)[1]] = f.read()
        at, parts = 8, {}
        while at < len(read["deb"]):
            size = int(read["deb"][at + 48:at + 58])
            parts[read["deb"][at:at + 16].split()[0]] = \
                read["deb"][at + 60:at + 60 + size]
            at += 60 + size + size % 2
        tar_modes(lzma.decompress(parts[b"data.tar.xz"]), "deb")
        tar_modes(lzma.decompress(read["xz"]), "arch")
        # two gzip one after the other, read as one tar
        got = tar_modes(gzip.decompress(read["apk"]), "apk")
        if ".pre-install" not in got:
            sys.exit("ERROR apk: no .pre-install")
        sign, at = rpm_tags(read["rpm"], 96)
        at += -at % 8
        tags, end = rpm_tags(read["rpm"], at)
        if sign[273][:64].decode() != \
                hashlib.sha256(read["rpm"][at:end]).hexdigest():
            sys.exit("ERROR rpm: the digest of the header")
        files = lzma.decompress(read["rpm"][end:])
        if (b"./" + SUID.encode() + b"\0") not in files or \
                b"post.sh" not in tags[1024]:
            sys.exit("ERROR rpm: %s or its script not there" % SUID)
    finally:
        shutil.rmtree(tmp)
    print("the bundle goes in a .deb, a .rpm, a .pkg.tar.xz and an .apk")


if __name__ == "__main__":
    main()
