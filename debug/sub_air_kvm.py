#!/usr/bin/env python3
"""sub_air_kvm - the medium of the radios of the kvm, with no kvm, no net and
no radio of a kernel. cloonix-suid-power-air alone in a namespace of the user,
this script in the place of cloonix-suid-power and of doorways: five radios,
four on one air, one on another.

  the peers      each radio is told the addresses of the others of its air
  one air        a broadcast is heard once by each radio of its air, not by
                 its sender nor by the other air; a frame its agent says lost
                 is heard by none
  a flow         2000 frames of 1400 bytes, in the messages of a turn, all
                 heard by the three others, in order
  a frame alone  1500 frames one after the other, 0.1 ms between two: half of
                 them are heard within 1.5 ms (the link was left aside 5 ms at
                 each eleventh message, so the socket of a kvm, 92 datagrams,
                 was past its bound over 200 Mbit/s)
  the capture    asked, it shows the frames of the air
  the map        a radio 100 km away hears nothing, those near go on
  a kvm deleted  no descriptor of the medium closed with it but its own: the
                 capture still answers, the others hear each other, their
                 peers told without it (deleting a kvm once closed the
                 descriptor 0, then what had taken that number)

    ./sub_air_kvm.py [net] [peer]          defaults: nemo mito
"""
import os
import socket
import struct
import subprocess
import sys
import threading
import time

AIR, OTHER = "tisubair", "tisubair2"
KVM = ("k1", "k2", "k3", "k4", "k5")
ALL = b"\xff" * 6
FRAME, PEERS = 1, 2
HEAD = 12
FLOW, TURN = 2000, 20
ALONE = 1500
NO_SNR = 255


def mac(name):
    return bytes([2, 0xcb, 0, 0, 0, int(name[1:])])


def frame(src, dst, nb, size=60):
    head = b"\x08\x00\x00\x00" + dst + mac(src) + mac(src) + b"\0\0"
    return head + struct.pack(">I", nb) + b"\x5a" * (size - 28)


class Medium:
    """the process, its two sockets to suid-power, its link to doorways"""

    def __init__(self, exe, net):
        self.root = "/var/lib/cloonix/" + net
        for d in ("sock", "snf"):
            os.makedirs(os.path.join(self.root, d))
        sync, here = socket.socketpair()
        self.ctrl, there = socket.socketpair()
        self.ctrl.settimeout(5)
        self.sync = sync
        self.proc = subprocess.Popen(
            ["cloonix-suid-power-air", net, self.root, "/usr/libexec/cloonix",
             "77", str(here.fileno()), str(there.fileno())], executable=exe,
            pass_fds=(here.fileno(), there.fileno()),
            stdin=subprocess.DEVNULL)
        here.close()
        there.close()
        self.link = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        for _ in range(100):
            try:
                self.link.connect(self.root + "/sock/air_link")
                break
            except OSError:
                time.sleep(0.05)
        self.link.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
        self.link.settimeout(0.4)

    def say(self, line):
        self.ctrl.sendall(("air 1 1 cloonsuid_air_%s\n" % line).encode())

    def ask(self, line, want):
        self.say(line)
        got = self.ctrl.recv(4096).decode()
        assert want in got, "%s: %s" % (line, got)

    def send(self, *frames):
        """(kvm, frame, lost) in one message, as a turn of doorways"""
        msg = b""
        for name, data, lost in frames:
            rec = (bytes([FRAME]) + name.encode().ljust(64, b"\0")
                   + struct.pack(">IIHBB", 2412, 0, 0, lost, 0) + data)
            msg += struct.pack(">H", len(rec)) + rec
        self.link.sendall(msg)

    def heard(self):
        """what the medium says until it is quiet: the frames of each kvm,
        the last peers of each"""
        frames, peers = {}, {}
        while True:
            try:
                msg = self.link.recv(1 << 17)
            except socket.timeout:
                return frames, peers
            assert msg, "the medium closed its link"
            while msg:
                n = struct.unpack(">H", msg[:2])[0]
                rec, msg = msg[2:2 + n], msg[2 + n:]
                name, pay = rec[1:65].rstrip(b"\0").decode(), rec[65:]
                if rec[0] == PEERS:
                    peers[name] = {pay[i:i + 6]: pay[i + 6]
                                   for i in range(2, len(pay), 7)}
                else:
                    frames.setdefault(name, []).append(pay[HEAD:])

    def paced(self, frames):
        """the ms each took to its first receiver, sorted"""
        sent, took = [], []
        self.heard()

        def hear():
            while len(took) < len(frames):
                nb = self.link.recv(1 << 17).count(b"k2".ljust(64, b"\0"))
                took.extend([time.monotonic()] * nb)
        t = threading.Thread(target=hear, daemon=True)
        t.start()
        for f in frames:
            time.sleep(0.0001)
            sent.append(time.monotonic())
            self.send(("k1", f, 0))
        t.join(5)
        self.heard()
        assert len(took) == len(frames), "%d heard of %d" % (len(took),
                                                             len(frames))
        return sorted(1000 * (b - a) for a, b in zip(sent, took))

    def fds(self):
        d = "/proc/%d/fd" % self.proc.pid
        return {f: os.readlink("%s/%s" % (d, f)) for f in os.listdir(d)}

    def capture(self):
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(3)
        s.connect("%s/snf/%s_0_pcap_sock" % (self.root, AIR))
        return s


