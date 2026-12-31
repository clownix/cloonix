#!/usr/bin/env python3
"""check_disk - what cloonix-kvm does of a disk, with no kvm nor net: a disk
of the host that fills up, a host that stops, a disk in use by another
machine, the menus of the distributions. Builds disk_check.c in /tmp."""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "cloonix", "cloonsrc", "kvm", "src")
WRONG = []
DONE = [0]

MENU = """set default=0
if [ x$feature = xy ]; then
  menuentry_id_option="--id"
fi
menuentry 'One' --class gnu-linux {
\tload_video
%s
}
menuentry 'Two' {
\tlinux /boot/other
}
"""
# what grub-mkconfig of debian writes, its default an id, a title or a number
DEBIAN = """if [ -s $prefix/grubenv ]; then
  set have_grubenv=true
  load_env
fi
if [ "${next_entry}" ] ; then
   set default="${next_entry}"
   set next_entry=
   set boot_once=true
else
   set default="%s"
fi
function savedefault {
  if [ -z "${boot_once}" ]; then
    save_env saved_entry
  fi
}
menuentry 'Debian' --class debian $menuentry_id_option 'simple-1' {
\tlinux /vm root=UUID=1 first
\tinitrd /ini
}
submenu 'Advanced options' $menuentry_id_option 'advanced-1' {
\tmenuentry 'Debian, 6.12' --class debian $menuentry_id_option '6.12-1' {
\t\tlinux /vm root=UUID=1 new
\t}
\tmenuentry 'Debian, 6.1' --class debian $menuentry_id_option '6.1-1' {
\t\tlinux /vm root=UUID=1 old
\t}
}
menuentry 'Memory test' $menuentry_id_option 'memtest' {
\tlinux /vm memtest
}
"""


def env(line):
    """a grubenv: 1024 bytes"""
    return ("# GRUB Environment Block\n%s\n" % line).ljust(1024, "#")


class Link(str):
    """a symbolic link, where it leads"""


# in the blocks of an ext2: those of the inode, of one and of two tables
LARGE = "".join("%d," % i for i in range(30000)) + "\0" * 200000 + "the end"

BLS = {"/grub2/grub.cfg": 'set default="${saved_entry}"\ninsmod blscfg\n'
                          "blscfg\n",
       "/loader/entries/ab-5.14.0-70.conf": "version 5.14.0-70\nlinux /vm\n"
       "initrd /ini $tuned_initrd\noptions root=UUID=1 old\n",
       "/loader/entries/ab-5.14.0-503.conf": "version 5.14.0-503\nlinux /vm\n"
       "options root=UUID=1 new\n"}
EL8 = {"/loader/entries/ab-4.18.conf": "version 4.18\nlinux /vm\ninitrd "
       "/ini $tuned_initrd\noptions $kernelopts $tuned_params\n"}

