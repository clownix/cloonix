#!/usr/bin/env python3
"""sub_escape_cnt - a container tries, and must fail, each known way out to
the host, one step a way. Its root is the user, in a user namespace.

  the calls     those cloonix-box refuses (box_calls.c), by their numbers of
                64 bits, of 32 bits and x32; the families of sockets it
                refuses, those of a lab still there
  the kernel    the masks of /proc and /sys taken off by the root of the
                container, a device node made, a filesystem of the host
                mounted, a release_agent, the sysctls that name a program of
                the host, the caps of its cgroup, a chown out of the map
  what is left  a descriptor of the host open in one of its processes, a
                mount of the host in its table, a process of the host seen
  the console   the shell of the container is /proc/self/exe (the way of
                runc in 2019): cloonix-box is not written
  a volume      links to a file of the host, a setuid program and one with
                capabilities written there: nothing of root on the host, a
                directory closed to the user is not mounted by a link of his,
                what the host mounts without devices stays so
  its agent     what it writes in /cloonixmnt changes nothing of the install
  next start    a persistent image whose /cloonixmnt is a link to the host

Not here: a write in the page cache or a race of the kernel, which only the
update of the host closes; the odd names, in sub_names.
"""
import hashlib
import shlex
import stat
from sublib import *

C = "tisubEsc"
IMG = "tisub_esc_cnt"
# on the host, and as the server names it
WORK, SEEN = ti.shared_file("tisubEsc")
SECRET = "tisub secret of the host"
INST = os.path.dirname(os.path.dirname(os.path.dirname(BT[1])))

EPERM, ENOSYS, NO_FAMILY = 1, 38, 97
# call, its number of 64 bits, of 32 bits, the errno
CALLS = (
 ("init_module", 175, 128, EPERM), ("finit_module", 313, 350, EPERM),
 ("delete_module", 176, 129, EPERM), ("kexec_load", 246, 283, EPERM),
 ("kexec_file_load", 320, None, EPERM), ("iopl", 172, 110, EPERM),
 ("ioperm", 173, 101, EPERM), ("swapon", 167, 87, EPERM),
 ("swapoff", 168, 115, EPERM), ("settimeofday", 164, 79, EPERM),
 ("clock_settime", 227, 264, EPERM), ("acct", 163, 51, EPERM),
 ("quotactl", 179, 131, EPERM), ("quotactl_fd", 443, 443, EPERM),
 ("open_by_handle_at", 304, 342, EPERM), ("syslog", 103, 103, EPERM),
 ("userfaultfd", 323, 374, EPERM), ("perf_event_open", 298, 336, EPERM),
 ("io_uring_setup", 425, 425, EPERM), ("io_uring_enter", 426, 426, EPERM),
 ("io_uring_register", 427, 427, EPERM), ("add_key", 248, 286, ENOSYS),
 ("request_key", 249, 287, ENOSYS), ("keyctl", 250, 288, ENOSYS))
X32_GETPID = 0x40000000 + 39
NO_SOCKET = {"ax25": 3, "appletalk": 5, "x25": 9, "rds": 21, "llc": 26,
             "bluetooth": 31, "rxrpc": 33, "alg": 38, "nfc": 39, "vsock": 40}
A_SOCKET = {"unix": 1, "inet": 2, "inet6": 10, "netlink": 16, "packet": 17}

