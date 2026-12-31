#!/usr/bin/env python3
"""sub_disk_full - no room left where cloonix works, /var/lib/cloonix, and its
programs taken away.

  image     an image larger than the room: the add refused, "No space left on
            device", nothing of it left, the machines that run go on
  save      a container saved there: the same
  full      not one byte: a container, a nat, a lan, an address by dhcp and
            their del work, a net stopped and started too
  readonly  the start refused, "Read-only file system"; the disk back, the net
            starts
  erased    /usr/libexec/cloonix taken away while the net runs, as an uninstall
            or an rm: said, the net ends by itself, no process, no mount, no
            namespace of it is left; the programs back, it starts

A third net of this machine, in mounts of its own where /var/lib/cloonix is a
disk of 60 MB in memory, /usr/libexec/cloonix a copy: those of the host are not
touched. Its daemons log in a socket of the test, as sub_daemon_lost. Skipped
in a toy and without sudo.
"""
import io
import pwd
import tarfile
import tempfile

from sublib import *
import sub_daemon_lost as lost
from sub_net_stop import cloonix, free_net

ROOM, HOME = "/var/lib/cloonix", "/usr/libexec/cloonix"
A, B, N, L = "tisubDfA", "tisubDfB", "tisubDfn", "tisubDfl"
BIG, MB = "tisub_big", 1 << 20
FULL = os.path.join(ROOM, "tisub_fill")


def as_root(uid, *argv):
    """in mounts of its own: the small disk, the image in it, then this file
    again as the user"""
    def mount(*args):
        subprocess.run(["mount"] + list(args), check=True)
    keep = tempfile.mkdtemp(prefix="tisub_df_")
    who = pwd.getpwuid(int(uid))
    mount("--make-rprivate", "/")
    try:
        # with the mounts in it: the image of a test machine is one
        mount("--rbind", BULK, keep)
        mount("-t", "tmpfs", "-o", "size=60M,mode=1777", "none", ROOM)
        os.makedirs(BULK)
        for name in (CNT_ROOTFS, CNT_ROOTFS + "_targz",
                     CNT_ROOTFS + ".tar.gz"):
            src, dst = os.path.join(keep, name), os.path.join(BULK, name)
            if os.path.isdir(src):
                os.mkdir(dst)
            elif os.path.isfile(src):
                open(dst, "w").close()
            else:
                continue
            mount("--bind", src, dst)
        os.chown(BULK, who.pw_uid, who.pw_gid)
        copy = os.path.join(ROOM, "copy")
        os.mkdir(copy)
        mount("-t", "tmpfs", "-o", "mode=755", "none", copy)
        subprocess.run(["cp", "-a", HOME + "/.", copy], check=True)
        mount("--move", copy, HOME)
        os.rmdir(copy)
    finally:
        subprocess.run(["umount", "-R", keep])
        os.rmdir(keep)
    mount("--make-rshared", "/")
    os.initgroups(who.pw_name, who.pw_gid)
    os.setgid(who.pw_gid)
    os.setuid(who.pw_uid)
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
    os.execv(sys.executable, [sys.executable, "-B", __file__] + list(argv) +
             ["inside"])


def used():
    s = os.statvfs(ROOM)
    return (s.f_blocks - s.f_bfree) * s.f_frsize


