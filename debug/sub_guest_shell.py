#!/usr/bin/env python3
"""sub_guest_shell - what a user does by hand in a guest, a container and a
kvm each: the shell of ssh with no command, on a terminal, and the code of
the two panes of files. In a toy run, which makes no kvm, a second
container stands for the kvm.

  pty        cloonix cli <net> ssh <guest> on a pty of 100x40: a command
             and its answer, stty size reads 40 100, the window made 132x50
             and stty size reads 50 132, exit 7 is the exit code of the
             client
  paste      200 KB pasted at once in tee on that terminal, which shows
             each line twice: its file holds them all
  stdin      4 MB by the stdin of tee, which gives back twice what it
             reads; the same to a command that reads none; the client killed
             while its command holds its stdin: the command goes too
  list       the guest pane opens at the home of the guest; a directory of
             a file, a directory and a link listed with their kinds, the
             size of the file, the target of the link; a directory that is
             not there an error with its reason, and the warning of
             cloonix-cxp-srv in the syslog of the net
  mkdir, del F7 and F8 of the guest pane, read back by ssh
  copy       F5: a file and a directory up from this machine, down to it,
             and from the container to the kvm, the bytes the same
  scp -r     a directory down by scp -r
"""
import fcntl
import hashlib
import os
import pty
import re
import select
import shlex
import shutil
import struct
import subprocess
import tempfile
import termios
import time
import testitall as ti
from sublib import *

C, K = "tisubGsc", "tisubGsk"
D = "/tmp/tisubF"


def client_parts():
    """The client that runs, as a module, and its cloonix_files.py."""
    client, files = client_modules("client", "files")
    nets, _ = client.load_config()
    ip, port, passwd = client.resolve(NET, nets)
    mkleg_for = lambda vm: (lambda: client.GuestLeg(ip, port, passwd, vm, 60))
    return client, files, mkleg_for


def md5(data):
    return hashlib.md5(data).hexdigest()


def winsize(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


class Pty:
    """The client on a pty of its own, as a terminal runs it."""

    def __init__(self, guest):
        show("cloonix cli %s ssh %s     (on a pty of 100x40)" % (NET, guest))
        self.guest, self.out = guest, b""
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            try:
                winsize(0, 40, 100)
                env = dict(os.environ)
                env.pop("COLUMNS", None)
                env.pop("LINES", None)
                os.execvpe(CLOONIX[0], CLOONIX + ["cli", NET, "ssh", guest],
                           env)
            finally:
                os._exit(127)

    def read(self, secs):
        end = time.time() + secs
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.3)
            if r:
                try:
                    chunk = os.read(self.fd, 65536)
                except OSError:
                    return False
                if not chunk:
                    return False
                self.out += chunk
        return True

    def typed(self, keys, want, secs=30):
        """keys typed, then want, a regex of bytes, in what came after"""
        start = len(self.out)
        os.write(self.fd, keys)
        end = time.time() + secs
        while time.time() < end:
            if re.search(want, self.out[start:]):
                return
            if not self.read(0.5):
                break
        raise Fail("ssh %s on a pty: %r typed, no %r in %d s, the terminal "
                   "shows: %r" % (self.guest, keys, want, secs,
                                  self.out[-300:]))

    def pasted(self, data, want, secs=60):
        """data at once, as fast as the client takes it, its answer read"""
        start, end, todo = len(self.out), time.time() + secs, data
        os.set_blocking(self.fd, False)
        while time.time() < end:
            r, w, _ = select.select([self.fd], [self.fd] if todo else [], [], 1)
            if w:
                todo = todo[os.write(self.fd, todo[:4096]):]
            if r:
                self.out += os.read(self.fd, 65536)
            if not todo and want in self.out[start:]:
                os.set_blocking(self.fd, True)
                return
        raise Fail("ssh %s on a pty: %d bytes pasted, %d not taken in %d s"
                   % (self.guest, len(data), len(todo), secs))

    def exit_code(self, secs):
        end = time.time() + secs
        while time.time() < end:
            got, st = os.waitpid(self.pid, os.WNOHANG)
            if got == self.pid:
                return os.waitstatus_to_exitcode(st)
            self.read(0.3)
        raise Fail("ssh %s on a pty: still running %d s after exit"
                   % (self.guest, secs))

    def close(self):
        try:
            os.kill(self.pid, 9)
            os.waitpid(self.pid, 0)
        except OSError:
            pass
        os.close(self.fd)


