#!/usr/bin/env python3
"""sub_kvm_disks - the disks a user gives to a kvm, as he gives them: each
refusal in the words that mend it, nothing left of the machine, its name taken
again.

  closed      an image, a cdrom, a disk of mode 000, by a sudo or an umask: the
              chmod that opens it is said; an image of mode 444 runs, but not
              --persistent; an added disk of mode 444 refused
  in use      a --persistent machine on an image: no other on it, --persistent
              or not, nor as its added disk or cdrom; two machines on it, a
              third --persistent refused
  no linux    a blank qcow2, a directory of that name, ram= under what a
              machine needs, then under what its kernel and its initrd need
  /dev/kvm    closed to the user: the line that opens it is said (sudo)
  save        on a disk that is full: refused with its reason, no file left,
              the machine goes on (sudo, a tmpfs of 1 MB)
  erased      the image erased under its machine, that goes on: it reads its
              disk, starts again by a reboot, ends by a poweroff, no warning of
              a death; its name refused then, the image is no more
  cut short   an image whose download stopped: refused, it says so

No boot but in erased: an add is answered as soon as the machine runs. Where
no kvm can be, with a compiler, sudo and a /dev/kvm of any kind (a sandbox made
for it), the machine is played: kvm_fake.c in the place of cloonix-kvm.
"""
import os
import re
import shutil
import struct
import subprocess
import tempfile
import time
from sublib import *

K, K2 = "tisubKd", "tisubKd2"
IMG, VOID, DIRQ = "tisub_kd.qcow2", "tisub_kdv.qcow2", "tisub_kdd.qcow2"
DISK = "tisub_kd.img"
FULL = "/tmp/tisub_kd_full"
Q, D = os.path.join(BULK, IMG), os.path.join(BULK, DISK)
PLAYED = []


def add(name, *words, image=IMG, ram=1024):
    return cli("add", "kvm", name, "ram=%d" % ram, "cpu=1", "eth=1", *words,
               image, ack=60)


def runs(name, *words, **more):
    must(add(name, *words, **more), "add kvm %s %s" % (name, " ".join(words)))


def refused(what, says, name, *words, **more):
    r = add(name, *words, **more)
    said = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or not re.search(says, said):
        raise Fail("%s: exit 1 and \"%s\" wanted, exit %d: %s"
                   % (what, says, r.returncode, said))
    wait_topo(name, False, timeout=30)
    print("      refused: %s" % what)


def t_closed():
    if not os.getuid():
        raise Skip("root reads every file")
    try:
        os.chmod(Q, 0)
        refused("an image of mode 000", "closed to you: sudo chmod a.rX %s" % Q,
                K)
        os.chmod(D, 0)
        os.chmod(Q, 0o444)
        refused("a cdrom of mode 000", "closed to you, sudo chmod a.r", K,
                "added_cdrom=" + DISK)
        refused("--persistent on an image of mode 444", "not writable", K,
                "--persistent")
        os.chmod(D, 0o444)
        refused("an added disk of mode 444", "sudo chmod a.rw", K,
                "added_disk=" + DISK)
        runs(K, "added_cdrom=" + DISK)
        delete(K)
    finally:
        os.chmod(Q, 0o644)
        os.chmod(D, 0o644)


def t_in_use():
    runs(K, "--persistent")
    refused("a second --persistent", "another machine has it", K2,
            "--persistent")
    refused("one more, not --persistent", "another machine writes in it", K2)
    if not PLAYED:
        refused("that image as an added disk", "another machine has it", K2,
                "added_disk=" + IMG, image=KVM_ROOTFS)
        refused("that image as a cdrom", "another machine writes in it", K2,
                "added_cdrom=" + IMG, image=KVM_ROOTFS)
    delete(K)
    runs(K, "added_disk=" + DISK)
    refused("a disk that another machine writes", "another machine has it", K2,
            "added_disk=" + DISK)
    refused("--persistent under a machine", "another machine has it", K2,
            "--persistent")
    runs(K2)
    delete(K)
    delete(K2)


