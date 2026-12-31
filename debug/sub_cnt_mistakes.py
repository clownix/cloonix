#!/usr/bin/env python3
"""sub_cnt_mistakes - what a user gives to a container, and takes away under
it: each refusal says in its answer what mends it, nothing left of the
container, its name taken again.

  two dirs    vmount= given twice, startup_env= given twice: all of them in
              the container, and in dump commands
  on a file   a directory given at the place of a file of the image: refused,
              with the two paths
  dir erased  a shared directory erased under its container, that goes on; a
              new container with it refused
  no shell    an image with no /bin/sh, an empty one
  closed      an image of mode 000: the chmod that opens it is said
  a link      an image that is a link of bulk to a tree of the user, taken; to
              a tree of root, refused (sudo)
  read only   an image on a disk mounted read only: taken, but not
              --persistent (sudo)
  two nets    the image of a persistent container asked on another net of the
              machine, persistent or not: refused, free again after its del
  erased      the image erased under its container: it takes a cable, its del
              is ok, its name goes to another
  hollow      what cloonix has put in it unmounted from inside: the ssh and why
              say what lacks
  no subuid   a user with no line in /etc/subuid nor /etc/subgid: he gets one,
              told by a WARNING, the users of the container are there (sudo,
              copies mounted over the two files)
  of root     in a toy, an image that a sudo made: its root is writable, a file
              of root alone is told by a WARNING and stands empty (sudo)
"""
import os
import pwd
import re
import shutil
import subprocess
import tempfile
from sublib import *

C, C2 = "tisubMi", "tisubMi2"
SHARE, SEEN = shared_file("tisub_mi_share")
BAD, LINK = "tisub_mi_bad", "tisub_mi_link"
# beside bulk: out of it, on the disk that holds images
TREE = os.path.join(os.path.dirname(BULK), "tisub_mi_tree")
RO = "/tmp/tisub_mi_ro"


def refused(what, says, *words):
    r = cli("add", "cnt", C, "eth=1", *words, ack=60)
    said = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or says not in said:
        raise Fail("%s: exit 1 and \"%s\" wanted, exit %d: %s"
                   % (what, says, r.returncode, said))
    wait_topo(C, False)
    print("      refused: %s" % what)


def taken(*words, rootfs=None):
    add_cnt(C, "v", words, rootfs=rootfs)
    wait_answer(C)


def shares():
    for name in "ab":
        os.makedirs(os.path.join(SHARE, name), exist_ok=True)
        with open(os.path.join(SHARE, name, "said"), "w") as f:
            f.write("of %s\n" % name)


def t_two_dirs():
    shares()
    taken("vmount=%s/a:/shared/a" % SEEN, "vmount=%s/b:/shared/b" % SEEN,
          "startup_env=TISUB_A=1", "startup_env=TISUB_B=2")
    said = ssh(C, "cat /shared/a/said /shared/b/said; "
                  "cat /cloonixmnt/cnf_fs/startup_env")
    if said.split() != ["of", "a", "of", "b", "TISUB_A=1", "TISUB_B=2"]:
        raise Fail("two vmount= and two startup_env= give %r" % said)
    ssh(C, "echo back > /shared/b/back")
    with open(os.path.join(SHARE, "b", "back")) as f:
        if f.read() != "back\n":
            raise Fail("a file written in the container is not on the host")
    line = [l for l in dump_list().splitlines() if "add cnt %s " % C in l][0]
    for word in ("%s/a:/shared/a" % SEEN, "%s/b:/shared/b" % SEEN,
                 "TISUB_A=1", "TISUB_B=2"):
        if word not in line:
            raise Fail("dump commands has not %s: %s" % (word, line))
    delete(C)


def t_on_a_file():
    shares()
    refused("a directory on a file", "%s/a not mounted on /etc/passwd" % SEEN,
            "vmount=%s/a:/etc/passwd" % SEEN, CNT_ROOTFS)
    refused("a file given for a directory", "not a directory the server",
            "vmount=%s/a/said:/mnt" % SEEN, CNT_ROOTFS)


def t_dir_erased():
    shares()
    taken("vmount=%s/a:/shared" % SEEN)
    shutil.rmtree(SHARE)
    left = ssh(C, "ls /shared | wc -l; echo new > /shared/new || echo refused")
    if "refused" not in left or left.split()[0] != "0":
        raise Fail("a shared directory erased on the host holds: %r" % left)
    must(cli("plug", C, "eth0", "tisubMil"), "plug, its directory erased")
    delete(C)
    refused("the directory that is no more", "not a directory the server",
            "vmount=%s/a:/shared" % SEEN, CNT_ROOTFS)


