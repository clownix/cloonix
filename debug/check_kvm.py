#!/usr/bin/env python3
"""check_kvm - cloonix-kvm whole on a host with no kvm: kvm_fake.c plays
/dev/kvm and a guest of a few lines. Its start, its disk, its orders, a save, a
reset, its screen, keys and mouse as the pages of vnc.py see them; and what is
left to a program that would have got hold of it: no file of the user, no other
process, no socket. Builds in /tmp."""
import glob
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time

import check_disk
import flowprof
import vnc

HERE = os.path.dirname(os.path.abspath(__file__))
CLOONSRC = os.path.join(HERE, "..", "cloonix", "cloonsrc")
WRONG, DONE = [], [0]


def good(what, said, want):
    DONE[0] += 1
    if said != want:
        WRONG.append(what)
        print("check_kvm: %s: NOT SO, %r for %r" % (what, said, want))


class Lines:
    """what comes by a pipe or a socket, line by line, each waited 20 s"""

    def __init__(self, read):
        self.read, self.rest = read, b""

    def line(self):
        end = time.time() + 20
        while b"\n" not in self.rest and time.time() < end:
            try:
                more = self.read()
            except (BlockingIOError, socket.timeout):
                more = None
            if more == b"":
                return "<end>"
            if more is None:
                time.sleep(0.01)
            self.rest += more or b""
        got, _, self.rest = self.rest.partition(b"\n")
        return got.decode(errors="replace") or "<nothing in 20 s>"


def build(top, *more):
    exe = os.path.join(top, "cloonix-kvm")
    subprocess.run(["gcc", *more, "-O2", "-Wall", "-Wextra",
                    "-Wno-format-truncation", "-pthread",
                    # what goes wrong here is on purpose: not in the syslog
                    '-DLOG_SOCK="/none"',
                    "-I" + os.path.join(CLOONSRC, "glob_include"),
                    "-I" + os.path.join(CLOONSRC, "kvm", "src"),
                    "-Wl,--wrap=open,--wrap=ioctl,--wrap=mmap", "-o", exe,
                    os.path.join(HERE, "kvm_fake.c")]
                   + glob.glob(os.path.join(CLOONSRC, "kvm", "src", "*.c")),
                   check=True)
    return exe


# what the thief says, with landlock in this linux and without
NO, NOT_READ = "Operation not permitted", "Permission denied"
THIEF = [("reads a key", NOT_READ), ("writes in a key", NO),
         ("empties a key", NO), ("removes a key", NO),
         ("puts another in its place", NO), ("makes it open to all", NO),
         ("lists a directory", NO), ("looks in the system", "DONE"),
         ("the calls of the libc of alpine", "DONE"),
         ("a socket", NO), ("calls the bus of the user", NO),
         ("signals another process", NO), ("holds another process", NO),
         ("a process of its own", NO), ("root again", NO)]


SAID = ("is refused to its", "laid out of the memory", "a triple fault",
        "kvm exit 0", "its screen is looked at by 4 already",
        "its screen: a page said 99, not known",
        "colors of 32 bits only, 16 asked", "an order too long",
        "an order that is none: alone", " who give orders",
        "a write of sector 99999999 refused",
        "its keyboard: 1024 events not read by the guest, one lost")