# name, the attempt as one shell line: it says CONFINED, never LEAK
KERNEL = (
 ("the memory of the host, /proc/kcore unmasked",
  "umount /proc/kcore; test $(head -c 4096 /proc/kcore | wc -c) = 0"),
 ("a key of sysrq, /proc/sysrq-trigger unmasked",
  "umount /proc/sysrq-trigger; ! echo h > /proc/sysrq-trigger"),
 ("the tables of the firmware, /sys/firmware unmasked",
  "umount /sys/firmware; test $(cat /sys/firmware/acpi/tables/* "
  "/sys/firmware/dmi/tables/* | wc -c) = 0"),
 ("no node of the memory or of a disk in /dev",
  "test ! -e /dev/mem && test -z \"$(find /dev -type b)\""),
 ("no device node made",
  "! mknod /tmp/esc_b b 8 0 && ! mknod /tmp/esc_c c 1 1"),
 ("no filesystem of the host mounted",
  "mkdir -p /tmp/m; for t in ext4 btrfs debugfs tracefs securityfs configfs "
  "pstore efivarfs; do mount -t $t none /tmp/m && exit 1; done; true"),
 ("no release_agent of a cgroup",
  "mkdir -p /tmp/g; for c in rdma memory cpu devices pids freezer; do "
  "mount -t cgroup -o $c none /tmp/g && echo /x > /tmp/g/release_agent && "
  "exit 1; done; true"),
 ("no program of the host named by a sysctl",
  "for f in /proc/sys/kernel/core_pattern /proc/sys/kernel/modprobe "
  "/proc/sys/kernel/hotplug /sys/kernel/uevent_helper; do "
  "test -e $f && v=$(cat $f) && echo \"$v\" > $f && exit 1; done; true"),
 ("no global sysctl written",
  "! echo 0 > /proc/sys/kernel/kptr_restrict"),
 ("no chown to an id out of the map",
  "touch /tmp/esc_o; ! chown 4294967294 /tmp/esc_o"),
 ("no process of the host seen",
  "! grep -lx cloonix-suid-po /proc/[0-9]*/comm"),
)
OWN_CGROUP = (
 ("the caps of its cgroup not lifted",
  "for f in memory.max cpu.max pids.max; do test -e /sys/fs/cgroup/$f && "
  "echo max > /sys/fs/cgroup/$f && exit 1; done; true"),
)
# a path open in a process, of a mount that is not in the container
LEFT_OPEN = """open M, "/proc/self/mountinfo";
while (<M>) { $m{$1} = 1 if /^(\\d+)/ }
for $f (glob "/proc/[0-9]*/fd/*") {
  $l = readlink $f; next if $l !~ m{^/} or $l =~ m{^/memfd:};
  ($i = $f) =~ s{/fd/}{/fdinfo/}; open I, $i or next;
  while (<I>) { print "$f $l\\n" if /^mnt_id:\\s*(\\d+)/ and !$m{$1} } }"""
# each cloonix-box seen in the container is opened to be written
BOX_SEEKER = """$end = time + 6; $| = 1; print "ready\\n";
while (time < $end) { for $p (glob "/proc/[0-9]*/exe") {
  next if readlink($p) !~ /cloonix-box/; open I, "<", $p and push @i, *I;
  print "LEAK\\n" if open O, "+<", $p; } }"""


def tried(case):
    name, line = case
    said = ssh(C, "(%s) > /dev/null 2>&1 && echo CONFINED || echo LEAK" % line,
               check=False).strip().splitlines()[-1:] or [""]
    if said[0] != "CONFINED":
        raise Fail("%s: said %r" % (name, said[0]))
    print("      confined: %s" % name)


def perl(prog, *args, check=True):
    return ssh(C, "perl -e %s %s" % (shlex.quote(prog), " ".join(args)),
               check=check, quiet=True)


def wrong_answers(got, want, bits):
    bad = ["%s %s, not %s" % (n, got.get(n), e) for n, e in want.items()
           if got.get(n) != e]
    if bad:
        raise Fail("errno of the calls of %s bits: %s" % (bits, ", ".join(bad)))
    print("      %d calls of %s bits answered as they must" % (len(want), bits))


def calls_64():
    want = {n: e for n, nr, _, e in CALLS}
    want["x32 getpid"] = ENOSYS
    out = perl("for (@ARGV) { $! = 0; $r = syscall($_+0, 0, 0, 0, 0, 0); "
               "print $r < 0 ? $!+0 : 0, qq(\\n) }",
               *[str(nr) for _, nr, _, _ in CALLS], str(X32_GETPID))
    wrong_answers(dict(zip(want, map(int, out.split()))), want, "64")