def t_no_linux():
    """a qcow2 of nothing, 1 MB: its header, an empty l1 table"""
    path, head = os.path.join(BULK, VOID), bytearray(4096)
    struct.pack_into(">4sIQIIQIIQQI", head, 0, b"QFI\xfb", 2, 0, 0, 16, 1 << 20,
                     0, 1, 2048, 3072, 1)
    with open(path, "wb") as f:
        f.write(head)
    refused("a disk with no linux", "no linux to start in its image", K,
            image=VOID)
    os.mkdir(os.path.join(BULK, DIRQ))
    refused("a directory of that name", "not a qcow2", K, image=DIRQ)
    refused("ram=16", "a kvm has 32 to", K, ram=16)
    if not PLAYED:
        refused("ram=40, less than its kernel", r"its (kernel needs|initrd of) "
                r"\d+ MB", K, ram=40)


def t_dev_kvm():
    if not sudo_ok() or not os.getuid():
        raise Skip("no sudo, or root, that opens every device")
    mode = os.stat("/dev/kvm").st_mode & 0o777
    try:
        # the kernel tells udev each kvm that starts or ends, udev then gives
        # the device its mode again: the rest of the steps before, waited for
        for last in (False, False, True):
            sudo("udevadm", "settle", "--timeout=20")
            must(sudo("chmod", "600", "/dev/kvm"), "chmod")
            if os.access("/dev/kvm", os.R_OK):
                raise Skip("/dev/kvm is of this user")
            try:
                refused("/dev/kvm closed",
                        "/dev/kvm closed to you: sudo setfacl", K)
                break
            except Fail:
                if last or os.stat("/dev/kvm").st_mode & 0o777 != mode:
                    raise
                print("      udev has opened it meanwhile, once more")
                clean(K)
    finally:
        must(sudo("chmod", "%o" % mode, "/dev/kvm"), "chmod")


def t_save_full():
    if not sudo_ok():
        raise Skip("no sudo to mount a small disk")
    os.makedirs(FULL, exist_ok=True)
    must(sudo("mount", "-t", "tmpfs", "-o", "size=300k,mode=777", "tmpfs",
              FULL), "mount")
    try:
        runs(K)
        r = cli("save", K, FULL + "/saved.qcow2", ack=120)
        said = r.stdout + r.stderr
        if r.returncode != 1 or "No space left on device" not in said:
            raise Fail("a save on a full disk: exit %d, %s"
                       % (r.returncode, said.strip()))
        if os.listdir(FULL):
            raise Fail("left on the full disk: %s" % os.listdir(FULL))
        must(cli("cnf", K, "eth0", "link=down"), "link=down after that save")
        delete(K)
    finally:
        must(sudo("umount", "-l", FULL), "umount")
        os.rmdir(FULL)


def boot_id():
    try:
        return ssh(K, "cat /proc/sys/kernel/random/boot_id", check=False,
                   quiet=True, timeout=10).strip()
    except Fail:
        return ""


def t_erased():
    mark = ti.syslog_mark()
    runs(K)
    if not PLAYED:
        wait_answer(K, timeout=BOOT)
    os.unlink(Q)
    must(cli("plug", K, "eth0", "tisubKdl"), "plug, its image erased")
    if PLAYED:
        delete(K)
    else:
        if not ssh(K, "echo 3 > /proc/sys/vm/drop_caches; "
                      "cat /usr/bin/* | md5sum", timeout=180).strip():
            raise Fail("its disk is not read once its image is erased")
        before = boot_id()
        ssh(K, "reboot", check=False, timeout=60)
        if not until(lambda: boot_id() not in ("", before), BOOT):
            raise Fail("no answer %d s after its reboot, its image erased"
                       % BOOT)
        print("      read, and started again, its image erased")
        ssh(K, "poweroff", check=False, timeout=60)
        wait_topo(K, False, timeout=90)
        time.sleep(1)
        dead = [l for l in ti.syslog_after(mark).splitlines()
                if b"died without a guest shutdown" in l and K.encode() in l]
        if dead:
            raise Fail("a poweroff said as a death: %s"
                       % dead[0].decode(errors="replace"))
        print("      a poweroff in it ends it, no warning")
    refused("the image that is no more", "%s is not in" % IMG, K)


