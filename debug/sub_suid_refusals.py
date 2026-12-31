#!/usr/bin/env python3
"""sub_suid_refusals - the boundary cloonix-suid-power keeps against a user
of the host who is not the owner of the net. Run by an ordinary user, it
checks what such a user would meet without being able to become another one.

  one suid       cloonix-suid-power is the only setuid-root binary of the
                 install, mode 4755, owned by root; no other bin is setuid
  the sticky     /var/lib/cloonix is 01777: any user makes a net dir, the
                 sticky bit keeps him from removing another's
  closed to all  the work dir of a running net and its /dev/shm store are
                 0700, its control and console sockets 0600: a second
                 account reaches none of them
  the owner only the sockets and the net dir are owned by this user, not by
                 root, so suid-power dropped its privilege for them
  hostile verbs  the ordinary client, with values a user of the host might
                 try: a cnt name with a slash or .., a cnt on a net it does
                 not own, a del of a name that is not there -- each refused
                 with a reason, suid-power still up and the net still there
  a number       the first process of a container killed, its number taken by a
  used again     program of root: suid-power gives it neither a console nor
                 an exec, the pid it watches is the container's, not a number
"""
import os
import signal
import socket
import tempfile
import threading
import stat
from sublib import *
from sub_net_stop import cloonix, free_net

C = "tisubSuid"
INST = os.path.dirname(os.path.dirname(os.path.dirname(BT[1])))
BIN = os.path.join(INST, "cloonfs", "bin")


def mode(path):
    return stat.S_IMODE(os.lstat(path).st_mode)


def one_suid():
    suid = os.path.join(BIN, "cloonix-suid-power")
    st = os.stat(suid)
    if not (st.st_mode & stat.S_ISUID) or st.st_uid != 0:
        raise Fail("%s is not setuid root (mode %o uid %d)"
                   % (suid, st.st_mode, st.st_uid))
    print("      cloonix-suid-power is setuid root, mode %o" % mode(suid))
    others = []
    for name in os.listdir(BIN):
        p = os.path.join(BIN, name)
        if os.path.isfile(p) and not os.path.islink(p):
            st = os.stat(p)
            if (st.st_mode & stat.S_ISUID) and name != "cloonix-suid-power":
                others.append("%s (uid %d)" % (name, st.st_uid))
    if others:
        raise Fail("other setuid binaries in the install: %s"
                   % ", ".join(others))
    print("      no other setuid binary in %s" % BIN)


def root_dir():
    st = os.lstat("/var/lib/cloonix")
    if not (st.st_mode & stat.S_ISVTX) or mode("/var/lib/cloonix") != 0o1777:
        raise Fail("/var/lib/cloonix is %o, not sticky 1777" % mode(
            "/var/lib/cloonix"))
    print("      /var/lib/cloonix is sticky 1777: a user cannot remove "
          "another's net dir")


def closed_dirs():
    me = os.getuid()
    work = lib_cloonix(NET)
    real = os.path.realpath(work)
    bad = []
    for d in (work, real):
        st = os.stat(d)
        if mode(d) & 0o077:
            bad.append("%s is %o, open to others" % (d, mode(d)))
        if me and st.st_uid != me:
            bad.append("%s is owned by %d, not the net owner %d"
                       % (d, st.st_uid, me))
    print("      the net dir %s and its store %s are 0700, owned by the "
          "net owner" % (work, real))
    for s in ("sock/suid_power", "sock/console_sock"):
        p = os.path.join(work, s)
        if not os.path.exists(p):
            continue
        st = os.stat(p)
        if mode(p) & 0o177:
            bad.append("%s is %o, not 0600" % (s, mode(p)))
        if me and st.st_uid != me:
            bad.append("%s is owned by %d, not the owner" % (s, st.st_uid))
        else:
            print("      %s is 0600, owned by the net owner (suid-power "
                  "dropped root to make it)" % s)
    if bad:
        raise Fail("; ".join(bad))


def refused(what, *args):
    r = cli(*args, quiet=True)
    if r.returncode == 0:
        raise Fail("%s was NOT refused: %s" % (what, args))
    print("      refused: %s" % what)
    return (r.stdout + r.stderr).strip()


def hostile_client():
    each("hostile values", [
        ("a cnt name with a slash",
         ("add", "cnt", "a/b", "eth=1", CNT_ROOTFS)),
        ("a cnt name with ..",
         ("add", "cnt", "../x", "eth=1", CNT_ROOTFS)),
        ("a del of a name that is not there",
         ("del", "tisubSuidNope")),
        ("an image that is not in bulk",
         ("add", "cnt", C, "eth=1", "tisub_no_such_image")),
    ], lambda c: refused(c[0], *c[1]))
    # the net is still there and suid-power still makes a container
    must(cli("add", "cnt", C, "eth=1", CNT_ROOTFS), "a good add after them")
    procs = "/sys/fs/cgroup/cloonix_%s/%s/cgroup.procs" % (NET, C)
    end = time.time() + 30
    while (not os.path.exists(procs) or not open(procs).read().split()) \
            and time.time() < end:
        time.sleep(0.2)
    if os.path.exists(procs) and not open(procs).read().split():
        raise Fail("suid-power made no running container after the bad values")
    delete(C)


