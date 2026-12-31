#!/usr/bin/env python3
"""sub_desktop - the page of the desktop of a kvm in a true browser, with no
kvm: a screen played here, that sends all what cloonix-kvm sends. Skipped where
there is no chromium.

  picture   raw rectangles, hextile ones of each kind of tile, a cursor, the
            screen that changes its size: each pixel of the canvas as sent
  asks      32 bits, the encodings of the kvm: hextile, its size, its keys,
            its cursor
  hands     a click, the wheel, Enter and letters: they come to the screen
  page      nothing refused by the server, no error in the console
"""
import hashlib
import http.server
import random
import struct

import vnc
from browser import Browser
from sublib import *

PAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     "../cloonix/cloonsrc/jscloonix/jscloonix")
if not os.path.isdir(PAGES):            # a test machine: those installed
    PAGES = "/usr/libexec/cloonix/cloonfs/bin/jscloonix"


def color():
    return random.randbytes(3) + b"\0"


class Screen:
    """what is sent, kept as the page has to show it"""

    def __init__(self, wide, high):
        self.wide, self.high = wide, high
        self.px = bytearray(4 * wide * high)

    def put(self, x, y, w, rows):
        for i in range(0, len(rows), 4 * w):
            at = 4 * ((y + i // (4 * w)) * self.wide + x)
            self.px[at:at + 4 * w] = rows[i:i + 4 * w]

    def raw(self, x, y, w, h):
        rows = b"".join(color() for _ in range(w * h))
        self.put(x, y, w, rows)
        return struct.pack(">4Hi", x, y, w, h, 0) + rows

    def hextile(self, x, y, w, h):
        said = struct.pack(">4Hi", x, y, w, h, vnc.HEXTILE)
        back = fore = b""
        for ty in range(y, y + h, 16):
            for tx in range(x, x + w, 16):
                tw, th = min(16, x + w - tx), min(16, y + h - ty)
                kind = random.choice(("raw", "plain", "two", "many"))
                if kind == "raw":
                    rows = b"".join(color() for _ in range(tw * th))
                    self.put(tx, ty, tw, rows)
                    said += b"\1" + rows
                    back = fore = b""
                    continue
                how = (0 if back and random.random() < 0.5 else 2) + \
                      {"plain": 0, "two": 8, "many": 24}[kind]
                if kind == "two" and not (fore and random.random() < 0.5):
                    how += 4
                back = color() if how & 2 else back
                fore = color() if how & 4 else fore
                self.put(tx, ty, tw, back * (tw * th))
                said += bytes([how]) + (back if how & 2 else b"") + \
                    (fore if how & 4 else b"")
                if how & 8:
                    said += b"\5"
                for _ in range(5 if how & 8 else 0):
                    a, b = random.randrange(tw), random.randrange(th)
                    sw, sh = random.randint(1, tw - a), random.randint(1, th - b)
                    c = color() if how & 16 else fore
                    said += (c if how & 16 else b"") + \
                        bytes([a << 4 | b, (sw - 1) << 4 | (sh - 1)])
                    self.put(tx + a, ty + b, sw, c * (sw * sh))
        return said


class Kvm(http.server.BaseHTTPRequestHandler):
    """the page and its files under /vnc-<kvm>/, its screen by the websocket"""
    screen, whole, asks, keys, mouse, lost = None, False, (), [], [], []

    def log_message(self, *args):
        pass

    def do_GET(self):
        self.close_connection = True
        if self.path.endswith("/ws"):
            try:
                self.play()
            except (EOFError, OSError):
                pass
            return
        name = "cloonix-novnc.html" if self.path == "/vnc-pc1" else \
            self.path.partition("/vnc-pc1/")[2]
        path = os.path.join(PAGES, name)
        if not name or not os.path.isfile(path):
            if self.path != "/favicon.ico":
                Kvm.lost.append(self.path)
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html" if name.endswith("html")
                         else "text/javascript")
        self.end_headers()
        with open(path, "rb") as f:
            self.wfile.write(f.read())

    def take(self, n):
        while len(self.got) < n:
            size = self.rfile.read(2)[1:]
            if not size:
                raise EOFError
            size = size[0] & 127
            if size == 126:
                size = struct.unpack(">H", self.rfile.read(2))[0]
            mask, data = self.rfile.read(4), self.rfile.read(size)
            self.got += bytes(c ^ mask[i & 3] for i, c in enumerate(data))
        some, self.got = self.got[:n], self.got[n:]
        return some

    def say(self, data):
        n = len(data)
        self.wfile.write(b"\x82" + (
            bytes([n]) if n < 126 else b"\x7e" + struct.pack(">H", n)
            if n < 65536 else b"\x7f" + struct.pack(">Q", n)) + data)

    def update(self, *rects):
        self.say(struct.pack(">BxH", 0, len(rects)) + b"".join(rects))

    def play(self):
        self.got, nb = b"", 0
        key = self.headers["Sec-WebSocket-Key"] + \
            "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        self.wfile.write(
            b"HTTP/1.1 101 a screen\r\nUpgrade: websocket\r\nConnection: "
            b"Upgrade\r\nSec-WebSocket-Protocol: binary\r\n"
            b"Sec-WebSocket-Accept: %s\r\n\r\n" %
            base64.b64encode(hashlib.sha1(key.encode()).digest()))
        for hello, n in ((b"RFB 003.008\n", 12), (b"\1\1", 1), (bytes(4), 1)):
            self.say(hello)
            self.take(n)
        s = Screen(320, 200)
        self.say(struct.pack(">HH", 320, 200) + bytes(
            (32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0)) +
            struct.pack(">I", 3) + b"pc1")
        while True:
            kind = self.take(1)[0]
            if kind == 0:
                Kvm.bits = self.take(19)[3]
            elif kind == 2:
                n = struct.unpack(">xH", self.take(3))[0]
                Kvm.asks = struct.unpack(">%di" % n, self.take(4 * n))
            elif kind == 3:
                self.take(9)
                nb += 1
                if nb == 1:
                    self.update(
                        struct.pack(">4Hi", 0, 0, 0, 0, vnc.KEYS),
                        struct.pack(">4Hi", 2, 3, 8, 8, vnc.CURSOR) +
                        b"\1\0" + random.randbytes(256),
                        s.raw(0, 0, 320, 200))
                elif nb == 2:
                    self.update(s.hextile(16, 16, 200, 150),
                                s.raw(300, 180, 20, 20))
                elif nb == 3:
                    s = Screen(400, 240)
                    self.update(struct.pack(">4Hi", 0, 0, 400, 240, vnc.SIZE),
                                s.hextile(0, 0, 400, 240))
                else:
                    Kvm.screen, Kvm.whole = s, True
            elif kind in (4, 255):
                Kvm.keys.append(self.take(7 if kind == 4 else 11)[-4:])
            elif kind == 5:
                Kvm.mouse.append(self.take(5))
            else:
                raise Fail("the page said %d, no message of the kvm" % kind)


