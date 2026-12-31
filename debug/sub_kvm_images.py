#!/usr/bin/env python3
"""sub_kvm_images - a kvm of every linux image of bulk the soak draws,
booted together as many as the free memory holds: each agent answers, it
runs with no library of the guest (alpine has no glibc), and no KERR names a kvm. An image not in bulk is said and skipped.
"""
import time
from sublib import *

IMAGES = ("alpine.qcow2", "arch.qcow2", "fedora45.qcow2", "leap.qcow2",
          "resolute.qcow2", "rocky.qcow2", "trixie.qcow2")
# a kvm of ram=1024 and its cloonix-kvm; what the host keeps for itself
KVM_MB, KEEP_MB = 1400, 2048


def avail_mb():
    for line in open("/proc/meminfo"):
        if line.startswith("MemAvailable:"):
            return int(line.split()[1]) // 1024
    return 0


def own_libs(n, img):
    maps = ssh(n, "for p in /proc/[0-9]*; do "
               "[ \"$(readlink $p/exe)\" = /cloonixmnt/cnf_fs/cloonix-agent ] "
               "&& grep -o '/.*' $p/maps; done | sort -u", quiet=True)
    if "/cloonixmnt/cnf_fs/cloonix-agent" not in maps:
        raise Fail("%s: no agent in its /proc:\n%s" % (img, maps))
    guest = [l for l in maps.splitlines() if ".so" in l]
    if guest:
        raise Fail("%s: its agent runs on libraries of the guest: %s"
                   % (img, " ".join(guest)))


def kerr_of(mark, n):
    """the KERR lines naming n since mark, the reason of a silent agent"""
    stamp = ("KERR: %s " % NET).encode()
    return not_the_host(l for l in ti.syslog_after(mark).splitlines()
                        if stamp in l and (" %s" % n).encode() in l)


def sub_kvm_images():
    need_kvm()
    there = images()
    todo = [(("tisubI%d" % i), img) for i, img in enumerate(IMAGES)
            if img in there]
    missing = [img for img in IMAGES if img not in there]
    if missing:
        print("      not in bulk, skipped: %s" % " ".join(missing))
    if not todo:
        print("      (none of the images is in bulk)")
        return
    names = [n for n, _ in todo]
    silent = []
    clean(*names)
    mark = ti.syslog_mark()
    try:
        while todo:
            size = max(1, (avail_mb() - KEEP_MB) // KVM_MB)
            batch, todo = todo[:size], todo[size:]
            for n, img in batch:
                must(cli("add", "kvm", n, "ram=1024", "cpu=1", "eth=1", img),
                     "add kvm %s %s" % (n, img))
            t0 = time.time()
            for n, img in batch:
                try:
                    wait_answer(n, timeout=max(10, BOOT - (time.time() - t0)))
                except Fail:
                    silent.append((n, img))
                    continue
                secs = time.time() - t0
                print("      %-16s agent up after %.0fs: %s"
                      % (img, secs, ti.boot_steps(n, secs)))
                own_libs(n, img)
            for n, img in batch:
                delete(n)
        if silent:
            raise Fail("the agent of %s never answered in %ds:\n%s"
                       % (" ".join(img for _, img in silent), BOOT,
                          "\n".join("  %s (%s), its KERR:\n    %s"
                                    % (n, img, "\n    ".join(
                                       kerr_of(mark, n)[:8]) or "none")
                                    for n, img in silent)))
        bad = [l for n in names for l in kerr_of(mark, n)]
        if bad:
            raise Fail("%d KERR naming the kvms, none wanted:\n  %s"
                       % (len(bad), "\n  ".join(bad[:10])))
    finally:
        clean(*names)


if __name__ == "__main__":
    run("a kvm of each image", sub_kvm_images)