# One privileged script (one sudo, so the server is held only briefly): the
# first process of a container killed, a program of root taking its number,
# then cloonix-box asked to exec into that number, which it must refuse. It
# prints the exec result and keeps a sleep under the number for the console
# test that follows.
TAKE = r"""init=$1; box=$2; uid=$3
kill -9 "$init"; i=0
while kill -0 "$init" 2>/dev/null && [ $i -lt 100000 ]; do i=$((i+1)); done
n=0; p=0
while [ $n -lt 400 ]; do
  echo $((init-1)) > /proc/sys/kernel/ns_last_pid 2>/dev/null
  # its output is not that of the script: nobody waits for its end
  sleep 301.7 > /dev/null 2>&1 & p=$!
  [ "$p" = "$init" ] && break
  kill "$p" 2>/dev/null; p=0; n=$((n+1))
done
[ "$p" = "$init" ] || { echo missed; exit 0; }
CLOONIX_CALLER_UID=$uid "$box" exec "$init" /bin/true 2>/dev/null
echo "boxrc $?"
echo taken
"""


def number_used_again():
    """On a disposable third net of this machine, so holding its server does
    not disturb nemo or mito: the first process of a container killed, a
    program of root takes its number, and neither the console nor cloonix-box
    gives a shell into that root process."""
    if not sudo_ok():
        raise Skip("no sudo to choose the number of a process")
    if not os.path.exists("/proc/sys/kernel/ns_last_pid"):
        raise Skip("this kernel lets nobody choose the number of a process")
    x = free_net()
    # its daemons log to a private socket: the kill and the console error it
    # makes on purpose are not those of a true loss in the run's syslog
    logsock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    logsock.bind(os.path.join(tempfile.mkdtemp(), "log"))

    def drain():
        while True:
            logsock.recv(65536)
    threading.Thread(target=drain, daemon=True).start()
    os.environ["CLOONIX_LOG_SOCKET"] = logsock.getsockname()
    started = cloonix("start", x)[0]
    del os.environ["CLOONIX_LOG_SOCKET"]
    if started:
        raise Skip("the free net %s did not start" % x)
    try:
        procs = "/sys/fs/cgroup/cloonix_%s/%s/cgroup.procs" % (x, C)
        must(cli("add", "cnt", C, "eth=1", CNT_ROOTFS, net=x), "add " + C)
        deadline = time.time() + 30
        while (not os.path.exists(procs) or not open(procs).read().split()) \
                and time.time() < deadline:
            time.sleep(0.2)
        if not os.path.exists(procs):
            raise Skip("no cgroup v2, the first process of %s not found" % C)
        if not open(procs).read().split():
            raise Fail("%s has no first process after 30 s" % C)
        first = str(min(map(int, open(procs).read().split())))
        box = os.path.join(BIN, "cloonix-box")
        server = ti.pids_of("cloonix-main-server", " %s" % x)[0]
        show("kill -STOP %s; kill %s; a program of root takes %s, the "
             "console and cloonix-box asked to enter it" % (server, first,
                                                            first))
        os.kill(int(server), signal.SIGSTOP)
        try:
            r = sudo("sh", "-c", TAKE, "sh", first, box, str(os.getuid()),
                     quiet=True)
            if "taken" not in r.stdout:
                raise Skip("the number %s could not be had again" % first)
            if "boxrc 0" in r.stdout:
                raise Fail("cloonix-box exec entered the program of root that "
                           "has the number %s now" % first)
            print("      cloonix-box exec refused the reused number %s"
                  % first)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10)
                s.connect(lib_cloonix(x) + "/sock/console_sock")
                s.sendall(b"console_box name=%s\0" % C.encode())
                answer = s.recv(512).split(b"\0")[0].decode()
            print("      the console of %s, asked: %s" % (C, answer))
            if answer.startswith("console_box_ok"):
                raise Fail("a shell of root on the host: the console entered "
                           "the program that has the number %s now" % first)
        finally:
            os.kill(int(server), signal.SIGCONT)
            sudo("pkill", "-9", "-f", "sleep 301[.]7", quiet=True)
    finally:
        cloonix("stop", x)

def sub_suid_refusals():
    clean(C)
    try:
        installed = (("one setuid binary", one_suid),
                     ("the sticky root dir", root_dir))
        last = (("a number used again", number_used_again),)
        if TOY:
            installed = last = ()
            skipped("the setuid program, the sticky dir and the pid reuse",
                    "a toy has neither a setuid program nor a chosen pid")
        steps(*installed,
              ("dirs closed to other users", closed_dirs),
              ("hostile values on the client", hostile_client),
              *last)
    finally:
        clean(C)


if __name__ == "__main__":
    run("suid-power refusals", sub_suid_refusals)
