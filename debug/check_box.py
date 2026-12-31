#!/usr/bin/env python3
"""check_box - cloonix-box alone, by whoever runs this, on a root made of a
few directories: it waits for its start, what it hides, a root whose links
lead outside, one more process in it, its refusals, its end. No net."""
import os
import pwd
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "cloonix", "cloonsrc", "box", "src")
WRONG = []
DONE = [0]


def good(what, ok, seen=""):
    DONE[0] += 1
    if not ok:
        WRONG.append(what)
        print("check_box: %s: NOT SO, %s" % (what, str(seen)[:300]))


def until(fn, secs=5):
    end = time.time() + secs
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.02)
    return bool(fn())


def orders(root, more=(), arg=("/bin/sleep", "60")):
    lines = ["net check", "root " + root, "host walls", "cwd /", "quiet",
             "nofile 100 200",
             "uid 0 %d 1" % os.getuid(), "gid 0 %d 1" % os.getgid(),
             "bind /usr /usr ro",
             "mount proc /proc nosuid,noexec,nodev -",
             "mount tmpfs /dev nosuid,strictatime mode=755",
             "mount devpts /dev/pts nosuid,noexec "
             "newinstance,ptmxmode=0666,mode=0620"]
    lines += list(more)
    lines += ["mask /proc/kcore", "ro /proc/sys", "env PATH=/usr/bin:/bin"]
    return "\n".join(lines + ["arg " + a for a in arg]) + "\n"


def create(box, txt):
    r = subprocess.run([box, "create", "-", "-"], input=txt, text=True,
                       capture_output=True, timeout=20)
    return r.returncode, r.stdout.strip(), r.stderr.strip()


def inside(box, pid, cmd):
    r = subprocess.run([box, "exec", pid, "/bin/sh", "-c", cmd], text=True,
                       stdin=subprocess.DEVNULL, capture_output=True,
                       timeout=20)
    return r.returncode, r.stdout.strip(), r.stderr.strip()


def alive(pid):
    try:
        with open("/proc/%s/stat" % pid) as f:
            return f.read().split(")")[-1].split()[0] not in "ZX"
    except OSError:
        return False


def make_root(top):
    root, out = os.path.join(top, "root"), os.path.join(top, "outside")
    for d in ("usr", "proc", "sys", "dev", "tmp", "etc", "work"):
        os.makedirs(os.path.join(root, d))
    os.makedirs(out)
    for d in ("bin", "sbin", "lib", "lib64"):
        if os.path.isdir("/usr/" + d):
            os.symlink("usr/" + d, os.path.join(root, d))
    # an image that aims at the host: absolute, and by the top
    os.symlink(top, os.path.join(root, "abs"))
    os.symlink("../../../../../../.." + top, os.path.join(root, "rel"))
    os.makedirs(os.path.join(root, top.lstrip("/")))
    return root, out


def subid(kind):
    """the first of the 65536 sub ids of the caller, None without them"""
    me = pwd.getpwuid(os.getuid()).pw_name
    try:
        with open("/etc/sub" + kind) as f:
            for w in (li.strip().split(":") for li in f):
                if w[0] in (me, str(os.getuid())) and int(w[2]) >= 65536:
                    return w[1]
    except OSError:
        pass
    return None


def private_root(top, box, root):
    """As the toy: many ids, and a root under a directory that its owner
    alone may cross."""
    if not (os.getuid() and subid("uid") and subid("gid")
            and shutil.which("newuidmap")):
        return
    os.chmod(top, 0o700)
    ids = ["%s 1 %s 65536" % (k, subid(k)) for k in ("uid", "gid")]
    rc, pid, err = create(box, orders(root, ids))
    good("a root that its owner alone may reach", rc == 0, err)
    if rc == 0:
        os.kill(int(pid), signal.SIGKILL)