def t_no_shell():
    path = os.path.join(BULK, BAD)
    os.mkdir(path)
    refused("an empty image", "/usr is missing", BAD)
    for name in ("usr/bin", "etc", "bin", "dev", "proc", "sys", "tmp", "root",
                 "run", "var", "lib", "sbin", "home", "usr/lib", "usr/sbin"):
        os.makedirs(os.path.join(path, name), exist_ok=True)
    refused("an image with no shell", "/bin/sh", BAD)


def t_closed():
    if TOY or not os.getuid():
        raise Skip("root reads every file, and a toy is root in its own")
    path = os.path.join(BULK, BAD)
    os.makedirs(path, exist_ok=True)
    os.chmod(path, 0)
    try:
        refused("an image of mode 000", "closed to you: sudo chmod a+rX", BAD)
    finally:
        os.chmod(path, 0o755)


def tree():
    if TOY:
        raise Skip("the images of a toy are of its own disk")
    if not os.path.isdir(TREE):
        try:
            cnt_image_copy(TREE)
        except Fail as err:
            # an image may hold device nodes, that a user does not copy
            if not re.search(r"special file", str(err)) or \
               not os.path.exists(os.path.join(TREE, "etc/passwd")):
                raise


def t_a_link():
    tree()
    os.symlink(TREE, os.path.join(BULK, LINK))
    taken(rootfs=LINK)
    delete(C)
    if not sudo_ok() or not os.getuid():
        raise Skip("no sudo to give the tree to root")
    must(sudo("chown", "root:root", TREE), "chown")
    try:
        refused("a link to a tree of root", "a tree that is not yours", LINK)
    finally:
        must(sudo("chown", "%d:%d" % (os.getuid(), os.getgid()), TREE),
             "chown")


def t_read_only():
    tree()
    if not sudo_ok():
        raise Skip("no sudo to mount it read only")
    os.makedirs(RO, exist_ok=True)
    os.symlink(RO, os.path.join(BULK, LINK))
    must(sudo("mount", "--bind", TREE, RO), "mount")
    try:
        must(sudo("mount", "-o", "remount,bind,ro", RO), "mount read only")
        taken(rootfs=LINK)
        ssh(C, "echo mine > /etc/tisub_mine && cat /etc/tisub_mine")
        delete(C)
        refused("--persistent on a read only disk", "Read-only file system",
                "--persistent", LINK)
    finally:
        must(sudo("umount", "-l", RO), "umount")
        os.rmdir(RO)


def t_two_nets():
    tree()
    os.symlink(TREE, os.path.join(BULK, LINK))
    taken("--persistent", rootfs=LINK)
    for words in ("--persistent",), ():
        r = cli("add", "cnt", C2, "eth=1", *words, LINK, net=PEER, ack=60)
        if r.returncode != 1 or "another net of this machine" not in r.stderr:
            raise Fail("the image of a persistent container taken by %s %s: "
                       "exit %d %s" % (PEER, words, r.returncode, r.stderr))
    delete(C)
    must(cli("add", "cnt", C2, "eth=1", "--persistent", LINK, net=PEER),
         "the image, free again, for %s" % PEER)
    must(cli("del", C2, net=PEER), "del on %s" % PEER)


def t_erased():
    tree()
    os.symlink(TREE, os.path.join(BULK, LINK))
    taken(rootfs=LINK)
    must(sudo("rm", "-rf", "--one-file-system", TREE) if sudo_ok() else
         subprocess.run(["rm", "-rf", "--one-file-system", TREE],
                        capture_output=True, text=True), "rm of the image")
    must(cli("plug", C, "eth0", "tisubMil"), "plug, its image erased")
    delete(C)
    refused("the image that is no more", "%s is not in" % LINK, LINK)
    taken()
    delete(C)


def t_hollow():
    taken()
    must(cli("ssh", C, "umount -l /cloonixmnt/tmp"), "umount inside")
    r = cli("ssh", C, "true")
    if not r.returncode or "cannot run a command in it" not in r.stderr:
        raise Fail("an ssh with nothing to serve it: exit %d %s"
                   % (r.returncode, r.stderr))
    said = must(cli("why", C), "why")
    if "no exec server" not in said:
        raise Fail("why does not tell the warning of its agent:\n%s" % said)
    delete(C)