class Drawn:
    """A picture of the guest in two pieces of its memory, cut in a line, and
    what it holds."""

    def __init__(self, ask, wide, high, at=0x4000000):
        self.ask, self.wide, self.high = ask, wide, high
        self.len = 4 * wide * high
        self.cut = 4 * (wide * (high // 4) + wide // 3)
        self.at, self.px = at, bytearray(self.len)

    def pieces(self):
        return struct.pack("<IQIIQII", 2, self.at, self.cut, 0,
                           self.at + 0x800000, self.len - self.cut, 0)

    def paint(self, x, y, n, rows, color, step=0):
        row, first = self.high // 4, max(0, min(n, self.wide // 3 - x))
        for y1, y2, skip, nb in (
                (y, min(y + rows, row), 0, n),
                (max(y, row), min(y + rows, row + 1), 0, first),
                (max(y, row), min(y + rows, row + 1), first, n - first),
                (max(y, row + 1), y + rows, 0, n)):
            if y1 >= y2 or not nb:
                continue
            off = 4 * (y1 * self.wide + x + skip)
            at = self.at + off + (off >= self.cut) * (0x800000 - self.cut)
            c = color + step * ((y1 - y) * n + skip)
            self.ask("paint %x %d %d %d %x %d" % (at, nb, y2 - y1,
                                                  4 * self.wide, c, step))
            for i in range(y2 - y1):
                to = off + 4 * i * self.wide
                self.px[to:to + 4 * nb] = struct.pack("<%dI" % nb, *(
                    c + step * (i * n + k) for k in range(nb)))


def head(kind, fence=0):
    return struct.pack("<IIQII", kind, bool(fence), fence, 0, 0)


def screen(ask, path, life):
    """the display, driven as linux does, and the pages that look at it"""
    def gpu(what, data, want="1100", queue=0, fence=0):
        good("%s, %s" % (life, what), ask("gpu %d %s" % (queue, data.hex())),
             "gpu 0, fence 0, 0 bytes" if queue else "gpu %s, fence %d, %d "
             "bytes" % (want, fence, 408 if want == "1101" else 24))

    def shown(num, x, y, w, h, want="1100"):
        gpu("the picture %d shown" % num, head(0x103) + struct.pack(
            "<6I", x, y, w, h, 0, num), want)

    def flush(num=1):
        gpu("a flush", head(0x104, 77) + struct.pack("<6I", 0, 0, 4096, 4096,
                                                     num, 0), fence=77)

    def page(asks=vnc.ALL):
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(20)
        s.connect(path)
        return vnc.Page(s, asks)

    def sees(who, p, px, want=None):
        got = p.update()
        good("%s, the picture of %s" % (life, who), bytes(p.px) == bytes(px),
             True)
        if want is not None:
            good("%s, what is sent to %s" % (life, who), got, want)
        return got

    def closed(what, p):
        try:
            p.take(1 << 20)
            good("%s, %s" % (life, what), "read", "closed")
        except (EOFError, ConnectionError):
            good("%s, %s" % (life, what), "closed", "closed")

    good(life + ", its screen", ask("screen"),
         "a display, a keyboard and a tablet")
    a = page()
    good(life + ", a page welcomed", (a.hello, a.security, a.result, a.name,
                                      a.wide, a.high),
         (b"RFB 003.008\n", b"\1\1", bytes(4), "vm1", 1280, 800))
    a.ask(True)
    got = sees("a page at once", a, bytes(4 * 1280 * 800))
    good(life + ", its keys and its cursor", [g[0] for g in got[:3]],
         [vnc.KEYS, vnc.CURSOR, vnc.HEXTILE])
    gpu("what it is asked", head(0x100, 5), "1101", fence=5)
    pic = Drawn(ask, 640, 400)
    made = head(0x101) + struct.pack("<4I", 1, 1, 640, 400)
    gpu("a picture", made)
    gpu("the same once more", made, "1200")
    gpu("a picture too wide", head(0x101) + struct.pack(
        "<4I", 2, 1, 4097, 400), "1200")
    gpu("its memory", head(0x106) + struct.pack("<I", 1) + pic.pieces())
    gpu("its memory twice", head(0x106) + struct.pack("<I", 1) + pic.pieces(),
        "1200")
    gpu("a command not known", head(0x1FF), "1200")
    shown(1, 0, 0, 641, 400, "1200")
    shown(9, 0, 0, 640, 400, "1200")
    pic.paint(0, 0, 640, 400, 0x204060)
    pic.paint(30, 90, 500, 21, 0xFF8001)
    pic.paint(40, 200, 33, 30, 0x10, 7)
    for i in range(8):
        pic.paint(300 + 4 * i, 300 + i, 2, 1, 0xFFFFFF)
    shown(1, 0, 0, 640, 400)
    flush()
    a.ask()
    got = sees("a page then", a, pic.px)
    good(life + ", the size told", (got[0], a.wide, a.high),
         ((vnc.SIZE, 0, 0, 640, 400), 640, 400))
    good(life + ", the kinds of its tiles", {k & 27 for k in a.kinds} >=
         {0, 1, 2, 24}, True)
    # drawn again the same, then a dot: the tile of the dot alone goes
    flush()
    a.ask()
    pic.paint(100, 50, 3, 3, 0xFF)
    flush()
    sees("a page, a dot more", a, pic.px, [(vnc.HEXTILE, 96, 48, 16, 16)])
    # one that takes no tile, its colors the other way round
    b = page(())
    b.colors(0, 8, 16)
    b.ask(True)
    b.update()
    good(life + ", its colors as asked", (b.wide, b.at(0, 0), b.at(40, 95)),
         (640, b"\x20\x40\x60\0", b"\xff\x80\1\0"))
    # a part of the picture
    shown(1, 100, 80, 320, 240)
    a.ask()
    a.update()
    part = b"".join(bytes(pic.px[4 * ((80 + y) * 640 + 100):][:4 * 320])
                    for y in range(240))
    good(life + ", a part of it shown", (a.wide, a.high, bytes(a.px) == part),
         (320, 240, True))
    # a pointer
    gpu("the picture of a pointer", head(0x101) + struct.pack(
        "<4I", 3, 1, 64, 64))
    tip = Drawn(ask, 64, 64, 0x5000000)
    tip.paint(0, 0, 64, 64, 0xFF010203, 1)
    gpu("its memory", head(0x106) + struct.pack("<I", 3) + tip.pieces())
    gpu("a pointer", head(0x300) + struct.pack("<8I", 0, 0, 0, 0, 3, 5, 6, 0),
        queue=1)
    a.ask()
    a.update()
    good(life + ", the pointer", (a.cursor[:2], a.cursor[2][:8]),
         ((5, 6), b"\1\2\3\xff\1\2\4\xff"))
    # the keys: a, the arrow up, one that no keyboard has; what is pasted
    # before it goes nowhere
    a.sock.sendall(b"\6\0\0\0" + struct.pack(">I", 3000) + b"x" * 3000)
    for scan in 0x1E, 0xC8, 0xFF:
        a.key(scan, 1)
        a.key(scan, 0)
    good(life + ", the keys typed", ask("typed 0 4"),
         "typed 1:30:1; 1:30:0; 1:103:1; 1:103:0;")
    a.mouse(0, 0, 0)
    a.mouse(1, 319, 239)
    a.mouse(8, 319, 0)
    good(life + ", the mouse", ask("typed 1 3"), "typed 3:0:0 3:1:0; "
         "3:0:32767 3:1:32767 1:272:1; 3:0:32767 3:1:0 1:272:0 2:8:1;")
    # five at once, and those that are no page
    more = [page(), page()]
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(20)
        s.connect(path)
        good(life + ", a fifth page", s.recv(12), b"")
    more[0].sock.sendall(b"\x63" + bytes(20))
    closed("a page that says what is not known", more[0])
    more[1].sock.sendall(b"\0\0\0\0\x10" + bytes(15))
    closed("a page of 16 bits", more[1])
    # its memory taken back, then the picture itself
    shown(1, 0, 0, 640, 400)
    gpu("its memory taken back", head(0x107) + struct.pack("<2I", 1, 0))
    flush()
    b.ask(True)
    b.update()
    good(life + ", then it is black", any(b.px), False)
    gpu("the picture gone", head(0x102) + struct.pack("<2I", 1, 0))
    a.ask()
    sees("a page of no picture", a, bytes(4 * 1280 * 800))
    # more keys than a guest that hangs reads
    for i in range(600):
        a.key(0x1E, i & 1)
    a.ask(True)
    a.update()
    return a, b


def main():
    os.environ["PATH"] += ":/usr/sbin:/sbin"
    with tempfile.TemporaryDirectory(prefix="check_kvm_") as top:
        exe = build(top)
        disk = check_disk.image(top, "disk", {
            "/boot/grub/grub.cfg": check_disk.MENU
            % "\tlinux /boot/vm root=x\n\tinitrd /boot/ini"}, "/boot")
        at = {n: os.path.join(top, n) for n in (
            "vm1_order", "vm1_stats", "port", "screen", "log", "pid", "key",
            "new")}
        with open(at["key"], "w") as f:
            f.write("a key of the user\n")
        vm = subprocess.Popen(
            [exe, "vm1", "mem=128", "cpus=2", "disk=" + disk,
             "port=net.cloon.0," + at["port"], "order=" + at["vm1_order"],
             "screen=" + at["screen"], "log=" + at["log"], "pid=" + at["pid"],
             "eth=tap0,02:00:00:00:00:01"], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, env=dict(os.environ, KVM_FAKE_HOME=top,
                                             CLOONIX_NET="check"))
        os.set_blocking(vm.stdout.fileno(), False)
        serial = Lines(lambda: os.read(vm.stdout.fileno(), 4096))

        def ask(word):
            vm.stdin.write((word + "\n").encode())
            vm.stdin.flush()
            return serial.line()

        try:
            started = "disk: 00 at its first bytes, 7 after a write of 7"
            others = "randomness: 64 bytes, the order of an eth: 0"
            good("a start", serial.line(), started)
            good("its other devices", serial.line(), others)
            order = socket.socket(socket.AF_UNIX)
            order.connect(at["vm1_order"])
            order.settimeout(20)
            told = Lines(lambda: order.recv(4096))

            def order_of(line):
                order.sendall((line + "\n").encode())
                return told.line().replace(top, "")

            fds = []
            for life in ("the first life", "after a reset"):
                said = [ask("try")] + [serial.line() for _ in THIEF[1:]]
                for (what, want), line in zip(THIEF, said):
                    good("%s, a thief %s" % (life, what), line,
                         "%s: %s" % (what, want))
                good(life + ", hello", order_of("1 hello"), "1 ok")
                for what, line, want in (
                        ("an order that is none", "9 dance", "9 ko no such "
                         "order: dance"),
                        ("an eth that is not", "9 link 7 down",
                         "9 ko eth7: No such device")):
                    good(life + ", " + what, order_of(line), want)
                for what, line, want in (
                        ("the name of the disk", "8 0 0", "0, disk0"),
                        ("what was written there", "0 2048 0", "0, 7"),
                        ("its place given back", "11 2048 8", "0, 0"),
                        ("nothing there then", "0 2048 0", "0, 0"),
                        ("zeros asked", "13 2056 8", "0, 8"),
                        ("a request that is none", "99 0 0", "2, 0"),
                        ("a read after its end", "0 99999999 0", "0, 0"),
                        ("zeros after its end", "13 99999999 8", "1, 255")):
                    good(life + ", " + what, ask("blk " + line),
                         "status " + want)
                good(life + ", its serial line", ask("uart"),
                     "uart 5a 90 k, divisor 1")
                fds.append(len(os.listdir("/proc/%d/fd" % vm.pid)))
                good(life + ", link", order_of("2 link 0 down"), "2 ok")
                good(life + ", a save", order_of("3 save " + at["new"]), "3 ok")
                pages = screen(ask, at["screen"], life)
                r = subprocess.run([exe, "copy", at["new"], at["new"] + "2"],
                                   text=True, capture_output=True)
                good(life + ", the save read again", r.stderr, "")
                half = at["new"] + "_half"
                for part in 0.3, 0.6, 0.9:
                    # as one whose download stopped
                    with open(at["new"] + "2", "rb") as f, \
                            open(half, "wb") as g:
                        n = int(os.path.getsize(f.name) * part)
                        g.write(f.read(n))
                    r = subprocess.run([exe, "copy", half, half + "2"],
                                       text=True, capture_output=True)
                    good(life + ", %d %% of an image" % (100 * part),
                         r.stderr.replace(top, ""), "cloonix-kvm: /new_half: "
                         "its file is cut short, 0 MB of it are there: copy "
                         "it again\n")
                good(life + ", a save on a file that is there",
                     order_of("4 save " + at["key"]), "4 ko /key: File exists")
                good(life + ", a save in no directory",
                     order_of("5 save %s/no/new" % top),
                     "5 ko /no/new: No such file or directory")
                cut = at["new"] + "3"
                for kb in 60, 300:
                    # as nfs, that has no file without a name, and full
                    r = subprocess.run(
                        ["bash", "-c", "trap '' XFSZ; ulimit -f %d; exec %s "
                         "copy %s %s" % (kb, exe, at["new"] + "2", cut)],
                        text=True, capture_output=True,
                        env=dict(os.environ, KVM_FAKE_NO_TMPFILE="1"))
                    good(life + ", a copy with room for %d KB" % kb,
                         (r.stderr.replace(top, ""), os.path.getsize(cut)),
                         ("cloonix-kvm: /new3: File too large, an empty file "
                          "is left there\n", 0))
                    os.unlink(cut)
                os.unlink(at["new"])
                os.unlink(at["new"] + "2")
                good(life + ", a queue laid out of the memory", ask("crash"),
                     "a queue laid out of the memory: -1")
                time.sleep(1.5)
                n = flowprof.kvm_counts(at["vm1_stats"])
                good(life + ", its counters", [n["disk0_q0"][k] for k in (
                    "chains", "from_guest", "to_guest")] + [
                        k in n[who] for who, k in (
                            ("kvm", "vm1"), ("cpu0", "io"), ("cpu1", "io"),
                            ("boot", "kernel_ms"), ("boot", "run_ms"),
                            ("port1", "reads"), ("all", "at_ms"))],
                     [11, 4096, 6 * 4097 + 5] + 7 * [True])
                good(life + ", said in words",
                     "exits a second" in flowprof.kvms_text(
                         {"vm1": {"all": {"at_ms": n["all"]["at_ms"] - 1}}},
                         {"vm1": n}), True)
                if life == "the first life":
                    # its image erased under it: it starts again all the same
                    os.unlink(disk)
                    good("a reset", ask("reset"), started)
                    good("its other devices then", serial.line(), others)
                    good("a reset told", told.line(), "event reset")
                    for page in pages:
                        try:
                            page.take(1)
                        except (EOFError, ConnectionError):
                            page = None
                        good("the pages of before, closed", page, None)
            good("the files open in each life", fds[1] - fds[0], 0)
            for what in "keyboard reset", "system reset", "triple":
                good("a " + what, ask(what), started)
                good("its other devices again", serial.line(), others)
                good("a %s told" % what, told.line(), "event reset")
            # those who give orders: one who talks too long, too many
            crowd = [socket.socket(socket.AF_UNIX) for _ in range(12)]
            for i, s in enumerate(crowd):
                s.connect(at["vm1_order"])
                s.settimeout(20)
                if i < 2:
                    s.sendall(b"alone\n" if i else b"x" * 20000)
                if i in (0, len(crowd) - 1):
                    try:
                        good("one who is sent away", s.recv(9), b"")
                    except ConnectionError:
                        pass
            for s in crowd:
                s.close()
            good("an order after them", order_of("5 hello"), "5 ok")
            vm.stdin.write(b"off\n")
            vm.stdin.flush()
            good("an off", told.line(), "event off")
            good("its status", vm.wait(timeout=20), 0)
            good("its counters then", flowprof.kvm_counts(at["vm1_stats"]), {})
        finally:
            vm.kill()
            with open(at["log"]) as f:
                log = f.read()
            if WRONG:
                print("the end of its log:\n" + log[-1500:])
        with open(at["key"]) as f:
            good("the key", f.read(), "a key of the user\n")
        # each refusal is told, those of landlock are plain errors
        good("the refusals told", log.count("is refused to its cloonix-kvm") > 20,
             True)
        good("where its cpu was", log.count(
            "cpu 0: a triple fault, the machine starts again: rip 0x"), 1)
        for what in SAID[4:]:
            good("told: " + what, what in log, True)
        others = [ln for ln in log.splitlines()
                  if not any(what in ln for what in SAID)]
        good("nothing else told", others, [])
        # the last word of those that do not live
        disk = check_disk.image(top, "again", {
            "/boot/grub/grub.cfg": check_disk.MENU % "\tlinux /boot/vm"},
            "/boot")
        for what, args, word in (
                ("a cpu that kvm does not manage", ["mem=64", "disk=" + disk],
                 "cpu 0: an internal error of kvm, 1: 29"),
                ("16 MB", ["mem=16", "disk=" + disk], "at least 32 MB"),
                ("300 cpus", ["mem=64", "cpus=300", "disk=" + disk],
                 "255 cpus at most"),
                ("no disk", ["mem=64", "port=a,%s/b" % top], "no disk"),
                ("a disk that is not there", ["mem=64", "disk=" + disk + "x"],
                 "No such file")):
            r = subprocess.run([exe, "vm1", *args], input="broken\n", text=True,
                               capture_output=True, timeout=60)
            good(what, (r.returncode, word in r.stderr), (255, True))
    if WRONG:
        print("check_kvm: %d of %d NOT RIGHT" % (len(WRONG), DONE[0]))
        return 1
    print("check_kvm: a machine played is right in its %d points" % DONE[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