def main():
    top = tempfile.mkdtemp(prefix="check_box_")
    box = os.path.join(top, "cloonix-box")
    pid = None
    os.chmod(top, 0o755)
    try:
        subprocess.run(["gcc", "-O2", "-Wall", "-Wextra",
                        "-Wno-format-truncation", "-o", box]
                       + [os.path.join(SRC, f) for f in
                          ("box.c", "box_calls.c", "box_cgroup.c",
                           "box_exec.c")],
                       check=True)
        root, out = make_root(top)
        gift = os.path.join(top, "gift")
        with open(gift, "w") as f:
            f.write("a gift\n")
        rc, pid, err = create(box, orders(root, (
            "bind %s /abs/outside/gift ro" % gift,
            "bind %s /rel/outside/more/gift" % gift,
            "bind %s /work/deep/gift ro" % gift,
            "mount tmpfs /run nosuid,nodev mode=755")))
        if rc and "user namespace" in err:
            print("check_box: not played, %s" % err)
            return 0
        good("a box is made", rc == 0 and pid.isdigit(), err)
        if rc:
            return 1
        with open("/proc/%s/cmdline" % pid) as f:
            good("it waits for its start", "create" in f.read())
        os.kill(int(pid), signal.SIGUSR1)

        def started():
            with open("/proc/%s/cmdline" % pid) as f:
                return f.read().startswith("/bin/sleep")
        good("its program starts by a SIGUSR1", until(started))

        def says(what, cmd, want):
            rc, said, err = inside(box, pid, cmd)
            good(what, said == want, "%r for %r %s" % (said, want, err))
        says("its hostname", "cat /proc/sys/kernel/hostname", "walls")
        says("its first process", "tr '\\0' ' ' < /proc/1/cmdline",
             "/bin/sleep 60")
        says("no descriptor of its maker", "ls /proc/1/fd | tr '\\n' ' '",
             "0 1 2")
        says("the files it may hold open, those it may ask for",
             "grep 'open files' /proc/1/limits | tr -s ' ' | cut -d' ' -f4,5;"
             " echo $(ulimit -Sn) $(ulimit -Hn)", "100 200\n100 200")
        says("its files written by their owner alone",
             "grep Umask /proc/1/status | tr -d '\\t'; umask",
             "Umask:0022\n0022")
        says("no new privilege", "grep NoNewPrivs /proc/1/status | tr -d '\\t'",
             "NoNewPrivs:1")
        says("its own processes only",
             "ls /proc | grep -c '^[0-9][0-9]*$' | sed 's/^[2-6]$/few/'",
             "few")
        says("the memory of the host hidden",
             "[ ! -e /proc/kcore ] || head -c 9 /proc/kcore", "")
        says("the kernel read only",
             "(echo 1 > /proc/sys/kernel/printk) 2>/dev/null || echo no", "no")
        says("a read only bind",
             "(echo x > /work/deep/gift) 2>/dev/null || cat /work/deep/gift",
             "a gift")
        says("the usr of the host read only",
             "touch /usr/check_box 2>/dev/null || echo no", "no")
        says("no way back to the host by the root",
             "ls -d /../../../../proc/1 && cat /../../usr/../proc/sys/kernel/"
             "hostname", "/../../../../proc/1\nwalls")
        says("the links of the image followed in it",
             "cat /abs/outside/gift /rel/outside/more/gift",
             "a gift\na gift")
        good("nothing written outside by the links", os.listdir(out) == [],
             os.listdir(out))
        with open("/proc/self/mountinfo") as f:
            good("no mount left outside", top + "/" not in f.read())
        says("the devices", "for i in null zero full random urandom tty ptmx;"
             " do [ -e /dev/$i ] || echo no $i; done; ls -d /dev/sd* "
             "/dev/nvme* 2>/dev/null; true", "")
        rc, said, err = inside(box, pid, "echo out; echo err >&2; exit 7")
        good("the exit status and the outputs of one more process",
             (rc, said, err) == (7, "out", "err"), (rc, said, err))
        rc, said, err = inside(box, pid, "kill -9 $$")
        good("a process ended by a signal", rc == 137, rc)
        os.kill(int(pid), signal.SIGKILL)
        good("its end", until(lambda: not alive(pid)))
        rc, said, err = inside(box, pid, "true")
        good("no process in a box that ended", rc == 1 and err, (rc, err))

        def refused(what, txt, word):
            rc, said, err = create(box, txt)
            good(what, rc == 1 and not said and word in err, (rc, said, err))
        refused("no root line", orders(root).replace("root ", "#"), "no root")
        refused("a root that is not there", orders(top + "/nosuch"),
                "nosuch cannot be mounted: No such file")
        refused("a source that is not there",
                orders(root, ("bind /nosuch /work/x",)), "/nosuch")
        refused("a directory bound on a file",
                orders(root, ("bind /usr /work/deep/gift",)), "/work/deep")
        refused("a type of mount that does not exist",
                orders(root, ("mount nosuchfs /tmp - -",)), "nosuchfs")
        refused("a sysctl that does not exist",
                orders(root, ("sysctl net/nosuch 1",)), "net/nosuch")
        refused("too many lines", orders(root, ("env A=1",) * 300), "lines")
        for what, last, wanted in (
                ("the pids of a box begin where asked", 20000, True),
                ("a place the kernel refuses: a box all the same", 1 << 30,
                 False)):
            rc, pid, err = create(box, orders(root, (
                "sysctl kernel/ns_last_pid %d" % last,)))
            good(what, rc == 0 and pid.isdigit(), err)
            if rc == 0:
                rc, said, err = inside(box, pid, "echo $$")
                good(what, said.isdigit() and (int(said) > last) == wanted,
                     (rc, said, err))
                os.kill(int(pid), signal.SIGKILL)
        refused("nothing", "", "not read")
        private_root(top, box, root)
        with open("/proc/self/mountinfo") as f:
            good("no mount left by the refusals", top + "/" not in f.read())
    finally:
        if pid and pid.isdigit() and alive(pid):
            os.kill(int(pid), signal.SIGKILL)
        subprocess.run(["rm", "-rf", "--one-file-system", top])
    if WRONG:
        print("check_box: %d of %d NOT RIGHT" % (len(WRONG), DONE[0]))
        return 1
    print("check_box: cloonix-box right in its %d points" % DONE[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