def t_no_subuid():
    if TOY or not sudo_ok() or not os.getuid():
        raise Skip("no sudo, or root, or a toy, that maps by newuidmap")
    me, files = pwd.getpwuid(os.getuid()).pw_name, []
    with tempfile.TemporaryDirectory(prefix="tisub_mi_") as top:
        os.chmod(top, 0o755)
        for kind in ("subuid", "subgid"):
            copy = os.path.join(top, kind)
            with open("/etc/" + kind) as f, open(copy, "w") as g:
                g.writelines(l for l in f if l.split(":")[0] not in
                             (me, str(os.getuid())))
            files.append((copy, "/etc/" + kind))
        mark, mounted = ti.syslog_mark(), []
        try:
            for copy, path in files:
                must(sudo("mount", "--bind", copy, path), "mount on " + path)
                mounted.append(path)
            taken()
            if ssh(C, "id -u nobody && touch /tmp/n && chown nobody /tmp/n && "
                      "stat -c %U /tmp/n").split() != ["65534", "nobody"]:
                raise Fail("no other user than root in the container")
            for copy, path in files:
                with open(copy) as f:
                    if len([l for l in f if l.startswith(me + ":")]) != 1:
                        raise Fail("no line for %s written in %s" % (me, path))
            kerr(mark, "a user with no range", "had no range in", count=2)
            delete(C)
        finally:
            for path in mounted:
                must(sudo("umount", "-l", path), "umount " + path)


def t_of_root():
    """A tar.gz of the root of a container, extracted by a sudo."""
    if not TOY or not sudo_ok():
        raise Skip("for a toy alone, with a sudo")
    path, packed = os.path.join(BULK, BAD), os.path.join(BULK, BAD + "_tgz")
    taken()
    ssh(C, "echo a key > /etc/alone && chmod 600 /etc/alone && "
           "tar czf /tmp/i.tgz --one-file-system --exclude=./tmp/i.tgz "
           "--exclude=./cloonixmnt --exclude=./proc --exclude=./sys "
           "--exclude=./dev --exclude=./run --exclude=./root/bulk_host "
           "-C / . ; test $? -le 1")
    must(cli("scp", "%s:/tmp/i.tgz" % C, packed, ack=120), "scp")
    delete(C)
    os.mkdir(path)
    try:
        must(sudo("tar", "xzf", packed, "-C", path, "--no-same-owner"), "tar")
        for mode, owner in ("700", "root"), ("755", str(os.getuid())):
            must(sudo("chown", owner, path), "chown")
            must(sudo("chmod", mode, path), "chmod")
            if owner == "root":
                refused("an image of root alone", "closed to you: sudo chmod "
                        "a+rX " + BAD, BAD)
        mark = ti.syslog_mark()
        taken(rootfs=BAD)
        said = ssh(C, "id -u; echo in etc > /etc/new; cat /etc/new; "
                      "echo in usr > /usr/bin/new; cat /usr/bin/new; "
                      "stat -c '%a %s' /etc/alone")
        if said.split() != ["0", "in", "etc", "in", "usr", "600", "0"]:
            raise Fail("in an image of root: %r" % said)
        kerr(mark, "a file of root alone", "this toy cannot read")
        delete(C)
    finally:
        clean(C)
        os.unlink(packed)
        must(sudo("rm", "-rf", "--one-file-system", path), "rm")


def rid():
    clean(C, C2)
    path = os.path.join(BULK, LINK)
    if os.path.islink(path):
        os.unlink(path)
    for path in (os.path.join(BULK, BAD), SHARE):
        if os.path.isdir(path):
            shutil.rmtree(path)


def alone(step):
    """A step on names that are free, whatever the one before it left."""
    def play():
        rid()
        step()
    return step.__name__[2:], play


def sub_cnt_mistakes():
    try:
        steps(*(alone(s) for s in (t_two_dirs, t_on_a_file, t_dir_erased,
                                   t_no_shell, t_closed, t_a_link, t_read_only,
                                   t_two_nets, t_erased, t_hollow, t_no_subuid,
                                   t_of_root)))
    finally:
        rid()
        if os.path.isdir(TREE):
            sudo("rm", "-rf", "--one-file-system", TREE)
            shutil.rmtree(TREE, ignore_errors=True)


if __name__ == "__main__":
    run("the mistakes around a container", sub_cnt_mistakes)
