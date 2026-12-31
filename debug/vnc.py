"""vnc - a page that looks at the screen of a kvm, as the novnc of cloonix
does: its greeting, its encodings, the picture it holds, the keys and the
mouse it sends. For check_kvm.py, on a connected socket."""
import struct

HEXTILE, SIZE, KEYS, CURSOR = 5, -223, -258, 0x574D5664
ALL = (HEXTILE, SIZE, KEYS, CURSOR)


class Page:
    """wide, high, px: the picture, a line of 4 bytes a pixel after the other"""

    def __init__(self, sock, asks=ALL):
        self.sock, self.rest = sock, b""
        self.got, self.cursor, self.name = [], None, ""
        self.hello = self.take(12)
        sock.sendall(b"RFB 003.008\n")
        self.security = self.take(2)
        sock.sendall(b"\1")
        self.result = self.take(4)
        sock.sendall(b"\1")
        self.wide, self.high = struct.unpack(">HH", self.take(4))
        self.format = self.take(16)
        self.name = self.take(struct.unpack(">I", self.take(4))[0]).decode()
        self.px = bytearray(4 * self.wide * self.high)
        self.encodings(asks)

    def take(self, n):
        while len(self.rest) < n:
            more = self.sock.recv(1 << 16)
            if not more:
                raise EOFError("the screen is closed")
            self.rest += more
        got, self.rest = self.rest[:n], self.rest[n:]
        return got

    def encodings(self, asks):
        self.sock.sendall(struct.pack(">BxH%di" % len(asks), 2, len(asks),
                                      *asks))

    def colors(self, red, green, blue):
        """where each is in the 32 bits of a pixel"""
        self.sock.sendall(struct.pack(">B3x4B3H3B3x", 0, 32, 24, 0, 1, 255,
                                      255, 255, red, green, blue))

    def ask(self, whole=False):
        self.sock.sendall(struct.pack(">BBHHHH", 3, not whole, 0, 0,
                                      self.wide, self.high))

    def key(self, scan, down):
        """scan: that of a pc keyboard, 0x80 more for those behind 0xE0"""
        self.sock.sendall(struct.pack(">BBHII", 255, 0, down, 0, scan))

    def mouse(self, buttons, x, y):
        self.sock.sendall(struct.pack(">BBHH", 5, buttons, x, y))

    def put(self, x, y, w, rows):
        for i in range(0, len(rows), 4 * w):
            at = 4 * ((y + i // (4 * w)) * self.wide + x)
            self.px[at:at + 4 * w] = rows[i:i + 4 * w]

    def tiles(self, x, y, w, h):
        back = fore = b""
        for ty in range(y, y + h, 16):
            for tx in range(x, x + w, 16):
                tw, th = min(16, x + w - tx), min(16, y + h - ty)
                how = self.take(1)[0]
                self.kinds.add(how)
                if how & 1:
                    self.put(tx, ty, tw, self.take(4 * tw * th))
                    continue
                if how & 2:
                    back = self.take(4)
                if how & 4:
                    fore = self.take(4)
                self.put(tx, ty, tw, back * (tw * th))
                for _ in range(self.take(1)[0] if how & 8 else 0):
                    color = self.take(4) if how & 16 else fore
                    at, size = self.take(2)
                    sw, sh = (size >> 4) + 1, (size & 15) + 1
                    self.put(tx + (at >> 4), ty + (at & 15), sw,
                             color * (sw * sh))

    def update(self):
        """The next update: its rectangles as (encoding, x, y, w, h)."""
        self.got, self.kinds = [], set()
        kind, nb = struct.unpack(">BxH", self.take(4))
        if kind:
            raise ValueError("a message %d of the screen" % kind)
        for _ in range(nb):
            x, y, w, h, enc = struct.unpack(">HHHHi", self.take(12))
            self.got.append((enc, x, y, w, h))
            if enc == SIZE:
                self.wide, self.high = w, h
                self.px = bytearray(4 * w * h)
            elif enc == CURSOR:
                self.take(2)
                self.cursor = (x, y, self.take(4 * w * h))
            elif enc == HEXTILE:
                self.tiles(x, y, w, h)
            elif enc == 0:
                self.put(x, y, w, self.take(4 * w * h))
            elif enc != KEYS:
                raise ValueError("an encoding %d of the screen" % enc)
        return self.got

    def at(self, x, y):
        """a pixel, its bytes as they came"""
        return bytes(self.px[4 * (y * self.wide + x):][:4])