# the files of an image, the kernel line and the initrd it must start with
MENUS = (
    ("debian", {"/boot/grub/grub.cfg": MENU %
                "\tlinux\t/boot/vm root=UUID=1 ro  quiet $vt_handoff\n"
                "\tinitrd\t/boot/ini"}, "/boot", "root=UUID=1 ro quiet|INITRD"),
    ("arch, its microcode apart", {"/boot/grub/grub.cfg": MENU %
                "\tlinux\t/boot/vm root=UUID=1 rw\n"
                "\tinitrd\t/boot/intel.img /boot/amd.img /boot/ini"}, "/boot",
     "root=UUID=1 rw|INTEL...AMD.INITRD"),
    ("fedora, /boot a partition", {"/grub2/grub.cfg": MENU %
                "\tlinux\t($root)/vm root=UUID=1 ro\n"
                "\tinitrd\t($root)/ini $tuned_initrd"}, "",
     "root=UUID=1 ro|INITRD"),
    ("linux16", {"/grub2/grub.cfg": MENU %
                "\tlinux16 /vm root=UUID=1 ro\n\tinitrd16 /ini"}, "",
     "root=UUID=1 ro|INITRD"),
    ("linuxefi", {"/grub2/grub.cfg": MENU %
                "\tlinuxefi /vm root=UUID=1 ro\n\tinitrdefi /ini"}, "",
     "root=UUID=1 ro|INITRD"),
    ("the newest of the entries of rocky", {
        "/grub2/grub.cfg": "insmod blscfg\nblscfg\n",
        "/loader/entries/a-6.9.conf": "version 6.9\nlinux /old\n",
        "/loader/entries/a-6.12.conf": "version 6.12\nlinux /vm\ninitrd /ini "
        "$tuned_initrd\noptions root=UUID=1 ro $tuned_params\n"}, "",
     "root=UUID=1 ro|INITRD"),
    ("the saved entry, an id in a submenu", {
        "/grub/grub.cfg": DEBIAN % "${saved_entry}",
        "/grub/grubenv": env("saved_entry=advanced-1>6.1-1")}, "",
     "root=UUID=1 old|"),
    ("nothing saved", {"/grub/grub.cfg": DEBIAN % "${saved_entry}",
                       "/grub/grubenv": env("")}, "",
     "root=UUID=1 first|INITRD"),
    ("a default by numbers", {"/grub/grub.cfg": DEBIAN % "1>0"}, "",
     "root=UUID=1 new|"),
    ("a default by its title", {"/grub/grub.cfg": DEBIAN % "Memory test"}, "",
     "memtest|"),
    ("a default that is not there", {"/grub/grub.cfg": DEBIAN % "1>7"}, "",
     'WARNING /grub/grub.cfg: its default entry "1>7" is not found, the first '
     "is started\nroot=UUID=1 first|INITRD"),
    ("the saved one of the entries of rocky", dict(BLS, **{
        "/grub2/grubenv": env("saved_entry=ab-5.14.0-70")}), "",
     "root=UUID=1 old|INITRD"),
    ("the newest of them", BLS, "", "root=UUID=1 new|"),
    ("$kernelopts of el8", dict(EL8, **{
        "/grub2/grub.cfg": "blscfg\n",
        "/grub2/grubenv": env("kernelopts=root=UUID=1 ro console=ttyS0 ")}),
     "", "root=UUID=1 ro console=ttyS0 |INITRD"),
    ("$kernelopts, no grubenv", dict(EL8, **{
        "/grub2/grub.cfg": 'if [ -z "${kernelopts}" ]; then\n  set '
        'kernelopts="root=UUID=1 ro "\nfi\nblscfg\n'}), "",
     "root=UUID=1 ro|INITRD"),
    ("no initrd", {"/grub2/grub.cfg": MENU % "\tlinux /vm root=/dev/vda1"},
     "", "root=/dev/vda1|"),
    ("an initrd that is not there", {"/grub2/grub.cfg": MENU %
                "\tlinux /vm root=/dev/vda1\n\tinitrd /ini /lost"}, "",
     "ERROR /grub2/grub.cfg of its image names an initrd /lost that is not "
     "there"),
    ("links, one from the root", {"/boot/grub/grub.cfg": MENU %
                "\tlinux /vmlinuz root=/dev/vda1\n\tinitrd /last/ini",
                "/vmlinuz": Link("boot/old/../vm"), "/boot/old/x": "",
                "/last": Link("/boot/now"), "/boot/now": Link(".")}, "/boot",
     "root=/dev/vda1|INITRD"),
    ("a link to itself", {"/grub2/grub.cfg": MENU %
                "\tlinux /vm root=/dev/vda1\n\tinitrd /loop",
                "/loop": Link("loop")}, "",
     "ERROR /grub2/grub.cfg of its image names an initrd /loop that is not "
     "there"),
    ("a kernel that is none", {"/grub2/grub.cfg": MENU % "\tlinux /text",
                               "/text": "x" * 9000}, "",
     "ERROR its kernel is not a linux of x86"),
    ("no linux at all", {"/etc/x": ""}, "",
     "ERROR no linux to start in its image: 1 ext4 or vfat seen in 1 places, "
     "no /boot/grub/grub.cfg nor /boot/loader/entries with one"),
    ("an ext2, blocks of 1 KB, a large initrd with a hole", {
        "/grub2/grub.cfg": MENU % "\tlinux /vm root=/dev/vda1\n\tinitrd /large",
        "/large": LARGE.encode()}, "",
     "root=/dev/vda1|" + LARGE.replace("\0", "."), ["-t", "ext2", "-b", "1024"]),
)
# the efi partition of a systemd-boot, what mkfs.vfat is given
ARCH = {"/loader/entries/arch.conf": "title Arch Linux\nlinux /vm\n"
        "initrd /intel.img\ninitrd /ini\noptions root=UUID=1 rw\n",
        "/loader/entries/arch-fallback.conf": "linux /vm\ninitrd /ini\n"
        "options root=UUID=1 fallback\n",
        "/loader/entries/2026-12-26_linux-lts-with-a-name-that-is-long.conf":
        "linux   /a-directory-of-its-own/LINUX\noptions root=UUID=1 lts\n",
        "/a-directory-of-its-own/linux": None}
