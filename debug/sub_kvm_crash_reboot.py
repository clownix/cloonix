#!/usr/bin/env python3
"""sub_kvm_crash_reboot - a kernel that resets its machine by a triple fault,
the way of a guest that crashes, four times, each in the middle of a copy out
of the guest: the machine boots again in the same cloonix-kvm, its agent
answers, its cable carries, and no descriptor is left open by the resets.
"""
import os
import subprocess
import time
from sublib import *

K, C, LAN = "tisubCr", "tisubCc", "tisubCrl"
ROUNDS = 4
COPY = 200000000


def comm(pid):
    try:
        return open("/proc/%s/comm" % pid).read().strip()
    except OSError:
        return ""


def the_kvm():
    """The pid of the cloonix-kvm of K, and its open descriptors."""
    r = subprocess.run(["pgrep", "-f", "cloonix-kvm %s " % K],
                       capture_output=True, text=True)
    pids = [p for p in r.stdout.split() if comm(p) == "cloonix-kvm"]
    if len(pids) != 1:
        raise Fail("%d cloonix-kvm for %s" % (len(pids), K))
    try:
        fds = len(os.listdir("/proc/%s/fd" % pids[0]))
    except OSError:
        fds = None  # not readable before its first reset: it dropped root
    return pids[0], fds


def boot():
    """The id of the boot of K, none while it does not answer."""
    try:
        return ssh(K, "cat /proc/sys/kernel/random/boot_id", check=False,
                   quiet=True, timeout=10).strip()
    except Fail:
        return ""


def cable():
    ssh(K, "ip addr replace 10.96.0.1/24 dev eth0; ip link set dev eth0 up")
    ssh(C, "ping -c 3 -i 0.3 -W 3 10.96.0.1")


def sub_kvm_crash_reboot():
    need_kvm()
    clean(K, C)
    out = "/tmp/tisub_crash_%d" % os.getpid()
    try:
        kvm(K, eth="v")
        add_cnt(C, eth="v")
        wait_answer(C)
        must(cli("plug", K, "eth0", LAN), "plug %s" % K)
        must(cli("plug", C, "eth0", LAN), "plug %s" % C)
        ssh(C, "ip addr add 10.96.0.2/24 dev eth0; ip link set dev eth0 up")
        cable()
        pid, fds = the_kvm()
        for i in range(ROUNDS):
            ssh(K, "head -c %d /dev/zero > /tmp/big; "
                   "echo triple > /sys/kernel/reboot/type; "
                   "echo 1 > /sys/kernel/reboot/force" % COPY)
            before = boot()
            copy = subprocess.Popen(CLOONIX + ["cli", NET, "scp",
                                               "%s:/tmp/big" % K, out],
                                    stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
            time.sleep(0.2 + 0.2 * i)
            reset = subprocess.Popen(CLOONIX + ["cli", NET, "ssh", K,
                                                "echo b > /proc/sysrq-trigger"],
                                     stdin=subprocess.DEVNULL,
                                     stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
            t0 = time.time()
            while True:
                now = boot()
                if now and now != before:
                    break
                if time.time() - t0 > BOOT:
                    raise Fail("%s does not answer %d s after its reset %d"
                               % (K, BOOT, i + 1))
                time.sleep(0.5)
            for p in (copy, reset):
                p.kill()
                p.wait()
            cable()
            new, nfds = the_kvm()
            print("      reset %d: up again in %.1f s, %s descriptors"
                  % (i + 1, time.time() - t0, nfds))
            if new != pid:
                raise Fail("reset %d: the cloonix-kvm %s became %s" % (i + 1, pid, new))
            if fds is not None and nfds is not None and nfds > fds:
                raise Fail("reset %d: %d descriptors, %d before it"
                           % (i + 1, nfds, fds))
            fds = nfds
    finally:
        if os.path.exists(out):
            os.unlink(out)
        clean(K, C)


if __name__ == "__main__":
    run("kvm reset by a crash", sub_kvm_crash_reboot)
