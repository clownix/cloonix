#!/usr/bin/env python3
"""check_install - install_cloonfs on a machine that lives: a first
installation; one over it, the config of the user kept with its passwords and
his nets, those of the new version added, also when one was cut in its middle
before; one over a config never changed, that is replaced; one refused while a
net runs, nothing touched, as the packages refuse it; what a user put under the
name of a demo put aside. A bundle of a few small files, its own mounts and
processes: nothing of this machine is written. Needs root or a sudo with no
password."""
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, "..", "build_tools")
FS = "/usr/libexec/cloonix/cloonfs"
CFG = FS + "/etc/cloonix.cfg"
KEPT = "/usr/share/cloonix/cloonix.cfg"
DEMOS = "/usr/share/cloonix/demos"
NET = "CLOONIX_NET: %s {\n  cloonix_port 4%d\n  cloonix_passwd %s\n}\n\n"
# as the true one: one that is there stays
CERT = """#!/bin/sh
[ -s $1/cloonix_cert.pem ] && exit 0
mkdir -p $1; cd $1
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 400 \\
  -subj /CN=check -keyout cloonix_key.pem -out cloonix_cert.pem 2>/dev/null || {
  echo key > cloonix_key.pem; echo cert > cloonix_cert.pem; }
"""
WRONG, DONE = [], [0]


def good(what, ok, seen=""):
    DONE[0] += 1
    if not ok:
        WRONG.append(what)
        print("check_install: %s: NOT SO, %s" % (what, str(seen)[-600:]))


def config(version, *nets):
    return 'CONFIG = r"""\nCLOONIX_VERSION=%s\n\n%s"""\n' % (version, "".join(
        NET % (n, 5211 + i, "clown") for i, n in enumerate(nets)))


def bundle(top, version, nets, demos):
    """that version, its programs all scripts of nothing: a new directory"""
    at = os.path.join(top, "bundle%s" % version)
    files = {"cloonfs/etc/cloonix.cfg": config(version, *nets),
             "cloonfs/bin/cloonix": "#!/bin/sh\necho %s\n" % version,
             "cloonfs/bin/cloonix-suid-power": "#!/bin/sh\n",
             "cloonfs/bin/only_%s" % version: "#!/bin/sh\n",
             "cloonfs/bin/cloonix_client.py": "VERSION = %s\n" % version,
             "cloonfs/bin/make_cloonix_cert": CERT,
             "insider_agents/agent": "agent\n"}
    files.update({"cloonfs/share/cloonix/demos/" + d: "demo %s\n" % version
                  for d in demos})
    for name, text in files.items():
        path = os.path.join(at, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, 0o755)
    shutil.copy(shutil.which("sleep"), at + "/cloonfs/bin/cloonix-main-server")
    shutil.copy(os.path.join(TOOLS, "install_cloonfs"), at)
    return at


def install(at):
    r = subprocess.run(["bash", at + "/install_cloonfs"], text=True,
                       capture_output=True, stdin=subprocess.DEVNULL,
                       timeout=60)
    return r.returncode, r.stdout + r.stderr