def refused(rc, what, *line):
    """the line refused for want of room, the disk as before it"""
    before = used()
    r = cli(*line)
    if r.returncode != rc or "No space left on device" not in r.stderr:
        raise Fail("%s: exit %d, %s" % (what, r.returncode, r.stderr))
    if not until(lambda: used() < before + MB, 10):
        raise Fail("%s refused: %d MB left on the disk: %s" % (
            what, (used() - before) // MB, os.listdir(BULK)))
    if ssh(A, "echo here").strip() != "here":
        raise Fail("%s refused: %s is lost" % (what, A))


def t_image():
    path = os.path.join(BULK, BIG + ".tar.gz")
    with tarfile.open(path, "w:gz") as tar:
        for name in ("etc", "usr", "usr/bin"):
            info = tarfile.TarInfo(name)
            info.type, info.mode = tarfile.DIRTYPE, 0o755
            tar.addfile(info)
        info = tarfile.TarInfo("usr/bin/big")
        info.size = 80 * MB
        tar.addfile(info, io.BytesIO(bytes(info.size)))
    try:
        refused(1, "an image larger than the room", "add", "cnt", B, "eth=1",
                BIG)
        if in_topo(B):
            raise Fail("%s refused is in the topology" % B)
    finally:
        os.unlink(path)


def t_save():
    ssh(A, "head -c %d /dev/urandom > /root/big" % (70 * MB), timeout=60)
    refused(1, "a save larger than the room", "save", A, BIG)
    ssh(A, "rm /root/big")


def fill():
    show("dd if=/dev/zero of=%s" % FULL)
    with open(FULL, "wb", buffering=0) as f:
        for size in (MB, 4096, 1):
            try:
                while True:
                    f.write(bytes(size))
            except OSError:
                pass


def lives(name):
    """a container, a nat, an address, then none of them"""
    add_cnt(name, "v")
    wait_answer(name)
    must(cli("add", "nat", N), "add nat")
    must(cli("plug", N, L), "plug nat")
    must(cli("plug", name, "eth0", L), "plug %s" % name)
    must(cli("cnf", name, "eth0", "ip=dhcp"), "cnf ip=dhcp")
    ping(name, "10.117.0.1", 2)
    delete(name)
    delete(N)


def t_full():
    fill()
    try:
        lives(B)
        cloonix("stop", NET)
        rc, out = cloonix("start", NET)
        if rc:
            raise Fail("a start on a full disk: %s" % out[-400:])
        lives(A)
    finally:
        os.unlink(FULL)


def t_readonly():
    rc, out = cloonix("stop", NET)
    left = os.path.join(ROOM, NET)
    if rc or os.path.exists(left):
        raise Fail("stop: exit %d, %s, left: %s" % (rc, out[-400:], [
            os.path.join(d, f) for d, _, fs in os.walk(left)
            for f in fs or ("",)][:20]))
    sudo("mount", "-o", "remount,ro", ROOM)
    try:
        rc, out = cloonix("start", NET)
    finally:
        sudo("mount", "-o", "remount,rw", ROOM)
    if not rc or "Read-only file system" not in out:
        raise Fail("a start on a read only disk: exit %d, %s"
                   % (rc, out[-400:]))
    rc, out = cloonix("start", NET)
    if rc:
        raise Fail("the disk back, the start: %s" % out[-400:])
    lives(B)
    add_cnt(A, "v")
    wait_answer(A)


def t_erased():
    if not os.path.ismount(HOME):
        raise Fail("%s is that of the host" % HOME)
    lost.X = NET
    del lost.SAID[:]
    sudo("mv", HOME + "/cloonfs", HOME + "/taken")
    try:
        lost.nothing_left("the programs taken away", 60)
    finally:
        sudo("mv", HOME + "/taken", HOME + "/cloonfs")
    if not any("IS GONE" in line for line in lost.SAID):
        raise Fail("the programs taken away: not said")
    rc, out = cloonix("start", NET)
    if rc:
        raise Fail("the programs back, the start: %s" % out[-400:])
    lives(B)


def inside():
    where = tempfile.mkdtemp(prefix="tisub_df_")
    lost.log_here(where)
    try:
        rc, out = cloonix("start", NET)
        if rc:
            raise Fail("cloonix start %s: %s" % (NET, out[-400:]))
        add_cnt(A, "v")
        wait_answer(A)
        steps(t_image, t_save, t_full, t_readonly, t_erased)
    finally:
        cloonix("stop", NET)
        shutil.rmtree(where, ignore_errors=True)


def sub_disk_full():
    if TOY:
        raise Skip("a toy works in its own directory")
    if not sudo_ok():
        raise Skip("no passwordless sudo for a disk of its own")
    if os.path.isfile(os.path.join(BULK, CNT_ROOTFS + ".tar.gz")):
        # its directory in bulk, that the small disk has no room to make
        erase(NET)
        add_cnt(A, "v")
        delete(A)
    net = free_net()
    keep = ["%s=%s" % (k, v) for k, v in os.environ.items()
            if k.startswith(("TESTITALL_", "CLOONIX_", "PYTHON", "LC_")) or
            k in ("PATH", "HOME", "USER", "LOGNAME", "LANG")]
    r = subprocess.run(["sudo", "-n", "env"] + keep +
                       ["unshare", "-m", sys.executable, "-B",
                        os.path.abspath(__file__), net, NET, "root",
                        str(os.getuid())], stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, timeout=400)
    print("      " + r.stdout.strip().replace("\n", "\n      "))
    if r.returncode:
        raise Fail("on a small disk: exit %d, told above" % r.returncode)


if __name__ == "__main__":
    if sys.argv[3:4] == ["root"]:
        as_root(sys.argv[4], *sys.argv[1:3])
    run("no room on the disk", inside if sys.argv[3:] == ["inside"]
        else sub_disk_full)