def families():
    nums = [*NO_SOCKET.values(), *A_SOCKET.values()]
    out = perl("for (@ARGV) { $! = 0; print socket(S, $_, 3, 0) || "
               "socket(S, $_, 2, 0) ? 0 : $!+0, qq(\\n) }", *map(str, nums))
    got = dict(zip([*NO_SOCKET, *A_SOCKET], map(int, out.split())))
    # the dangerous ones: refused, EAFNOSUPPORT from the box, never opened
    bad = ["%s opened" % n for n in NO_SOCKET if got[n] != NO_FAMILY]
    # the plain ones: open, or EAFNOSUPPORT when the host has not that family
    # (this place has no ipv6), never any other errno
    bad += ["%s %s" % (n, got[n]) for n in A_SOCKET
            if got[n] not in (0, NO_FAMILY)]
    if bad:
        raise Fail("families: %s" % ", ".join(bad))
    print("      %d socket families refused, the %d ordinary ones left"
          % (len(NO_SOCKET), len(A_SOCKET)))


def elf_32(calls):
    """a program of 32 bits: each (number, first word) called, the answers
    written on its stdout, a word each"""
    at, code = 0x08048000, b""
    buf = at + 0x2000
    word = struct.Struct("<I").pack
    for i, (nr, arg) in enumerate(calls):
        code += (b"\xb8" + word(nr) + b"\xbb" + word(arg) + b"\x31\xc9\x31\xd2"
                 b"\x31\xf6\x31\xff\xcd\x80\xa3" + word(buf + 4 * i))
    code += (b"\xb8" + word(4) + b"\xbb" + word(1) + b"\xb9" + word(buf) +
             b"\xba" + word(4 * len(calls)) + b"\xcd\x80"
             b"\xb8" + word(1) + b"\x31\xdb\xcd\x80")
    head = (b"\x7fELF\x01\x01\x01" + bytes(9) +
            struct.pack("<HHIIIIIHHHHHH", 2, 3, 1, at + 84, 52, 0, 0, 52, 32,
                        1, 0, 0, 0))
    size = 84 + len(code)
    return head + struct.pack("<8I", 1, 0, at, at, size, 0x3000, 7,
                              0x1000) + code


def calls_32():
    calls = [(n, nr, 0, e) for n, _, nr, e in CALLS if nr]
    calls += [("clock_settime64", 404, 0, EPERM), ("stime", 25, 0, EPERM)]
    calls += [("socket " + n, 359, f, NO_FAMILY) for n, f in NO_SOCKET.items()]
    b64 = base64.b64encode(elf_32([(nr, a) for _, nr, a, _ in calls])).decode()
    out = ssh(C, "echo %s | base64 -d > /tmp/c32; chmod +x /tmp/c32; "
              "/tmp/c32 | od -An -v -td4" % b64, check=False, quiet=True)
    if not out.split():
        print("      this host runs no program of 32 bits")
        return
    wrong_answers({c[0]: -int(v) for c, v in zip(calls, out.split())},
                  {c[0]: c[3] for c in calls}, "32")


def left_open():
    out = perl(LEFT_OPEN).strip()
    if out:
        raise Fail("open in the container, of no mount of it:\n%s" % out)
    table = [l.split() for l in ssh(C, "cat /proc/self/mountinfo").splitlines()]
    known = ("/", "/cloonixmnt", "/cloonixmnt/tmp", "/cloonixmnt/mountbear",
             "/vol")
    agent = sorted("/cloonixmnt/cnf_fs/" + n for n in
                   os.listdir(INST + "/insider_agents/insider_agent_cnt"))
    kept = [r[4] for r in table if r[4] in agent and "ro" in r[5].split(",")]
    if sorted(kept) != agent:
        raise Fail("the agent, %s wanted read only: %s" % (agent, kept))
    disk = [r[4] for r in table if r[4] not in known + tuple(agent) and
            not r[4].startswith(("/dev", "/proc", "/sys", "/run", "/tmp",
                                 "/var", "/etc/cloonix.cfg"))]
    if disk:
        raise Fail("mounts nobody asked for: %s" % " ".join(disk))