def pty_ssh(guest):
    p = Pty(guest)
    try:
        # the typed line shows TI$((6*7))X, the answer only TI42X
        p.typed(b"echo TI$((6*7))X\r", rb"TI42X")
        p.typed(b"echo SZ$(stty size | tr ' ' x)Z\r", rb"SZ40x100Z", 15)
        winsize(p.fd, 50, 132)
        # the resize goes from a signal handler of the client: a human
        # never types in the same millisecond
        time.sleep(1)
        p.typed(b"echo SZ$(stty size | tr ' ' x)Z\r", rb"SZ50x132Z", 15)
        text = b"".join(b"%06d%s\r" % (i, b"p" * 93) for i in range(2000))
        p.typed(b"echo READ$((6*7)); tee /tmp/tisubGsP\r", rb"READ42")
        p.pasted(text + b"\x04echo OUT$((6*7))\r", b"OUT42")
        got = ssh(guest, "md5sum < /tmp/tisubGsP").split()[0]
        if got != md5(text.replace(b"\r", b"\n")):
            raise Fail("ssh %s on a pty: 200 KB pasted in tee, its file is "
                       "not what was pasted" % guest)
        os.write(p.fd, b"exit 7\r")
        code = p.exit_code(20)
        if code != 7:
            raise Fail("ssh %s on a pty: exit 7 in the shell, the client "
                       "exited %d" % (guest, code))
    finally:
        p.close()
    print("      ssh %s on a pty: a command, stty size 40 100 then 50 132 "
          "after a resize, 200 KB pasted, exit 7 the exit code" % guest)


def sleeps(guest, want, what):
    end = time.time() + 20
    while time.time() < end:
        n = ssh(guest, "pgrep -fc '^sleep 765[4]'; true", quiet=True).strip()
        if n == want:
            return
        time.sleep(0.3)
    raise Fail("ssh %s \"sleep 7654\", 4 MB on its stdin: %s, not in 20 s"
               % (guest, what))


# in the root of a toy too, which has no base64
TWICE = "tee /tmp/tisub_b; cat /tmp/tisub_b; rm /tmp/tisub_b"


def stdin_ssh(guest):
    data = os.urandom(4 << 20)
    argv = CLOONIX + ["cli", NET, "ssh", guest]
    for cmd, want in ((TWICE, data + data), ("true", b"")):
        show("cloonix cli %s ssh %s \"%s\"     (4 MB on its stdin)"
             % (NET, guest, cmd))
        try:
            r = subprocess.run(argv + [cmd], input=data, timeout=60,
                               stdout=subprocess.PIPE)
        except subprocess.TimeoutExpired as err:
            raise Fail("ssh %s \"%s\" with 4 MB on its stdin: not ended in "
                       "60 s, %d bytes came back"
                       % (guest, cmd, len(err.stdout or b"")))
        if r.returncode or r.stdout != want:
            raise Fail("ssh %s \"%s\" with 4 MB on its stdin: exit %d, %d "
                       "bytes back for %d" % (guest, cmd, r.returncode,
                                              len(r.stdout), len(want)))
    with tempfile.TemporaryFile() as f:
        f.write(data)
        f.seek(0)
        p = subprocess.Popen(argv + ["sleep 7654"], stdin=f)
        try:
            sleeps(guest, "1", "it runs")
        finally:
            p.kill()
            p.wait()
        sleeps(guest, "0", "it ends with its client")
    print("      ssh %s: 4 MB in and 8 MB back, 4 MB to a command that reads "
          "none, a client killed with its command" % guest)


def entries(pane):
    return dict((e["name"], e) for e in pane.rows if e["name"] != "..")


def guest_tree(guest):
    ssh(guest, "rm -rf %s && mkdir -p %s/d && printf hi > %s/f && "
               "printf x > %s/d/x && ln -s f %s/l" % (D, D, D, D, D))