def t_cut_short():
    make_image()
    os.truncate(Q, os.path.getsize(Q) * 6 // 10)
    refused("an image of 60 %", "its file is cut short, .*copy it again", K)


def make_image():
    if os.path.exists(Q):
        return
    src = PLAYED[0] if PLAYED else os.path.join(BULK, KVM_ROOTFS)
    show("cp %s %s" % (src, Q))
    r = subprocess.run(["cp", "--reflink=auto", src, Q], capture_output=True,
                       text=True)
    if r.returncode:
        raise Fail("cp %s: %s" % (src, r.stderr.strip()))
    os.chmod(Q, 0o644)


def played(top):
    """kvm_fake.c in the place of cloonix-kvm, a cpu that has vmx, a small
    disk with the header of a linux: the mounts to take away."""
    import check_disk
    import check_kvm
    here = os.path.dirname(BT[1])
    exe, cpu = os.path.join(top, "cloonix-kvm"), os.path.join(top, "cpuinfo")
    os.environ["PATH"] += ":/usr/sbin:/sbin"
    if TOY or not (sudo_ok() and os.path.exists("/dev/kvm") and
                   os.path.isdir(os.path.join(check_kvm.CLOONSRC, "kvm")) and
                   all(shutil.which(t) for t in ("gcc", "mkfs.ext4"))):
        raise Skip("%s; to play one: the sources, gcc, sudo, a /dev/kvm"
                   % NO_KVM)
    os.chmod(top, 0o755)
    shutil.move(check_kvm.build(top, "-DREAL_TAP"), exe)
    raw = check_disk.image(top, "disk", {"/boot/grub/grub.cfg": check_disk.MENU
                                         % "\tlinux /boot/vm root=x\n"},
                           "/boot")
    PLAYED.append(os.path.join(top, "disk.qcow2"))
    subprocess.run([exe, "copy", raw, PLAYED[0]], check=True)
    with open("/proc/cpuinfo") as f, open(cpu, "w") as g:
        g.write(re.sub(r"(?m)^flags.*", r"\g<0> vmx", f.read()))
    mounts = [(cpu, "/proc/cpuinfo"),
              (exe, os.path.join(here, "cloonix-kvm"))]
    for src, dst in mounts:
        must(sudo("mount", "--bind", src, dst), "mount on %s" % dst)
    print("      no kvm here: a machine played by kvm_fake.c")
    return [dst for _, dst in mounts]


def rid():
    clean(K, K2)
    for name in (IMG, VOID, DISK):
        if os.path.lexists(os.path.join(BULK, name)):
            os.unlink(os.path.join(BULK, name))
    if os.path.isdir(os.path.join(BULK, DIRQ)):
        os.rmdir(os.path.join(BULK, DIRQ))


def sub_kvm_disks():
    rid()
    with tempfile.TemporaryDirectory(prefix="tisub_kd_") as top:
        mounts = [] if KVM_ROOTFS else played(top)
        try:
            make_image()
            with open(D, "wb") as f:
                f.truncate(8 << 20)
            steps(t_closed, t_in_use, t_no_linux, t_dev_kvm, t_save_full,
                  t_erased, t_cut_short, mend=lambda: (clean(K, K2),
                                                       make_image()))
        finally:
            rid()
            for dst in mounts:
                sudo("umount", "-l", dst)


if __name__ == "__main__":
    run("the disks given to a kvm", sub_kvm_disks)