VFATS = (
    ("systemd-boot, no default", ["-F", "16"], ARCH,
     "root=UUID=1 rw|INTEL...INITRD"),
    ("systemd-boot, its default", ["-F", "32", "-s", "1"], dict(ARCH, **{
        "/loader/loader.conf": "timeout 3\ndefault  2026*\n"}),
     "root=UUID=1 lts|"),
    ("systemd-boot, a fallback asked", ["-F", "12"], dict(ARCH, **{
        "/loader/loader.conf": "#default no\ndefault arch-fallback.conf\n"}),
     "root=UUID=1 fallback|INITRD"),
)


def good(what, said, want):
    DONE[0] += 1
    if said != want:
        WRONG.append(what)
        print("check_disk: %s: NOT SO, %r for %r" % (what, said, want))


def kernel():
    """the header of a linux, nothing behind it"""
    k = bytearray(0x3000)
    for at, fmt, v in ((0x1f1, "B", 4), (0x201, "B", 0x6a), (0x206, "H", 0x20f),
                       (0x22c, "I", 0x7fffffff), (0x236, "H", 0x7f),
                       (0x258, "Q", 0x1000000), (0x260, "I", 0x4000)):
        struct.pack_into("<" + fmt, k, at, v)
    k[0x202:0x206] = b"HdrS"
    return bytes(k)


