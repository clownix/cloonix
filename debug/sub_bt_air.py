#!/usr/bin/env python3
"""sub_bt_air - the Bluetooth air, cloonix-bt-air, on its own:

  selftest   its controllers and radio on a clock of its own: the init of
             the kernel, advertising and scanning, a connection, acl both
             ways, the procedures, encryption, a MIC failure, the
             disconnection, the timeout, the bounds, the capture
  run        the air as a net runs it, out of a net: a server of the test on
             its control link (pid_req, settings, show, capture, kil_req,
             each controller told up at its first packet and down),
             two kvm of the test on its socket for doorways, the HCI their
             kernels give: reset, address, masks, one advertising, the
             other scanning and hearing it, out of range at 400 m, a
             setting refused, the capture read from its fifo, a kvm gone,
             the socket removed at the end

    ./sub_bt_air.py [net] [peer]          defaults: nemo mito
"""
import json
import os
import socket
import struct
import subprocess
import tempfile
import time
from sublib import *

AIR = "tisubbt"
MAGIC = bytes([0xCA, 0xFE, 0xDE, 0xCA] * 2)
# type_hop_a2b of rpc_clownix.h
HOP_A2B = 9


def t_selftest():
    selftest_told("bt-air")


class Server:
    """the main server, as the air sees it on its control link"""

    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        for _ in range(50):
            try:
                self.s.connect(path)
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise Fail("no control link on %s" % path)
        self.s.setblocking(False)
        self.buf = b""
        self.told = []

    def send(self, obj):
        self.s.send(MAGIC + json.dumps(obj, separators=(",", ":")).encode())

    def wait(self, ident, secs=3.0):
        t0 = time.time()
        while time.time() - t0 < secs:
            try:
                self.buf += self.s.recv(65536)
            except BlockingIOError:
                time.sleep(0.02)
            parts = self.buf.split(MAGIC)
            for i, part in enumerate(parts[1:], 1):
                try:
                    msg = json.loads(part.decode())
                except ValueError:
                    if i < len(parts) - 1:
                        raise Fail("the air sent %r" % part[:200])
                    self.buf = MAGIC + part
                    break
                self.buf = MAGIC.join([b""] + parts[i + 1:])
                # a controller up or down: told by the air, asked by none
                if msg.get("line", "").startswith("bt_kvm_"):
                    self.told.append(msg["line"])
                elif msg.get("fctident") == ident:
                    return msg
        raise Fail("no %s of the air in %d s" % (ident, secs))

    def tells(self, line, secs=2.0):
        """the air told line of a controller, unasked"""
        t0 = time.time()
        while line not in self.told and time.time() - t0 < secs:
            try:
                self.wait("none", 0.1)
            except Fail:
                pass
        if line not in self.told:
            raise Fail("the air did not tell %r: %s" % (line, self.told))
        self.told.remove(line)

    def pid(self):
        self.send({"fctident": "hop_pid_req", "tid": HOP_A2B, "name": AIR,
                   "num": 0})
        return self.wait("hop_pid_resp")

    def diag(self, line):
        self.send({"fctident": "sigdiag_msg", "tid": HOP_A2B, "line": line})
        return self.wait("sigdiag_msg")["line"]

    def cnf(self, cmd):
        return self.diag("a2b_param_config 0 0 %s bt %s" % (AIR, cmd))


class Kvm:
    """a kvm on the air, its host side as doorways relays it"""

    def __init__(self, path, name):
        self.name = name
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.s.connect(path)
        self.s.send(bytes([1]) + name.encode() + b"\0")
        self.s.settimeout(0.05)

    def cmd(self, op, params=b""):
        self.s.send(bytes([2, 1]) + struct.pack("<HB", op, len(params)) +
                    params)

    def events(self, secs):
        out, t0 = [], time.time()
        while time.time() - t0 < secs:
            try:
                m = self.s.recv(2048)
            except socket.timeout:
                continue
            if m[:1] != b"\x02":
                raise Fail("%s: a message of type %r from the air"
                           % (self.name, m[:1]))
            out.append(m[1:])
        return out

    def ok(self, op, params=b"", what=""):
        self.cmd(op, params)
        for e in self.events(0.5):
            if e[:2] == b"\x04\x0e" and struct.unpack("<H", e[4:6])[0] == op:
                if e[6] != 0:
                    raise Fail("%s: %s, status 0x%02x" % (self.name, what,
                                                           e[6]))
                return e[6:]
        raise Fail("%s: %s, no command complete" % (self.name, what))

    def reports(self, secs):
        return [e for e in self.events(secs)
                if e[:2] == b"\x04\x3e" and e[3] == 2]