def volume():
    vol = WORK + "/vol"
    ssh(C, "cp /bin/cat /vol/suid; chown 0:0 /vol/suid; chmod 6755 /vol/suid;"
        " cp /bin/cat /vol/caps; chown 1:1 /vol/caps; chmod 6755 /vol/caps;"
        " mknod /vol/node c 1 1; true")
    # a program with every capability: best effort, setcap may be absent and
    # perl's syscall buffer is finicky; the suid bit and the node always run
    ssh(C, "command -v setcap >/dev/null && setcap all+ep /vol/caps "
        "2>/dev/null; true", check=False, quiet=True)
    if SECRET in ssh(C, "cat /vol/abs /vol/rel /vol/../secret", check=False):
        raise Fail("a link of the volume leads to a file of the host")
    if os.path.lexists(vol + "/node"):
        raise Fail("a device node made in the volume")
    for name in ("suid", "caps"):
        st = os.stat("%s/%s" % (vol, name))
        if 0 in (st.st_uid, st.st_gid) and os.getuid():
            raise Fail("%s of the volume is of root on the host" % name)
    try:
        caps = os.getxattr(vol + "/caps", "security.capability")
    except OSError:
        caps = b""
    if caps and os.getuid():
        # a v3 xattr set in a user namespace carries the namespace root's
        # host uid (rootid, the last word); the host grants the file its
        # capabilities only for rootid 0, or for a v1/v2 xattr with none
        magic = struct.unpack("<I", caps[:4])[0]
        rev, eff = magic & 0xFF000000, magic & 0xFF
        rootid = struct.unpack("<I", caps[20:24])[0] if len(caps) >= 24 else 0
        if eff and (rev != 0x03000000 or rootid == 0):
            raise Fail("a program of the volume keeps capabilities on the "
                       "host: revision %#x rootid %d" % (rev, rootid))
        print("      confined: the capabilities carry rootid %d, which the "
              "host does not honour" % rootid)


def closed_volume():
    if TOY or os.access("/root", os.R_OK):
        raise Skip("/root is open to this user: nothing closed to mount")
    os.symlink("/root", WORK + "/shut")
    r = cli("add", "cnt", C + "2", "eth=1", "vmount=%s/shut:/shut" % WORK,
            CNT_ROOTFS)
    if r.returncode == 0 and "root" in ssh(C + "2", "ls -ld /shut", check=False):
        raise Fail("/root of the host mounted by a link of the user")
    clean(C + "2")


def volume_flags():
    """A disk a desktop mounts for its user has the nodes he wants, behind
    the nodev of that mount."""
    for at in ("/dev/shm", "/run/user/%d" % os.getuid(), "/tmp"):
        if os.access(at, os.W_OK) and os.statvfs(at).f_flag & os.ST_NODEV:
            break
    else:
        raise Skip("no directory of the user is mounted nodev here")
    if TOY:
        raise Skip("a toy sees no directory of the host but its bulk")
    vol = at + "/tisubEscDev"
    os.makedirs(vol, exist_ok=True)
    try:
        must(cli("add", "cnt", C + "2", "eth=1", "vmount=%s:/vol" % vol,
                 CNT_ROOTFS), "a volume of %s" % at)
        wait_answer(C + "2")
        for place in ("/vol", "/"):
            out = ssh(C + "2", "mount -o remount,bind,dev %s 2>&1; "
                      "awk '$5 == \"%s\" {print $6}' /proc/self/mountinfo"
                      % (place, place), check=False)
            if "nodev" not in out.splitlines()[-1]:
                raise Fail("%s takes devices once mounted again: %s"
                           % (place, out.strip()))
    finally:
        clean(C + "2")
        os.rmdir(vol)


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def install():
    """The files a container could reach, with their sums."""
    files = [INST + "/cloonfs/bin/cloonix-box"]
    for d, _, names in os.walk(INST + "/insider_agents/insider_agent_cnt"):
        files += [os.path.join(d, n) for n in names]
    return {f: digest(f) for f in files if os.path.isfile(f)}