def panes(cli, files, mkleg_for, guest, host):
    """The guest pane: its home, then the tree; the error of a directory
    that is not there; mkdir and delete; copies with the host pane."""
    gp = files.guest_pane(cli, mkleg_for, guest)
    if not gp.path.startswith("/"):
        raise Fail("files %s: the guest pane opened at %r" % (guest, gp.path))
    home = gp.path
    gp.load(D + "/")
    got = entries(gp)
    if gp.path != D or sorted(got) != ["d", "f", "l"]:
        raise Fail("files %s: %s/ listed as %s %s" % (guest, D, gp.path,
                                                      sorted(got)))
    if (got["d"]["type"], got["f"]["type"], got["f"].get("size"),
            got["l"]["type"], got["l"].get("link")) != ("d", "f", 2, "l", "f"):
        raise Fail("files %s: the entries of %s: %s" % (guest, D, got))
    mark = ti.syslog_mark()
    try:
        gp.load(D + "/nosuch")
        raise Fail("files %s: %s/nosuch listed" % (guest, D))
    except (IOError, OSError) as err:
        if "No such file or directory" not in str(err):
            raise Fail("files %s: %s/nosuch: %s" % (guest, D, err))
    kerr(mark, "files %s, a directory that is not there" % guest,
         "guest %s: cloonix-cxp-srv: WARNING list %s/nosuch" % (guest, D),
         timeout=15)
    made = "a $HOME `id` \"b\" 'c"      # nothing of it for the shell
    there = shlex.quote("%s/%s" % (D, made))
    said = files.do_mkdir(cli, gp, made)
    if said != "created " + made or ssh(guest, "test -d %s && echo y"
                                        % there).strip() != "y":
        raise Fail("files %s: F7 made: %s" % (guest, said))
    said = files.do_delete(cli, gp, {"name": made, "type": "d"})
    if said != "deleted " + made or ssh(guest, "test -e %s || echo n"
                                        % there).strip() != "n":
        raise Fail("files %s: F8 made: %s" % (guest, said))
    hp = files.Pane("host", files.host_list)
    hp.load(host)
    for name, kind in (("up.bin", "f"), ("hd", "d")):
        if files.copy_action(cli, hp, gp, {"name": name, "type": kind})():
            raise Fail("files %s: F5 of %s up failed" % (guest, name))
    up = open(os.path.join(host, "up.bin"), "rb").read()
    if ssh(guest, "md5sum %s/up.bin" % D).split()[:1] != [md5(up)] or \
            ssh(guest, "cat %s/hd/y" % D) != "y\n":
        raise Fail("files %s: the copies up differ" % guest)
    down = os.path.join(host, guest)
    os.mkdir(down)
    hp.load(down)
    for name, kind in (("d", "d"), ("f", "f")):
        if files.copy_action(cli, gp, hp, {"name": name, "type": kind})():
            raise Fail("files %s: F5 of %s down failed" % (guest, name))
    if open(os.path.join(down, "d", "x")).read() != "x" or \
            open(os.path.join(down, "f")).read() != "hi":
        raise Fail("files %s: the copies down differ" % guest)
    print("      files %s: its home %s, %s listed, a directory not there "
          "refused with a warning, F7 F8, F5 up and down" % (guest, home, D))
    return gp


def scp_r_down(guest, host):
    dst = os.path.join(host, "scp_" + guest)
    os.mkdir(dst)
    must(cli("scp", "-r", "%s:%s/d" % (guest, D), dst), "scp -r down")
    if open(os.path.join(dst, "d", "x")).read() != "x":
        raise Fail("scp -r %s:%s/d: the directory arrived wrong" % (guest, D))
    print("      scp -r %s:%s/d: the directory down" % (guest, D))


def sub_guest_shell():
    cli_mod, files, mkleg_for = client_parts()
    clean(C, K)
    host = tempfile.mkdtemp(prefix="tisub_files_")
    try:
        open(os.path.join(host, "up.bin"), "wb").write(os.urandom(200000))
        os.mkdir(os.path.join(host, "hd"))
        open(os.path.join(host, "hd", "y"), "w").write("y\n")
        add_cnt(C, "s")
        wait_answer(C)
        pty_ssh(C)
        stdin_ssh(C)
        guest_tree(C)
        pc = panes(cli_mod, files, mkleg_for, C, host)
        scp_r_down(C, host)
        kvm_or_cnt(K)
        other = "kvm" if KVM_ROOTFS else "other container"
        pty_ssh(K)
        stdin_ssh(K)
        guest_tree(K)
        pk = panes(cli_mod, files, mkleg_for, K, host)
        scp_r_down(K, host)
        ssh(C, "dd if=/dev/urandom of=%s/fromc bs=1k count=300 2>/dev/null"
            % D)
        pc.load()
        if files.copy_action(cli_mod, pc, pk, {"name": "fromc",
                                               "type": "f"})():
            raise Fail("files %s %s: F5 from the container to the %s "
                       "failed" % (C, K, other))
        sums = [ssh(g, "md5sum %s/fromc" % D).split()[:1] for g in (C, K)]
        if sums[0] != sums[1]:
            raise Fail("files %s %s: fromc differs after the copy" % (C, K))
        print("      files %s %s: F5 from the container to the %s, the same "
              "bytes" % (C, K, other))
        delete(K)
        delete(C)
    finally:
        clean(C, K)
        shutil.rmtree(host, ignore_errors=True)


if __name__ == "__main__":
    run("the shell and the files of a guest", sub_guest_shell)