SEEN = """(() => {
  const c = document.querySelector("#screen canvas");
  const d = c.getContext("2d").getImageData(0, 0, c.width, c.height).data;
  let s = "";
  for (const b of d) s += String.fromCharCode(b);
  return [c.width, c.height, btoa(s)];
})()"""


def wait(what, fn, secs):
    end = time.time() + secs
    while not fn():
        if time.time() > end:
            raise Fail("not in %d s: %s" % (secs, what))
        time.sleep(0.1)


def desktop():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Kvm)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    chromium = Browser()
    atexit.register(chromium.close)
    page = chromium.page()
    page.go("http://localhost:%d/vnc-pc1" % server.server_port)
    wait("the page has drawn three updates", lambda: Kvm.whole, 30)
    s = Kvm.screen

    def drawn():
        wide, high, px = page.ev(SEEN)
        px = base64.b64decode(px)
        return (wide, high) == (s.wide, s.high) and not [
            i for i in range(0, len(px), 4) if px[i:i + 3] != s.px[i:i + 3]]
    wait("each pixel of the canvas as sent", drawn, 10)
    need = {vnc.HEXTILE, vnc.SIZE, vnc.KEYS, vnc.CURSOR, 0}
    if Kvm.bits != 32 or not need <= set(Kvm.asks):
        raise Fail("the page asked %d bits and the encodings %s"
                   % (Kvm.bits, Kvm.asks))
    page.click(300, 300)
    page.wheel(300, 300, 120)
    page.key("Enter")
    page.type("aZ")
    wait("Enter, a and Z come to the screen", lambda: b"".join(
        Kvm.keys).count(b"\0\0\0a") and b"\0\0\0Z" in Kvm.keys and
        len(Kvm.keys) >= 6, 10)
    wait("the click and the wheel come to the screen", lambda: {
        m[0] for m in Kvm.mouse} >= {0, 1, 16}, 10)
    if Kvm.lost:
        raise Fail("asked by the page and not there: %s" % Kvm.lost)
    wrong = page.wrong("favicon.ico")       # the server of this test has none
    if wrong:
        raise Fail("said by the page:\n%s" % "\n".join(wrong))
    server.shutdown()


if __name__ == "__main__":
    run("desktop", desktop)