def t_run():
    binary = bt_bin()
    root = tempfile.mkdtemp(prefix="tisub_bt_")
    os.makedirs(os.path.join(root, "a2b"))
    ctrl = os.path.join(root, "a2b", "c" + AIR)
    sock = os.path.join(root, "a2b", "b" + AIR)
    subprocess.run([binary, NET, root, AIR], check=True, timeout=10)
    srv = Server(ctrl)
    try:
        run_air(srv, sock, root)
    finally:
        srv.send({"fctident": "hop_kil_req", "tid": HOP_A2B})
        for _ in range(30):
            if not os.path.exists(sock):
                break
            time.sleep(0.1)
        left = os.path.exists(sock)
        subprocess.run(["rm", "-rf", root])
    if left:
        raise Fail("the socket of the air stayed after its kil_req")


def run_air(srv, sock, root):
    srv.pid()
    k1, k2 = Kvm(sock, "tisubbtk1"), Kvm(sock, "tisubbtk2")
    for k in (k1, k2):
        k.ok(0x0c03, what="reset")
        srv.tells("bt_kvm_up %s %s" % (AIR, k.name))
        addr = k.ok(0x1009, what="read bd_addr")[1:7][::-1]
        if addr[:2] != b"\x02\xcb":
            raise Fail("%s: address %s" % (k.name, addr.hex(":")))
        k.ok(0x0c01, bytes([0xff] * 7 + [0x3f]), "set event mask")
        k.ok(0x2001, bytes([0x1f] + [0] * 7), "le set event mask")
    if not srv.cnf("tisubbtk1 x=0 y=0").startswith("a2b_param_config_ok"):
        raise Fail("tisubbtk1 x=0 y=0 refused")
    if not srv.cnf("tisubbtk2 x=10 y=0 tx=4").startswith(
            "a2b_param_config_ok"):
        raise Fail("tisubbtk2 x=10 y=0 tx=4 refused")
    data = bytes([8, 9]) + b"cloonix"
    k1.ok(0x2006, struct.pack("<HHBBB6sBB", 0x20, 0x20, 0, 0, 0, bytes(6),
                              7, 0), "le set advertising parameters")
    k1.ok(0x2008, bytes([len(data)]) + data + bytes(31 - len(data)),
          "le set advertising data")
    k1.ok(0x200a, b"\x01", "le set advertising enable")
    k2.ok(0x200b, struct.pack("<BHHBB", 0, 0x10, 0x10, 0, 0),
          "le set scan parameters")
    k2.ok(0x200c, b"\x01\x00", "le set scan enable")
    path = os.path.join(root, "cap")
    if not srv.diag("bt_sky_on %s" % path).startswith("bt_sky_ok"):
        raise Fail("the capture refused")
    with socket.socket(socket.AF_UNIX) as rcv:
        rcv.connect(path)
        rcv.setblocking(False)
        heard = k2.reports(1.5)
        cap = b""
        for _ in range(20):
            try:
                cap += rcv.recv(1 << 20)
            except BlockingIOError:
                pass
            time.sleep(0.05)
    if len(heard) < 3 or b"cloonix" not in heard[-1]:
        raise Fail("tisubbtk2 heard %d reports of tisubbtk1" % len(heard))
    rssi = struct.unpack("b", heard[-1][-1:])[0]
    print("      %d reports at 10 m, rssi %d dBm" % (len(heard), rssi))
    if len(cap) < 24 or struct.unpack("<I", cap[20:24])[0] != 256:
        raise Fail("the capture: %d bytes, no pcap header of link type 256"
                   % len(cap))
    print("      the capture: %d bytes of link type 256" % len(cap))
    show = srv.cnf("show")
    for word in ("2 kvm on the air", "tisubbtk1", "adv=on", "scan=on"):
        if word not in show:
            raise Fail("the show lacks %r:\n%s" % (word, show))
    srv.cnf("tisubbtk2 x=400")
    k2.events(0.3)
    far = k2.reports(1.0)
    if far:
        raise Fail("tisubbtk2 heard %d reports at 400 m" % len(far))
    refused = srv.cnf("tisubbtk2 x=1e9")
    if not refused.startswith("a2b_param_config_ko"):
        raise Fail("x=1e9 taken: %s" % refused)
    k1.s.close()
    srv.tells("bt_kvm_down %s tisubbtk1" % AIR)
    print("      each controller told up at its first packet, down when gone")
    if "1 kvm on the air" not in srv.cnf("show"):
        raise Fail("tisubbtk1 gone, the air still counts it")
    srv.pid()


def sub_bt_air():
    steps(t_selftest, t_run)


if __name__ == "__main__":
    run("bt air", sub_bt_air)