def inside(exe):
    subprocess.run(["mount", "-t", "tmpfs", "none", "/var/lib"], check=True)
    m = Medium(exe, "tisubairnet")
    try:
        play(m)
        assert m.proc.poll() is None, "the medium ended"
    finally:
        m.proc.kill()


def play(m):
    for k in KVM:
        m.ask("kvm name=%s idx=0 mac=%s air=%s"
              % (k, mac(k).hex(":"), OTHER if k == "k5" else AIR), "resp_ok")
    near = KVM[:4]
    peers = m.heard()[1]
    for k in KVM:
        want = {mac(o): NO_SNR for o in near if o != k and k != "k5"}
        assert peers.get(k) == want, "peers of %s: %s" % (k, peers.get(k))
    print("the peers told")

    one, lost = frame("k1", ALL, 1), frame("k1", ALL, 2)
    m.send(("k1", one, 0), ("k1", lost, 1))
    got = m.heard()[0]
    assert got == {k: [one] for k in near[1:]}, "one broadcast: %s" % got
    print("a broadcast heard by its air, one lost by none")

    sent = [frame("k1", ALL, i, 1400) for i in range(FLOW)]
    got = {}
    for i in range(0, FLOW, TURN):
        m.send(*[("k1", f, 0) for f in sent[i:i + TURN]])
        if i % 200 == 0:
            for k, l in m.heard()[0].items():
                got.setdefault(k, []).extend(l)
    for k, l in m.heard()[0].items():
        got.setdefault(k, []).extend(l)
    assert got == {k: sent for k in near[1:]}, "a flow of %d: %s heard" % (
        FLOW, {k: len(l) for k, l in got.items()})
    print("a flow of %d frames heard by three, in order" % FLOW)

    late = m.paced([frame("k1", ALL, i, 1400) for i in range(ALONE)])
    print("%d frames one by one: half of them within %.2f ms"
          % (ALONE, late[ALONE // 2]))
    assert late[ALONE // 2] < 1.5, "a frame alone waits in the medium"

    m.ask("snf air=%s on=1" % AIR, "on=1")
    cap = m.capture()
    time.sleep(0.3)
    m.send(("k1", one, 0))
    m.heard()
    data = b""
    while one not in data:
        more = cap.recv(65536)
        assert more, "the capture closed"
        data += more
    print("the capture shows a frame")

    for i, (k, x) in enumerate((("k1", 0), ("k2", 5), ("k3", 100000)), 1):
        m.ask("map id=%d name=%s x=%d y=0 z=0 power=20" % (i, k, x),
              "id=%d ok" % i)
    m.heard()
    m.send(*[("k1", frame("k1", ALL, i), 0) for i in range(50)])
    got = m.heard()[0]
    assert "k3" not in got and len(got["k2"]) == 50, "the map: %s" % {
        k: len(l) for k, l in got.items()}
    print("a radio far away hears nothing")

    was = m.fds()
    m.say("kvm_del name=k1")
    peers = m.heard()[1]
    assert mac("k1") not in peers["k2"] and mac("k3") in peers["k2"], (
        "the peers of k2 with k1 deleted: %s" % peers.get("k2"))
    m.say("kvm_del name=k3")
    m.heard()
    assert m.fds() == was, "closed with two kvm: %s" % (
        set(was.items()) - set(m.fds().items()))
    m.capture().close()
    m.send(("k4", frame("k4", ALL, 7), 0))
    got = m.heard()[0]
    assert got == {"k2": [frame("k4", ALL, 7)]}, "after two deletions: %s" % got
    print("two kvm deleted, the others and the capture go on")


def sub_air_kvm():
    name = "cloonix-suid-power"
    exe = item_bin([os.path.join(os.path.dirname(BT[1]), name)], name)
    alone = ["unshare", "-r", "-m", "-n"]
    r = subprocess.run(alone + ["mount", "-t", "tmpfs", "none", "/var/lib"],
                       capture_output=True, text=True)
    if r.returncode:
        raise Skip("no namespace of its own for a user here: %s"
                   % r.stderr.strip())
    r = subprocess.run(alone + [sys.executable, os.path.abspath(__file__),
                                "inside", exe], capture_output=True, text=True,
                       timeout=120)
    print("      " + r.stdout.strip().replace("\n", "\n      "))
    if r.returncode:
        raise Fail(r.stderr.strip().split("\n")[-1][:300])


if __name__ == "__main__":
    if sys.argv[1:2] == ["inside"]:
        inside(sys.argv[2])
    else:
        from sublib import *
        run("air_kvm", sub_air_kvm)
