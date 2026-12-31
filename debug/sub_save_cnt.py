#!/usr/bin/env python3
"""sub_save_cnt - save <container> <name>: a container that runs becomes an
image of bulk. What was put in it, a setuid bit, a link and a file of
a name with a space are in the container made of it, not what is mounted in it
nor the stamp of apply; the name that is there refused with the line that takes
it away, a wrong name, no tar in it, one killed while it is packed: nothing is
left in bulk; a kvm still goes to the server.
"""
import signal

from sublib import *

A, B, IMG = "tisubSvA", "tisubSvB", "tisub_saved"
TGZ = os.path.join(BULK, IMG + ".tar.gz")
EXT = os.path.join(BULK, IMG + "_targz")


def bulk_clean():
    if os.path.exists(TGZ):
        os.unlink(TGZ)
    if os.path.isdir(EXT):
        for root, _, _ in os.walk(EXT):
            os.chmod(root, 0o700)
        shutil.rmtree(EXT)


def left():
    """What a save that failed must not leave."""
    return [n for n in os.listdir(BULK) if n.startswith(".save_") or
            n == IMG + ".tar.gz"]


def refused(rc, text, *words):
    r = cli("save", *words)
    if r.returncode != rc or text not in r.stdout + r.stderr or left():
        raise Fail("save %s: exit %d and %s wanted, %d: %s%s, left %s" % (
            " ".join(words), rc, text, r.returncode, r.stdout, r.stderr,
            left()))


def t_refused():
    refused(2, "is not the name of an image", A, "a/b")
    refused(2, "is not the name of an image", A, IMG + ".tar.gz")
    refused(1, "", "tisubSvNo", IMG)
    ssh(A, "mv $(command -v gzip) /root/gzip")
    try:
        refused(1, "no tar or no gzip in it", A, IMG)
    finally:
        ssh(A, "mv /root/gzip /usr/bin/gzip")


def t_killed():
    """ctrl-c while it packs."""
    ssh(A, "head -c 300000000 /dev/urandom > /root/big")
    show("cloonix cli %s save %s %s, ctrl-c" % (NET, A, IMG))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "save", A, IMG],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    end = time.time() + 20
    while time.time() < end and not left():
        time.sleep(0.05)
    seen = left()
    p.send_signal(signal.SIGINT)
    p.communicate(timeout=30)
    ssh(A, "rm /root/big; i=0; while [ $i -lt 50 ]; do pidof tar gzip || "
           "exit 0; sleep 0.1; i=$((i+1)); done; exit 1")
    if not seen or left() or not p.returncode:
        raise Fail("cut while it packs: seen %s, then exit %s, left %s" % (
            seen, p.returncode, left()))


def t_saved():
    ssh(A, "mkdir -p /opt/mine /etc/x; echo mine > /opt/mine/f; echo b > "
           "'/opt/mine/a b'; ln -s f /opt/mine/l; cp /bin/ls /opt/mine/ls; "
           "chmod 4755 /opt/mine/ls; echo t > "
           "/tmp/not; echo s > /etc/cloonix_lab; echo r > /run/not")
    r = cli("save", A, IMG)
    must(r, "save")
    if TGZ not in r.stdout or "add cnt <name> eth=1 " + IMG not in r.stdout:
        raise Fail("save does not say what it made: " + r.stdout)
    refused_there = cli("save", A, IMG)
    if refused_there.returncode != 2 or "rm -r " + TGZ not in \
            refused_there.stderr:
        raise Fail("saved over: " + refused_there.stderr)
    if IMG + ".tar.gz" not in images():
        raise Fail("%s is not in dump images" % IMG)
    add_cnt(B, "v", rootfs=IMG)
    wait_answer(B)
    got = ssh(B, "cat /opt/mine/f '/opt/mine/a b' /opt/mine/l; stat -c %a "
                 "/opt/mine/ls /opt/mine/f /tmp; ls /tmp/not "
                 "/etc/cloonix_lab /run/not 2>/dev/null; true").split()
    want = "mine b mine 4755 644 1777".split()
    if got != want:
        raise Fail("in the machine made of it: %s, %s wanted" % (got, want))
    must(cli("cnf", B, "eth0", "ip=10.43.0.1/24"), "cnf ip=")
    print("      %d MB" % (os.path.getsize(TGZ) >> 20))


def sub_save_cnt():
    try:
        clean(A, B)
        bulk_clean()
        add_cnt(A, "v")
        wait_answer(A)
        steps(t_refused, t_killed, t_saved)
    finally:
        clean(A, B)
        bulk_clean()


if __name__ == "__main__":
    run("a container saved as an image", sub_save_cnt)
