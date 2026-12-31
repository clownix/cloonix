#!/usr/bin/env python3
"""check_public_repo - the container images made ready for the site,
vm_create/public_repo.sh: an image of each distribution, with the lines its
builder writes, names the public address in its copy, signed, and no mirror;
the other files of the copy are those of the image, their owner, mode and
links; the image is as it was. One that names no mirror: exit 2; an address
with no public one: an error, no copy. No image, no network."""
import hashlib
import io
import os
import re
import subprocess
import sys
import tarfile
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VM = os.path.join(HERE, "..", "vm_create")
M = "http://10.117.0.1"
TRUST = "[ trusted=yes allow-insecure=yes ] "
RPM = ("[cloonix-%s]\nname=cloonix local mirror - %s\nbaseurl=%s/\nenabled=1\n"
       "gpgcheck=0\nsslverify=0\nskip_if_unavailable=False\n\n")
APT, YUM = "etc/apt/sources.list", "etc/yum.repos.d/cloonix-local.repo"
ZYP = "etc/zypp/repos.d/cloonix-local.repo"
LEAP = RPM % ("oss", "Leap", M + "/leap/16.1/repo/oss")
FEDORA = M + "/fedora/%s/45/Everything/x86_64%s"
METALINK = "metalink=https://mirrors.fedoraproject.org/metalink?repo="
FKEY = "/etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-45-x86_64"
RKEY = "/etc/pki/rpm-gpg/RPM-GPG-KEY-Rocky-10"
# distribution: its files, then the lines wanted in the copy
IMAGES = {
    "trixie": ({APT: "deb %s%s/trixie trixie main\n"
                     "deb %s%s/trixie trixie-updates main\n"
                     "deb %s%s/trixie-security trixie-security main\n"
                     % ((TRUST, M) * 3)},
               ["deb http://deb.debian.org/debian trixie main",
                "deb http://deb.debian.org/debian trixie-updates main",
                "deb http://deb.debian.org/debian-security trixie-security "
                "main"]),
    "resolute": ({APT: "deb %s%s/resolute resolute main universe\n"
                       "deb %s%s/resolute resolute-security main universe\n"
                       % ((TRUST, M) * 2)},
                 ["deb http://archive.ubuntu.com/ubuntu resolute main "
                  "universe", "deb http://archive.ubuntu.com/ubuntu "
                  "resolute-security main universe"]),
    "alpine": ({"etc/apk/repositories": M + "/alpine/main\n" + M +
                "/alpine/community\n", "etc/alpine-release": "3.25.1\n"},
               ["http://dl-cdn.alpinelinux.org/alpine/v3.25/main",
                "http://dl-cdn.alpinelinux.org/alpine/v3.25/community"]),
    "arch": ({"etc/pacman.d/mirrorlist":
              "Server = " + M + "/arch/$repo/os/$arch\n"},
             ["Server = https://geo.mirror.pkgbuild.com/$repo/os/$arch"]),
    "leap": ({YUM: LEAP, ZYP: LEAP},
             ["baseurl=https://cdn.opensuse.org/distribution/leap/16.1/repo/"
              "oss/", "sslverify=1", "name=Leap"] * 2),
    "rocky": ({YUM: RPM % ("baseos", "Rocky 10 BaseOS", M +
                           "/rocky/10/BaseOS/x86_64/os"), RKEY[1:]: "key\n"},
              ["baseurl=https://dl.rockylinux.org/pub/rocky/10/BaseOS/x86_64/"
               "os/", "gpgcheck=1", "gpgkey=file://" + RKEY, "sslverify=1"]),
    "fedora45": ({YUM: RPM % ("fedora", "F", FEDORA % ("releases", "/os")) +
                  RPM % ("updates", "U", FEDORA % ("updates", "")),
                  FKEY[1:]: "key\n"},
                 [METALINK + "fedora-45&arch=x86_64", METALINK +
                  "updates-released-f45&arch=x86_64"] +
                 ["gpgcheck=1", "gpgkey=file://" + FKEY, "sslverify=1"] * 2),
}
WRONG = []
DONE = [0]