def text(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError as err:
        return str(err)


def mode(path):
    return stat.S_IMODE(os.lstat(path).st_mode)


def inside(top):
    for d in "/usr", "/var/lib":
        up = [os.path.join(top, d[1:].replace("/", "_") + s)
              for s in ("_up", "_work")]
        for p in up:
            os.mkdir(p)
        subprocess.run(["mount", "-t", "overlay", "overlay", "-o",
                        "lowerdir=%s,upperdir=%s,workdir=%s" % (d, *up), d],
                       check=True)
    for path in "/usr/libexec/cloonix", "/usr/share/cloonix":
        shutil.rmtree(path, ignore_errors=True)
    # its images are too many to be hidden one by one
    if os.path.isdir("/var/lib/cloonix"):
        subprocess.run(["mount", "-t", "tmpfs", "tmpfs", "/var/lib/cloonix"],
                       check=True)
    one = bundle(top, 1, ("nemo", "mito"), ("a/demo.py", "old/demo.py"))
    two = bundle(top, 2, ("nemo", "mito", "fido"), ("a/demo.py", "b/demo.py"))

    rc, said = install(one)
    good("a first installation", rc == 0, said)
    good("the command", os.path.realpath("/usr/bin/cloonix") ==
         FS + "/bin/cloonix", said)
    suid = [n for n in os.listdir(FS + "/bin")
            if mode(os.path.join(FS, "bin", n)) & 0o7000]
    good("one setuid program", suid == ["cloonix-suid-power"], suid)
    got = ["%o" % mode(p) for p in ("/var/lib/cloonix", DEMOS, CFG,
                                    "/var/lib/cloonix/bulk")]
    good("the modes", got == ["1777", "1777", "644", "777"], got)
    good("the shipped passwords told", "the ones shipped in the tarball" in
         said, said)
    cert = text("/usr/share/cloonix/cert/cloonix_cert.pem")
    good("a certificate", "cert" in cert.lower(), cert)

    # the user changes a password, adds a net, leaves things under two demos
    with open(CFG, "w") as f:
        f.write(config(1, "nemo", "mito", "mine").replace("clown", "secret", 1))
    os.unlink(DEMOS + "/a/demo.py")
    os.rmdir(DEMOS + "/a")
    os.symlink(top, DEMOS + "/a")
    with open(DEMOS + "/of_the_user", "w") as f:
        f.write("his\n")

    # a net runs
    vm = subprocess.Popen([FS + "/bin/cloonix-main-server", "60"])
    time.sleep(0.2)
    before = text(CFG)
    rc, said = install(two)
    good("an installation under a net that runs",
         rc == 1 and "\ncloonix stop 60\n" in said and
         os.path.exists(FS + "/bin/only_1") and text(CFG) == before,
         (rc, said))
    pre = ["sh", os.path.join(TOOLS, "packages", "pre.sh")]
    r = subprocess.run(pre, capture_output=True, text=True)
    good("a package under a net that runs",
         r.returncode == 1 and "\ncloonix stop 60\n" in r.stdout, r)
    vm.kill()
    vm.wait()
    r = subprocess.run(pre, capture_output=True, text=True)
    good("a package, no net runs", (r.returncode, r.stdout) == (0, ""), r)

    # cut in its middle, as by a full disk: the next one keeps his config
    os.rename(two + "/insider_agents", two + "/away")
    rc, said = install(two)
    good("an installation that cannot end", rc == 1 and
         "cloonix is not installed" in said, (rc, said))
    os.rename(two + "/away", two + "/insider_agents")
    rc, said = install(two)
    good("an installation over the first", rc == 0, said)
    now = text(CFG)
    nets = [ln.split()[1] for ln in now.splitlines() if ln[:12] ==
            "CLOONIX_NET:"]
    good("the nets of the user first, then the new one",
         nets == ["nemo", "mito", "mine", "fido"], now)
    good("his password", now.count("cloonix_passwd secret") == 1, now)
    good("the version", now.count("CLOONIX_VERSION=2\n") == 1 and
         "VERSION=1" not in now and now.endswith('"""\n'), now)
    good("said so", "it is kept" in said and "added to it: fido" in said, said)
    good("the config shipped beside", text(KEPT + ".shipped") ==
         config(2, "nemo", "mito", "fido"), text(KEPT + ".shipped"))
    good("the programs of before gone", not os.path.exists(FS + "/bin/only_1")
         and os.path.exists(FS + "/bin/only_2"), os.listdir(FS + "/bin"))
    good("the certificate that his browser accepted kept", cert ==
         text("/usr/share/cloonix/cert/cloonix_cert.pem"), said)
    good("the demos", (text(DEMOS + "/a/demo.py"), text(DEMOS + "/b/demo.py"),
                       text(DEMOS + "/of_the_user"),
                       os.path.exists(DEMOS + "/old/demo.py")) ==
         ("demo 2\n", "demo 2\n", "his\n", False), os.listdir(DEMOS))
    good("his link put aside, not written through",
         not os.path.islink(DEMOS + "/a") and "was of a user" in said and
         not os.path.exists(top + "/demo.py"), said)

    # a config that nobody changed is that of the version
    os.unlink(KEPT + ".shipped")
    shutil.copy(two + "/cloonfs/etc/cloonix.cfg", KEPT + ".shipped")
    shutil.copy(two + "/cloonfs/etc/cloonix.cfg", CFG)
    rc, said = install(bundle(top, 3, ("nemo", "zero"), ()))
    good("a config never changed is replaced", rc == 0 and text(CFG) ==
         config(3, "nemo", "zero") and "kept" not in said.split("cert")[0],
         (said, text(CFG)))


def main():
    if sys.argv[1:2] == ["inside"]:
        inside(sys.argv[2])
        print("check_install: %d point(s), %d wrong" % (DONE[0], len(WRONG)))
        return 1 if WRONG else 0
    root = [] if os.getuid() == 0 else ["sudo", "-n"]
    if root and (not shutil.which("sudo") or
                 subprocess.run(root + ["true"], capture_output=True)
                 .returncode):
        print("(no sudo: install_cloonfs is not played)")
        return 0
    # a disk of its own: an overlay does not lie on another
    top = tempfile.mkdtemp(prefix="check_install_")
    try:
        r = subprocess.run(root + ["unshare", "-m", "-p", "-f", "--mount-proc",
                                   "sh", "-c", 'mount -t tmpfs tmpfs "$1" && '
                                   'exec "$2" -B "$3" inside "$1"', "sh", top,
                                   sys.executable, os.path.abspath(__file__)])
    finally:
        os.rmdir(top)
    return r.returncode


if __name__ == "__main__":
    sys.exit(main())