def vfat_made(img, bits, tree):
    """What mkfs.vfat and mcopy write, where they are not: a vfat of that many
    bits of the directory tree, a cluster of one sector out of three, a name
    erased and a label before the files."""
    secs, per = {12: (4000, 1), 16: (32768, 4), 32: (32768, 1)}[bits]
    head, fat_len = 32 if bits == 32 else 1, secs * 4 // 512 + 1
    root_len = 0 if bits == 32 else 512
    data = (head + 2 * fat_len) * 512 + root_len * 32
    table, body, free = {}, {}, [3]
    end = (1 << bits) - 8 & 0x0FFFFFFF

    def put(what):
        """in clusters far from each other; the first one"""
        nb = max(1, -(-len(what) // (512 * per)))
        chain = [free[0] + 3 * i for i in range(nb)]
        free[0] += 3 * nb
        for i, c in enumerate(chain):
            table[c] = chain[i + 1] if i + 1 < nb else end
            body[c] = what[i * 512 * per:(i + 1) * 512 * per]
        return chain[0]

    def entries(where, up):
        out = b"" if up else (
            b"\xe5LD     TXT\x20" + bytes(20) +
            b"A LABEL    \x08" + bytes(20))
        for i, name in enumerate(sorted(os.listdir(where))):
            path = os.path.join(where, name)
            if os.path.isdir(path):
                first, size, kind = put(entries(path, 1)), 0, 0x10
            else:
                with open(path, "rb") as f:
                    what = f.read()
                first, size, kind = put(what) if what else 0, len(what), 0x20
            stem, dot, ext = name.upper().partition(".")
            short = (stem.ljust(8) + ext.ljust(3)).encode()
            if len(stem) > 8 or len(ext) > 3:
                short = (b"A~%d" % i).ljust(11)
                wide = name.encode("utf-16-le") + b"\0\0"
                wide = wide.ljust(-(-len(wide) // 26) * 26, b"\xff")
                nb = len(wide) // 26
                for k in range(nb, 0, -1):
                    w = wide[26 * (k - 1):26 * k]
                    out += bytes([k | 0x40 * (k == nb)]) + w[:10] + \
                        b"\x0f\0\0" + w[10:22] + b"\0\0" + w[22:]
            out += short + bytes([kind]) + bytes(8) + struct.pack(
                "<H4xHI", first >> 16, first & 0xFFFF, size)
        return out

    root = entries(tree, 0)
    if bits == 32:
        root_at = put(root)
    fat = bytearray(fat_len * 512)
    for c, v in table.items():
        if bits == 12:
            old = struct.unpack_from("<H", fat, c + c // 2)[0]
            v = old & 0x0F | v << 4 if c & 1 else old & 0xF000 | v
            struct.pack_into("<H", fat, c + c // 2, v)
        else:
            struct.pack_into("<H" if bits == 16 else "<I", fat, c * bits // 8, v)
    boot = bytearray(512)
    struct.pack_into("<HBHBHHBHHHII", boot, 11, 512, per, head, 2, root_len,
                     0 if secs > 32767 else secs, 0xF8,
                     0 if bits == 32 else fat_len, 32, 64, 0,
                     secs if secs > 32767 else 0)
    if bits == 32:
        struct.pack_into("<IIIHH", boot, 36, fat_len, 0, root_at, 1, 6)
    kind = b"FAT%d   " % bits
    boot[(82 if bits == 32 else 54):(90 if bits == 32 else 62)] = kind
    boot[510:] = b"\x55\xaa"
    with open(img, "r+b") as f:
        for at, what in [(0, boot), (head * 512, fat),
                         ((head + fat_len) * 512, fat)] + (
                [] if bits == 32 else [(data - root_len * 32, root)]) + [
                (data + (c - 2) * 512 * per, w) for c, w in body.items()]:
            f.seek(at)
            f.write(what)


def parted(img, gpt):
    """the same in the second partition of a disk, the first one of nobody"""
    disk, at = img + ".disk", (2048, 4096)
    table = bytearray(2048 * 512)
    table[510:512] = b"\x55\xaa"
    if gpt:
        struct.pack_into("<8s64xQII", table, 512, b"EFI PART", 2, 4, 128)
    for i, start in enumerate(at):
        if gpt:
            struct.pack_into("<16s16xQQ", table, 1024 + 128 * i,
                             b"a kind of linux.", start, start + 2047)
        else:
            struct.pack_into("<4xB3xII", table, 446 + 16 * i, 0x83, start, 2048)
    with open(img, "rb") as f, open(disk, "wb") as g:
        g.write(table)
        g.seek(at[1] * 512)
        g.write(f.read())
    return disk


def image(top, name, files, at, vfat=None, ext=()):
    """an ext4 with these files, or a vfat"""
    tree, img = os.path.join(top, name), os.path.join(top, name + ".img")
    files = dict(files)
    files.update({at + "/vm": kernel(), at + "/ini": b"INITRD",
                  at + "/intel.img": b"INTEL", at + "/amd.img": b"AMD"})
    for path, txt in files.items():
        txt = kernel() if txt is None else txt
        os.makedirs(os.path.dirname(tree + path), exist_ok=True)
        if isinstance(txt, Link):
            os.symlink(txt, tree + path)
            continue
        with open(tree + path, "wb") as f:
            if isinstance(txt, int):
                f.truncate(txt)
                continue
            txt = txt if isinstance(txt, bytes) else txt.encode()
            f.truncate(len(txt))
            for i in range(0, len(txt), 4096):
                # a hole where it is zeros
                if any(txt[i:i + 4096]):
                    f.seek(i)
                    f.write(txt[i:i + 4096])
    with open(img, "wb") as f:
        f.truncate(16 << 20)
    if vfat and not (shutil.which("mkfs.vfat") and shutil.which("mcopy")):
        vfat_made(img, int(vfat[1]), tree)
    elif vfat:
        subprocess.run(["mkfs.vfat"] + vfat + [img], check=True,
                       capture_output=True)
        subprocess.run(["mcopy", "-s", "-i", img]
                       + [os.path.join(tree, d) for d in os.listdir(tree)]
                       + ["::/"], check=True)
    else:
        subprocess.run(["mkfs.ext4", "-q", "-F", *ext, "-d", tree, img],
                       check=True)
    return img


def qcow2(path, under="", size=1 << 20, l1=1):
    """the header of a qcow2, and the name of what lies under it"""
    h = bytearray(4096)
    struct.pack_into(">4sIQIIQIIQQI", h, 0, b"QFI\xfb", 2,
                     1024 if under else 0, len(under), 16, size, 0, l1, 2048,
                     3072, 1)
    h[1024:1024 + len(under)] = under.encode()
    with open(path, "wb") as f:
        f.write(h)
    return path


def names(top, says):
    """An image somebody gave names what lies under it, and says how large its
    tables are: neither a file of the user nor the memory of the host."""
    img = os.path.join(top, "given.qcow2")
    for what, txt, ok in (
            ("a key of the user", b"-----BEGIN KEY-----\n" * 200, False),
            ("a text of 512 bytes", b"secret\n\n" * 64, False),
            ("a disk with partitions", bytes(510) + b"\x55\xaa", True),
            ("a disk of one ext4", b"x" * 1080 + b"\x53\xef" + bytes(99), True),
            ("a blank disk", bytes(8192), True)):
        under = os.path.join(top, "under")
        with open(under, "wb") as f:
            f.write(txt)
        good("an image given names under it %s" % what,
             says("open", qcow2(img, under)).replace(under, "it"), "opened"
             if ok else "it: named by the image over it, it is no disk")
    good("an image given names under it a pipe of the user, and nobody waits",
         says("open", qcow2(img, "fifo", l1=os.mkfifo(top + "/fifo") or 1))
         .replace(top, ""),
         "/fifo: Illegal seek")
    for l1 in (1 << 22) + 1, (1 << 32) - 1:
        good("an image given of %d tables" % l1, says("open", qcow2(img, l1=l1))
             .replace(img, "it"),
             "it: its tables are too large for the memory of this host")
    good("a grub.cfg that names one large initrd 60 times",
         says("menu", image(top, "many", {
             "/boot/grub/grub.cfg": MENU % ("\tlinux /vm\n\tinitrd"
                                            + " /large" * 60),
             "/large": 40 << 20}, "")),
         "ERROR its initrd of 80 MB does not hold in its memory, ram= larger")


def endless(top):
    """an ext4 whose kernel is a tree of extents six blocks deep, each block
    full of entries that name the next one: 340 ^ 6 reads"""
    img = image(top, "endless", {"/boot/grub/grub.cfg": MENU % "\tlinux /vm",
                                 "/chain": b"x" * 65536}, "")

    def ask(what):
        return subprocess.run(["debugfs", "-R", what, img], text=True,
                              capture_output=True, check=True).stdout
    with open(img, "r+b") as f:
        f.seek(1048)
        bs = 1024 << struct.unpack("<I", f.read(4))[0]
        nb, blocks = (bs - 12) // 12, ask("blocks /chain").split()[:6]
        words = ask("imap /vm").replace(",", "").split()
        f.seek(int(words[-3]) * bs + int(words[-1], 16) + 40)
        f.write(struct.pack("<HHHHIIIHH", 0xF30A, 1, 4, 6, 0, 0,
                            int(blocks[0]), 0, 0))
        for i, b in enumerate(blocks):
            f.seek(int(b) * bs)
            f.write(struct.pack("<HHHHI", 0xF30A, nb, nb, 5 - i, 0) + nb * (
                struct.pack("<IIHH", 0, int(blocks[i + 1]), 0, 0) if i < 5
                else struct.pack("<IHHI", 0, 1, 0, int(b))))
    return img


def packed(raw, path):
    """a disk of 4 MB of compressed clusters, each way a deflate has: stored,
    fixed codes, codes alone, near and far copies; its raw with it"""
    disk, body, table = b"", b"", []
    words = open(__file__, "rb").read()
    ways = [(0, 0), (1, 0), (6, 0), (9, 0), (9, zlib.Z_FIXED),
            (6, zlib.Z_HUFFMAN_ONLY), (6, zlib.Z_RLE)]
    whats = [b"a", b"abc", b"abcdefg", b"12345678", words,
             os.urandom(3000), b"".join(b"%d," % (i * i) for i in range(9000))]
    for i in range(64):
        what = whats[i // 7 % 7][i % 5:] or b"z"
        one = (what * (65536 // len(what) + 1))[:65536]
        level, how = ways[i % 7]
        z = zlib.compressobj(level, zlib.DEFLATED, -12, 9, how)
        z = z.compress(one) + z.flush()
        at = 3 * 65536 + len(body)
        more = (at + len(z) - 1) // 512 - at // 512
        table.append(1 << 62 | more << 54 | at)
        disk, body = disk + one, body + z
    with open(raw, "wb") as f:
        f.write(disk)
    head = struct.pack(">IIQIIQIIQQIIQ", 0x514649fb, 2, 0, 0, 16, len(disk),
                       0, 1, 65536, 0, 0, 0, 0)
    with open(path, "wb") as f:
        for at, what in ((0, head), (65536, struct.pack(">Q", 2 * 65536)),
                         (2 * 65536, struct.pack(">64Q", *table)),
                         (3 * 65536, body + b"\0" * 512)):
            f.seek(at)
            f.write(what)


def main():
    os.environ["PATH"] += ":/usr/sbin:/sbin"
    with tempfile.TemporaryDirectory(prefix="check_disk_") as top:
        exe, raw = os.path.join(top, "disk_check"), os.path.join(top, "raw")
        subprocess.run(["gcc", "-O2", "-Wall", "-Wextra",
                        "-Wno-format-truncation", "-pthread", "-I" + SRC,
                        "-o", exe, os.path.join(HERE, "disk_check.c")]
                       + [os.path.join(SRC, f) for f in
                          ("ext4.c", "vfat.c", "inflate.c")], check=True)
        with open(raw, "wb") as f:
            f.truncate(16 << 20)

        def says(*args):
            r = subprocess.run([exe] + list(args), text=True,
                               capture_output=True, timeout=60)
            return r.stdout.strip() or "exit status %d" % r.returncode

        new = os.path.join(top, "disk.qcow2")
        good("a host with no room left ruins no disk", says("full", raw, new),
             "3 written, 3 read again")
        os.unlink(new)
        good("two places of a disk are never one after a host that stopped",
             says("cut", raw, new), "1 4 3")
        os.unlink(new)
        good("what lies under a disk is copied before it is left",
             says("order", raw, new), "synced with 5 in the file, no entry, "
             "then 5 around the byte")
        os.unlink(new)
        room = os.path.join(top, "room")
        os.mkdir(room)
        r = subprocess.run(["unshare", "-r", "-m", "sh", "-c",
                            "mount -t tmpfs -o size=2m t %s || exit 9; "
                            "%s room %s %s/disk" % (room, exe, raw, room)],
                           text=True, capture_output=True, timeout=60)
        if r.returncode in (1, 9):
            print("check_disk: no tmpfs of its own here, a full disk of the "
                  "host is not played: %s" % r.stderr.strip()[-100:])
        else:
            good("a guest waits for a host with no room",
                 [l for l in r.stdout.split("\n") if "WARNING" not in l][:2]
                 + [r.stdout.count("WARNING")],
                 ["3 tries, 0 refused, 40 right",
                  "a reset while it waits: 3 tries, 0 held", 3])
        said = says("held", raw, new)
        good("a disk has one machine that writes, or readers",
             said.replace(new, "it"),
             "it: another machine writes in it\nrefused, it: another machine "
             "has it\nrefused, opened, opened, opened")
        os.unlink(new)
        good("a guest gives back its clusters, none of the disk under",
             says("zero", raw, new), "11 0 0 0 15 5 0 5 3 back, 15 for the "
             "copy, 0 for the guest, 11 0 11, 8 under, whole")
        os.unlink(new)
        good("each copy of a disk being written is the disk of one instant",
             says("save", raw, new), "9 of 9, written meanwhile")
        packed(new + ".raw", new + ".z")
        good("a disk of compressed clusters is read whole by three at once",
             says("packed", new + ".raw", new + ".z"),
             "1115 read, 0 not right")
        names(top, says)
        good("a tree of extents with no end is left", says("menu",
             endless(top)), "ERROR what its image names would have more than "
             "256 MB read before its start")
        for i, (what, files, at, want, *ext) in enumerate(MENUS):
            good(what, says("menu", image(top, "m%d" % i, files, at, None,
                                          *ext)), want)
        for gpt in 0, 1:
            good("the partitions of a %s" % ("gpt" if gpt else "dos"), says(
                "menu", parted(os.path.join(top, "m0.img"), gpt)), MENUS[0][3])
        for i, (what, kind, files, want) in enumerate(VFATS):
            good(what, says("menu", image(top, "v%d" % i, files, "", kind)),
                 want)
    if WRONG:
        print("check_disk: %d of %d NOT RIGHT" % (len(WRONG), DONE[0]))
        return 1
    print("check_disk: the disks of cloonix-kvm right in their %d points"
          % DONE[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