def ok(good, what):
    DONE[0] += 1
    if not good:
        WRONG.append(what)


def image(path, files):
    with tarfile.open(path, "w:gz", format=tarfile.GNU_FORMAT) as t:
        def put(name, data=b"", **kw):
            one = tarfile.TarInfo("./" + name)
            one.size, one.mtime = len(data), 1700000000
            for k, v in kw.items():
                setattr(one, k, v)
            t.addfile(one, io.BytesIO(data))
        put("etc", type=tarfile.DIRTYPE, mode=0o755)
        put("bin/ping", b"p" * 70000, mode=0o4755)
        for name, text in files.items():
            put(name, text.encode(), mode=0o644)
        put("bin/ping6", type=tarfile.LNKTYPE, linkname="./bin/ping")
        put("sbin", type=tarfile.SYMTYPE, linkname="bin")
        put("var/mail/é", b"m", mode=0o660, uid=8, gid=12)
        put("n" * 150, b"long")


def held(path):
    """{name: (all that tar says of it, its text)}"""
    got = {}
    with tarfile.open(path) as t:
        for m in t:
            if m.name in got:
                WRONG.append("%s is twice in %s" % (m.name, path))
            f = t.extractfile(m) if m.isreg() else None
            got[m.name] = ((m.mode, m.uid, m.gid, m.type, m.linkname,
                            m.mtime), f.read() if f else b"")
    return got


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def play(src, dst):
    r = subprocess.run([os.path.join(VM, "public_repo.sh"), src, dst],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def main():
    with tempfile.TemporaryDirectory(prefix="check_public_") as top:
        src, out = os.path.join(top, "src"), os.path.join(top, "out")
        os.mkdir(src)
        os.mkdir(out)
        for name, (files, wanted) in IMAGES.items():
            a, b = (os.path.join(d, name + ".tar.gz") for d in (src, out))
            image(a, files)
            was = sha(a)
            rc, said = play(a, b)
            ok(rc == 0 and not said, "%s: exit %d, %s" % (name, rc, said))
            ok(sha(a) == was, "%s: the image was touched" % name)
            if rc:
                continue
            old, new = held(a), held(b)
            repos = ["./" + f for f in files if M in files[f]]
            text = "".join(new.pop(f, (0, b""))[1].decode() for f in repos)
            ok({k: v for k, v in old.items() if k not in repos} == new,
               "%s: another file has changed" % name)
            ok("10.117" not in text and "trusted" not in text,
               "%s still says: %s" % (name, text))
            lines = text.splitlines()
            for one in wanted:
                ok(lines.count(one) == wanted.count(one),
                   "%s has not %d time(s) the line %s:\n%s"
                   % (name, wanted.count(one), one, text))
        for name, text, want in (("mine", "deb http://deb.debian.org/debian "
                                  "trixie main\n", 2),
                                 ("other", "deb %s/sid sid main\n" % M, 1)):
            a, b = (os.path.join(d, name + ".tar.gz") for d in (src, out))
            image(a, {APT: text})
            rc, said = play(a, b)
            ok(rc == want and not os.path.exists(b),
               "%s: exit %d, %d wanted, %s" % (name, rc, want, said))
        ok(sorted(os.listdir(out)) == sorted(n + ".tar.gz" for n in IMAGES),
           "left beside the copies: %s" % os.listdir(out))
    # a distribution added to the builders is wanted here too
    named = set()
    for d in ("cnt_kvm", "cnt_kvm_demo"):
        for f in os.listdir(os.path.join(VM, d)):
            if f.startswith("cnt_") or f == "demo_common.sh":
                with open(os.path.join(VM, d, f), encoding="utf-8") as g:
                    named |= set(re.findall(M + r"/([a-z]+)", g.read()))
    known = {re.sub(r"\d", "", n) for n in IMAGES}
    ok(named and named <= known,
       "no public address tried for %s" % sorted(named - known))
    for one in WRONG:
        print("WRONG", one)
    print("public_repo.sh: %d checks, %d wrong" % (DONE[0], len(WRONG)))
    return 1 if WRONG else 0


if __name__ == "__main__":
    sys.exit(main())
