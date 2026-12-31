#!/usr/bin/env python3
"""sub_kvm_devices - the devices of cloonix-kvm as the linux of a guest drives
them, seen by who uses them, a kvm of KVM_ROOTFS.

  screen   its desktop by the web port, as novnc does: the first console of
           the guest painted red is red in the page; a second page opened
           beside it sees the same
  keys     an "a" and an arrow pressed in the page are those keys for the
           guest, pressed then released
  mouse    a click in the middle of the page is one there for the guest, the
           wheel turned is turned
  disk     64 MB written, erased and given back by fstrim: the file of its disk
           on the host has their place back; not in a toy, that hides the file

The guest needs its modules virtio_gpu, virtio_input and evdev: a guest with no
/dev/fb0 or no /dev/input/event* skips the step and says so.
"""
from sublib import *
import vnc

K = "tisubKdev"
EVENT = struct.Struct("<qqHHi")


class Tube:
    """The websocket of a desktop as the socket of a vnc page."""

    def __init__(self, ws):
        self.ws, self.end = ws, 0

    def sendall(self, data):
        self.ws.send(bytes(data), op=2)

    def recv(self, _):
        self.end = time.time() + 60
        while time.time() < self.end and not self.ws.closed:
            got = b"".join(p for op, p in self.ws.frames(1, first=True)
                           if op == 2)
            if got:
                return got
        raise Fail("the desktop of %s: %s" % (
            K, "closed" if self.ws.closed else "nothing in 60 s"))


def desktop():
    return vnc.Page(Tube(Web().ws("/vnc-%s/ws" % K)))


def red(page):
    """how many pixels of the first two lines of the console are red"""
    top = page.px[:4 * page.wide * 32]
    return sum(1 for i in range(0, len(top), 4)
               if top[i + 2] > 128 and top[i] < 64 and top[i + 1] < 64)


def seen_red(who, page, secs=60):
    page.ask(True)
    end = time.time() + secs
    while True:
        # again: a getty that starts clears it
        ssh(K, "printf '\\033[2J\\033[H\\033[41m%0400d\\033[0m\\n' 0 "
               "> /dev/tty1")
        page.update()
        if red(page) > 5000:
            return
        if time.time() > end:
            raise Fail("%s: %d red pixels at the top of its %dx%d, 5000 wanted"
                       % (who, red(page), page.wide, page.high))
        page.ask()


def t_screen():
    if "yes" not in ssh(K, "test -e /dev/fb0 && echo yes", check=False):
        raise Skip("the guest has no /dev/fb0: no driver of its screen")
    a = desktop()
    if a.name != K or a.wide < 640:
        raise Fail("the desktop of %s says %r, %dx%d"
                   % (K, a.name, a.wide, a.high))
    a.ask(True)
    a.update()
    seen_red("the page", a)
    b = desktop()
    seen_red("a second page", b)
    a.sock.ws.close()
    b.sock.ws.close()
    print("      the console of the guest in two pages, %dx%d"
          % (a.wide, a.high))


def listened(name):
    """the events of that device of the guest kept in a file from now on"""
    said = ssh(K, "cd /sys/class/input; e=$(grep -ls 'cloonix %s' "
                  "event*/device/name | cut -d/ -f1); test -e /dev/input/$e "
                  "&& [ -n \"$e\" ] && { setsid timeout 120 cat /dev/input/$e "
                  "> /tmp/tisub_%s 2>/dev/null < /dev/null & sleep 1; "
                  "echo at $e; }" % (name, name), check=False)
    if "at event" not in said:
        raise Skip("the guest has no /dev/input/event* of its %s" % name)


def heard(name, want, secs=30):
    """want, each a (type, code, value or None), in this order in its file"""
    end = time.time() + secs
    while True:
        raw = ssh(K, "od -An -v -tx1 /tmp/tisub_%s | tr -d ' \\n'" % name,
                  quiet=True).strip()
        raw = bytes.fromhex(raw)
        got = [EVENT.unpack_from(raw, i)[2:]
               for i in range(0, len(raw) - 23, 24)]
        got = [e for e in got if e[0]]
        rest = iter(got)
        if all(any(e[:2] == w[:2] and w[2] in (None, e[2]) for e in rest)
               for w in want):
            return got
        if time.time() > end:
            raise Fail("the %s of the guest heard %s, wanted %s"
                       % (name, got, want))
        time.sleep(0.5)


def t_keys():
    listened("keyboard")
    page = desktop()
    # a and its backspace, the arrow up of 0xE0
    for scan in 0x1E, 0x0E, 0xC8:
        page.key(scan, 1)
        page.key(scan, 0)
    heard("keyboard", [(1, 30, 1), (1, 30, 0), (1, 14, 1), (1, 14, 0),
                       (1, 103, 1), (1, 103, 0)])
    page.sock.ws.close()


def t_mouse():
    listened("tablet")
    page = desktop()
    x, y = page.wide // 2, page.high // 2
    page.mouse(0, 3, 3)
    page.mouse(1, x, y)
    page.mouse(0, x, y)
    page.mouse(8, x, y)
    page.mouse(0, x, y)
    got = heard("tablet", [(3, 0, None), (3, 1, None), (1, 272, 1),
                           (1, 272, 0), (2, 8, 1)])
    at = [max(v for t, c, v in got if (t, c) == (3, axis)) for axis in (0, 1)]
    if any(abs(v - 16384) > 100 for v in at):
        raise Fail("a click in the middle is at %s of 32767 for the guest" % at)
    page.sock.ws.close()


def disk_file():
    for pid in pgrep("cloonix-kvm %s " % K):
        for word in cmdline(pid).split():
            if word.startswith("disk="):
                return word[5:]
    raise Fail("no disk= in the line of the cloonix-kvm of %s" % K)


def t_disk():
    if TOY:
        raise Skip("the file of its disk is inside the toy")
    path = disk_file()

    def size():
        return os.stat(path).st_blocks // 2048
    ssh(K, "rm -f /root/tisub_big; sync; fstrim /", timeout=120)
    first = size()
    ssh(K, "dd if=/dev/urandom of=/root/tisub_big bs=1M count=64 2>/dev/null; "
           "sync", timeout=120)
    full = size()
    ssh(K, "rm /root/tisub_big; sync; fstrim /; sync", timeout=120)
    end = time.time() + 30
    while size() > full - 50 and time.time() < end:
        time.sleep(0.5)
    print("      the file of its disk: %d MB, %d MB with 64 written, %d once "
          "given back" % (first, full, size()))
    if full - first < 50 or size() > full - 50:
        raise Fail("64 MB written then given back by the guest: its disk on "
                   "the host of %d MB, then %d, then %d"
                   % (first, full, size()))


def sub_kvm_devices():
    clean(K)
    try:
        kvm(K)
        steps(t_screen, t_keys, t_mouse, t_disk)
        delete(K)
    finally:
        clean(K)


if __name__ == "__main__":
    run("the devices of a kvm", sub_kvm_devices)