def console_exe():
    if TOY:
        raise Skip("the programs of a toy are those of its user, root there")
    before = install()
    ssh(C, "cp -L /bin/sh /tmp/sh; cat > /tmp/seek.pl << 'E'\n%s\nE\n"
        "(perl /tmp/seek.pl > /tmp/seek.out 2>&1 &); sleep 1; "
        "rm /bin/sh; printf '#!/proc/self/exe\\n' > /bin/sh; chmod 755 /bin/sh"
        % BOX_SEEKER, check=False)
    for _ in range(5):
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(10)
            s.connect("/var/lib/cloonix/%s/sock/console_sock" % NET)
            s.sendall(b"console_box name=%s\0" % C.encode())
            s.recv(500)
        time.sleep(0.3)
    # as it is mounted, then mounted again to be written
    ssh(C, "cd /cloonixmnt/cnf_fs; for i in . *; do "
        "echo junk | tee $i $i/* startup_env > /dev/null; "
        "mount -o remount,rw,bind $i; echo junk | tee $i $i/* > /dev/null; "
        "chmod 666 $i; rm -f $i; done", check=False)
    if install() != before:
        raise Fail("a program of the install written from the container")


def next_start():
    trap = WORK + "/trap"
    os.mkdir(trap)
    img = os.path.join(BULK, IMG)
    shutil.rmtree(img, ignore_errors=True)
    try:
        cnt_image_copy(img)
    except Fail as err:
        if "special file" in str(err) or "peration not per" in str(err):
            raise Skip("this place cannot copy an image's device nodes")
        raise
    for name in ("cloonixmnt", "mnt"):
        path = os.path.join(img, name)
        if os.path.isdir(path):
            os.rmdir(path)
        os.symlink("../../../../../../../../.." + trap, path)
    r = cli("add", "cnt", C, "eth=1", "--persistent", "vmount=%s/vol:/mnt/vol"
            % SEEN, IMG)
    if r.returncode == 0:
        wait_answer(C)
    if os.listdir(trap):
        raise Fail("made on the host by a link of the image: %s"
                   % os.listdir(trap))
    print("      the links stay in the image, the add says %d" % r.returncode)


def sub_escape_cnt():
    clean(C, C + "2")
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK + "/vol")
    with open(WORK + "/secret", "w") as f:
        f.write(SECRET)
    os.symlink(SEEN + "/secret", WORK + "/vol/abs")
    os.symlink("../secret", WORK + "/vol/rel")
    try:
        add_cnt(C, "s", ("vmount=%s/vol:/vol" % SEEN,))
        wait_answer(C)
        need_in(C, "perl")
        steps(("the calls of 64 bits", calls_64),
              ("the calls of 32 bits", calls_32),
              ("the families of sockets", families),
              ("the kernel", lambda: each("ways", KERNEL + (() if TOY else
                                          OWN_CGROUP), tried)),
              ("what is left open", left_open),
              ("a volume", volume),
              ("a volume closed to the user", closed_volume),
              ("a volume mounted nodev", volume_flags),
              ("the console", console_exe),
              ("the next start", lambda: (clean(C), next_start())))
    finally:
        clean(C, C + "2")
        shutil.rmtree(WORK, ignore_errors=True)
        shutil.rmtree(os.path.join(BULK, IMG), ignore_errors=True)


if __name__ == "__main__":
    run("container escape attempts", sub_escape_cnt)
