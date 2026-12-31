#!/usr/bin/env python3
"""sub_webshark_saturation - webshark past its bounds, with no browser: a
cloonix-webshark of the test, fed UDP frames on its capture socket as a
capture feeds it, driven on its websocket as the page drives
it. Frame k goes from 10.0.0.1 to 10.0.1.<k % 5>. One webshark per part, so
the KERR gate of a part hides nothing of the next.

  clients    8 clients served, a 9th refused with a 503 and a KERR, a place
             freed by a close taken again; a ping answered by a pong with
             its payload, of 10 and of 125 bytes; a binary frame read as a
             text one
  frames     a frame declaring 2^40 bytes, a filter of 65528 bytes: closed
             with a KERR; a filter of 65527 bytes, the most rx holds, taken
  errors     no cmd, a text that is no json, an unknown cmd, a filter that
             does not compile, a select with no frame, a select and a bytes
             of a frame not held: each an error to its client and a KERR;
             select and bytes work
  http       an unknown path 404, a path of 300 chars 404, a POST 405, each
             with a KERR; a save says its frames, /save.pcap holds them
  headers    70000 bytes and no end of the request header, an upgrade with
             no key, a key of 100 chars, nothing sent for 10 s, half a
             header for 10 s, half a frame then gone, half a header then
             gone: each closed with a KERR
  flood      20000 frames, each row once and in order to a client that
             reads; 3000 more while another client sends a filter that does
             not compile with each chunk: no row lost, an error and a KERR;
             10 filters in a burst, answered in order, each listing the rows
             it matches and those only; 4 clients sending 5 filters each at
             once: 20 answers, the last one's filter the live one; udp and
             "" list the last 5000; a filter matching nothing lists none;
             stop: no row after it, a filter still answers on what is held
  joining    60 clients, one after the other, while frames come: each has
             every row once and in order, from its first list to the end
  crossing   for 12 s, frames as they come, a page that stays, 2 that change
             the filter each 0.2 s, 2 that are loaded again without end, one
             that saves: each row once, in order, of the filter it is told,
             the pages with the same rows at the end, that of the filter
  ending     a stop asked by one page: told to the others; 5000 frames then
             the end of the capture: all of them shown, the count true
  slow       80000 frames: a client that does not read gets xoff, a KERR,
             then, reading, xon with the count of the rows it lost, which
             is what it did not get; one that never reads is cut after 30 s
             with a KERR; the client that reads loses nothing
  capacity   frames until 500000 are held: stopped with reason capacity and
             a KERR; a new client gets the last 5000; select of the last
             frame works, of the first is an error (its bytes left the ring
             of 200000), bytes at both sides of the ring's edge, filters on
             the full capture

Each webshark is alive at the end of its part, with no SIGSEGV on its
stderr. In a toy, skipped: its webshark runs inside it.
"""
import os
import struct
import threading
import collections
from sublib import *


def start(binary, tag, data=b""):
    w = Webshark(binary, tag, PCAP_HDR + data)
    if not os.path.exists(w.sock):
        err = open(w.base + ".err").read()[-400:]
        w.close()
        raise Fail("webshark %s: no socket in 15 s: %s" % (tag, err))
    return w


def finish(w):
    if not w.alive():
        raise Fail("webshark %s died: %s" % (w.base, open(w.base + ".err")
                                             .read()[-400:]))
    w.close()


def ws_kerr(mark, w, what, words, count=1, timeout=10):
    """count KERR of the webshark w since mark, with words."""
    return kerr(mark, what, words, ("webshark[%d]" % w.proc.pid,
                                    "webshark %d " % w.proc.pid),
                count, timeout)


def client(w, secs=5):
    """A websocket client, once webshark has a place for it."""
    end = time.time() + secs
    while True:
        try:
            return w.client()
        except (Fail, OSError) as err:
            if time.time() > end:
                raise Fail("no websocket client in %d s: %s" % (secs, err))
            time.sleep(0.2)


def http(w, raw):
    s = w.connect()
    try:
        s.sendall(raw)
        return eof_within(s, 5, raw.split(b"\r\n")[0].decode())
    finally:
        s.close()


def feed_paced(w, rd, first, n, chunk=2000):
    """Frames first to first+n-1, at most two chunks ahead of the rows rd
    has read, so none is lost at the input whatever the pace of the
    dissection; rd reads from frame 1 on."""
    k, last = first, first + n - 1
    while k <= last:
        m = min(chunk, last - k + 1)
        w.feed(udp_records(k, m))
        k += m
        ahead = k - 1 - 2 * chunk
        rd.wait("rows up to %d" % ahead, 60, lambda: len(rd.nums) >= ahead)
    rd.wait("rows up to %d" % last, 60, lambda: len(rd.nums) >= last)


def settle(rd, want, quiet=5, secs=60):
    """Until rd has want rows, or none more for quiet seconds."""
    end, n, t = time.time() + secs, -1, time.time()
    while time.time() < end:
        with rd.lock:
            now = len(rd.nums)
        if now >= want:
            time.sleep(0.5)
            return
        if now != n:
            n, t = now, time.time()
        elif time.time() - t > quiet:
            return
        time.sleep(0.2)


def in_order(nums, first, last, what):
    if nums != list(range(first, last + 1)):
        gap = next((i for i, n in enumerate(nums, first) if n != i), None)
        raise Fail("%s: %d rows, %d wanted, first wrong at the row of frame "
                   "%s" % (what, len(nums), last - first + 1, gap))


def filter_of(size):
    """A filter command of size bytes: udp then spaces."""
    head, tail = b'{"cmd":"filter","expr":"udp', b'"}'
    return head + b" " * (size - len(head) - len(tail)) + tail


def answer(rd, n0, what, secs=60):
    rd.wait(what, secs, lambda: len(rd.replays) > n0)
    return rd.replays[n0]


def check_last(m, total, expr, what):
    nums = [p["num"] for p in m["packets"]]
    if (m["filter"], m["shown"], m["from"], m["total"]) != \
            (expr, 5000, total - 4999, total) or \
            nums != list(range(total - 4999, total + 1)):
        raise Fail("%s: filter %r shown %s from %s total %s, wanted the last "
                   "5000 of %d" % (what, m["filter"], m["shown"], m["from"],
                                   m["total"], total))


def part_clients(binary):
    w = start(binary, "wsc", udp_records(1, 10))
    try:
        mark = ti.syslog_mark()
        held = [client(w) for _ in range(8)]
        s = w.connect()
        try:
            got = eof_within(s, 5, "a 9th client")
        finally:
            s.close()
        if not got.startswith(b"HTTP/1.1 503"):
            raise Fail("a 9th client: %r, wanted a 503" % got[:60])
        ws_kerr(mark, w, "a 9th client",
                "8 clients, the most: a new one refused, 503")
        held[0].send(b"", op=8)
        held[0].close()
        held[0] = client(w)
        print("      8 clients, a 9th refused with a 503, a place freed by a "
              "close taken again")
        for c in held:
            c.send(b"", op=8)
            c.close()

        rd = Reader(client(w))
        # the rows of a batch about to leave are not in the history
        def had():
            return [p["num"] for m in rd.replays for p in m["packets"]] \
                + rd.nums
        rd.wait("the history of 10 frames", 10, lambda: len(had()) >= 10)
        if had() != list(range(1, 11)):
            raise Fail("history: rows %s, 10 frames held" % had())
        for body in (b"tisub-ping", bytes(range(125))):
            rd.ws.send(body, op=9)
            rd.wait("the pong of a ping of %d bytes" % len(body), 5,
                    lambda: (10, body) in rd.ws.ctrl)
        n0 = len(rd.msgs)
        rd.ws.send(b'{"cmd":"save"}', op=2)
        rd.msg("save in a binary frame", 5, "saved", since=n0, frames=10)
        print("      pings of 10 and 125 bytes ponged, a binary frame read")

        mark = ti.syslog_mark()
        c = client(w)
        c.raw(bytes([0x81, 0xFF]) + struct.pack(">Q", 1 << 40)
                    + os.urandom(4))
        closed_within(c, 5, "a frame of 2^40 bytes")
        ws_kerr(mark, w, "a frame of 2^40 bytes",
                "a frame of %d bytes, over the 65535 bytes" % (1 << 40))
        c = client(w)
        try:
            c.send(filter_of(65528))
        except OSError:
            pass
        closed_within(c, 5, "a filter of 65528 bytes")
        ws_kerr(mark, w, "a filter of 65528 bytes",
                "a frame of 65528 bytes, over the 65535 bytes")
        n0 = len(rd.replays)
        rd.ws.send(filter_of(65527))
        m = answer(rd, n0, "the answer to a filter of 65527 bytes")
        if m["filter"].strip() != "udp" or m["shown"] != 10 or \
                len(m["filter"]) != 65527 - len(filter_of(0)) + 3:
            raise Fail("a filter of 65527 bytes: filter of %d chars, shown %s"
                       % (len(m["filter"]), m["shown"]))
        n0 = len(rd.replays)
        rd.ws.send({"cmd": "filter", "expr": ""})
        answer(rd, n0, "the answer to an empty filter")
        print("      frames of 2^40 and 65528 bytes closed with a KERR, "
              "65527 taken")

        mark = ti.syslog_mark()
        cases = [({"nocmd": 1}, "No cmd in the message"),
                 (b"tisub, no json", "No cmd in the message"),
                 ({"cmd": "tisub-nosuch"}, "Unknown command"),
                 ({"cmd": "filter", "expr": "tisub.nosuch == 1"}, None),
                 ({"cmd": "select"}, "Missing frame parameter"),
                 ({"cmd": "select", "frame": 999999999}, "Frame not found"),
                 ({"cmd": "bytes", "frame": 999999999}, "Frame not found")]
        said = collections.Counter()
        for cmd, want in cases:
            n0 = len(rd.msgs)
            rd.ws.send(cmd)
            m = rd.msg("the error of %s" % cmd, 5, "error", since=n0)
            if (want and m["msg"] != want) or not m["msg"]:
                raise Fail("%s: error %r, wanted %r" % (cmd, m["msg"], want))
            said[m["msg"][:40]] += 1
            ws_kerr(mark, w, "error %r" % m["msg"], m["msg"][:40],
                    count=said[m["msg"][:40]])
        n0 = len(rd.msgs)
        rd.ws.send({"cmd": "select", "frame": 1})
        rd.msg("select 1", 5, "proto_tree", since=n0, frame=1)
        rd.ws.send({"cmd": "bytes", "frame": 1})
        rd.msg("bytes 1", 5, "bytes", since=n0, frame=1, len=60)
        print("      %d bad commands: an error and a KERR each, select and "
              "bytes work" % len(cases))

        mark = ti.syslog_mark()
        for raw, code, words in (
                (b"GET /tisub-nosuch HTTP/1.1\r\n\r\n", b"404",
                 "http answer 404 to /tisub-nosuch"),
                (b"GET /" + b"p" * 299 + b" HTTP/1.1\r\n\r\n", b"404",
                 "http answer 404 to a path of 300 chars, 255 at most"),
                (b"POST / HTTP/1.1\r\n\r\n", b"405",
                 "http answer 405 to POST /")):
            got = http(w, raw)
            if not got.startswith(b"HTTP/1.1 " + code):
                raise Fail("%s: %r" % (raw.split(b"\r\n")[0], got[:60]))
            ws_kerr(mark, w, words, words)
        got = http(w, b"GET /save.pcap?t=1 HTTP/1.1\r\n\r\n")
        body = got.partition(b"\r\n\r\n")[2]
        if not got.startswith(b"HTTP/1.1 200") or \
                body[:4] != struct.pack("<I", 0xa1b2c3d4) or \
                body[24:] != udp_records(1, 10):
            raise Fail("/save.pcap: %r, %d bytes"
                       % (got[:40], len(body)))
        print("      http 404 404 405, /save.pcap the 10 records")

        mark = ti.syslog_mark()
        s = w.connect()
        try:
            try:
                s.sendall(b"GET / HTTP/1.1\r\nX-A: " + b"a" * 70000)
            except OSError:
                pass
            eof_within(s, 5, "a header of 70000 bytes")
        finally:
            s.close()
        ws_kerr(mark, w, "a header of 70000 bytes",
                "65535 bytes and no end of the request header, closed")
        up = b"GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        if http(w, up + b"\r\n"):
            raise Fail("an upgrade with no key got an answer")
        ws_kerr(mark, w, "an upgrade with no key",
                "a websocket upgrade with no Sec-WebSocket-Key, closed")
        http(w, up + b"Sec-WebSocket-Key: " + b"k" * 100 + b"\r\n\r\n")
        ws_kerr(mark, w, "a key of 100 chars",
                "a Sec-WebSocket-Key of 100 chars, 63 at most, closed")
        half = b"GET / HTTP/1.1\r\nHost: x\r\n"
        quiet, slow = w.connect(), w.connect()
        try:
            slow.sendall(half)
            for s, what in ((quiet, "nothing sent"), (slow, "half a header")):
                eof_within(s, 15, what)
        finally:
            quiet.close()
            slow.close()
        for n in (0, len(half)):
            ws_kerr(mark, w, "%d bytes in 10 s" % n, ": %d bytes and no end of "
                    "the request header in 10 s, closed" % n)
        c = client(w)
        c.frames(1)
        c.raw(bytes([0x81, 0x85]) + b"ab")
        time.sleep(0.3)
        c.close()
        ws_kerr(mark, w, "half a frame then gone",
                "gone after 4 bytes of a frame not complete")
        s = w.connect()
        s.sendall(b"GET / HTTP/1.1\r\n")
        time.sleep(0.3)
        s.close()
        ws_kerr(mark, w, "half a header then gone",
                "gone after 16 bytes of a request header not complete")
        print("      7 bad headers and frames closed, each with a KERR")
        rd.stop()
    finally:
        finish(w)


def part_flood(binary):
    w = start(binary, "wsf")
    try:
        r = Reader(w.client())
        feed_paced(w, r, 1, 20000)
        in_order(r.nums, 1, 20000, "20000 frames")
        print("      20000 frames: each row once, in order")

        b = Reader(client(w))
        mark = ti.syslog_mark()
        nb = 0
        for k in range(20001, 23001, 50):
            w.feed(udp_records(k, 50))
            b.ws.send({"cmd": "filter", "expr": "tisub.nosuch == 1"})
            nb += 1
            time.sleep(0.01)
        settle(r, 23000)
        in_order(r.nums, 1, 23000, "3000 frames among %d bad filters" % nb)
        b.wait("%d errors" % nb, 30, lambda: len(
            [m for m in b.msgs if m.get("type") == "error"]) >= nb)
        ws_kerr(mark, w, "a filter that does not compile", "tisub.nosuch")
        print("      3000 frames among %d filters that do not compile: no "
              "row lost" % nb)

        dst = r.col("Destination")
        exprs = ["ip.dst == 10.0.1.%d" % (i % 5) for i in range(10)]
        n0 = len(r.replays)
        for e in exprs:
            b.ws.send({"cmd": "filter", "expr": e})
        r.wait("the answers to 10 filters", 240,
               lambda: len(r.replays) >= n0 + 10)
        got = r.replays[n0:n0 + 10]
        if [m["filter"] for m in got] != exprs:
            raise Fail("10 filters answered as %s" % [m["filter"] for m in got])
        for m in got:
            dst_answer_ok(m, dst, 23000)
        print("      10 filters in a burst: answered in order, each with its "
              "4600 rows")

        cs = [Reader(client(w)) for _ in range(4)]
        sent = collections.Counter()
        def blast(c, i):
            for k in range(5):
                c.ws.send({"cmd": "filter",
                           "expr": "ip.dst == 10.0.1.%d" % ((i + k) % 5)})
        for i in range(4):
            for k in range(5):
                sent["ip.dst == 10.0.1.%d" % ((i + k) % 5)] += 1
        n0 = len(r.replays)
        ts = [threading.Thread(target=blast, args=(c, i))
              for i, c in enumerate(cs)]
        for t in ts:
            t.start()
        for t in ts:
            t.join()
        r.wait("the answers to 20 filters", 300,
               lambda: len(r.replays) >= n0 + 20)
        got = r.replays[n0:n0 + 20]
        if collections.Counter(m["filter"] for m in got) != sent:
            raise Fail("20 filters answered as %s"
                       % [m["filter"] for m in got])
        for m in got:
            dst_answer_ok(m, dst, 23000)
        j = int(got[-1]["filter"].rsplit(".", 1)[1])
        w.feed(udp_records(23001, 1000))
        want = [k for k in range(23001, 24001) if k % 5 == j]
        r.wait("the live rows of %s" % got[-1]["filter"], 30,
               lambda: len(r.nums) >= 23000 + len(want))
        time.sleep(1)
        if r.nums[23000:] != want or any(
                p["cols"][dst] != "10.0.1.%d" % j
                for p in list(r.last)[-len(want):]):
            raise Fail("1000 frames under %s: rows %s..., %d wanted"
                       % (got[-1]["filter"], r.nums[23000:23003], len(want)))
        for c in cs:
            c.stop()
        print("      4 clients, 5 filters each at once: 20 answers, the last "
              "one live")

        for expr in ("udp", "ip.dst == 10.9.9.9", ""):
            n0 = len(r.replays)
            b.ws.send({"cmd": "filter", "expr": expr})
            m = answer(r, n0, "filter %r" % expr)
            if expr == "ip.dst == 10.9.9.9":
                if m["shown"] != 0 or m["packets"] or m["total"] != 24000:
                    raise Fail("a filter matching nothing: shown %s total %s"
                               % (m["shown"], m["total"]))
            else:
                check_last(m, 24000, expr, "filter %r" % expr)
        n0 = len(b.msgs)
        b.ws.send({"cmd": "stop"})
        b.msg("stop", 5, "stopped", since=n0, frames=24000)
        time.sleep(1)
        try:
            w.feed(udp_records(24001, 100))
        except OSError:
            pass
        time.sleep(2)
        if len(r.nums) != 23000 + len(want):
            raise Fail("rows after stop: %d" % (len(r.nums) - 23000
                                               - len(want)))
        n0 = len(r.replays)
        b.ws.send({"cmd": "filter", "expr": "udp"})
        check_last(answer(r, n0, "udp after stop"), 24000, "udp",
                   "udp after stop")
        print("      udp and \"\" the last 5000, none for no match, stop then "
              "no row, a filter after it")
        r.stop()
        b.stop()
    finally:
        finish(w)


def part_joining(binary):
    w = start(binary, "join")
    over, sent = threading.Event(), [0]

    def pour():
        while not over.is_set() and sent[0] < 400000:
            w.feed(udp_records(sent[0] + 1, 40))
            sent[0] += 40
            time.sleep(0.005)

    feeder = threading.Thread(target=pour, daemon=True)
    feeder.start()
    wrong, seen = [], 0
    try:
        for i in range(60):
            ws = client(w)
            nums = [p["num"] for p in rows(ws.read(0.25))]
            ws.close()
            seen += len(nums)
            twice = len(nums) - len(set(nums))
            lost = nums[-1] - nums[0] + 1 - len(set(nums)) if nums else 0
            if twice or lost or nums != sorted(nums) or not nums:
                wrong.append("client %d: %d rows, %d twice, %d missing"
                             % (i + 1, len(nums), twice, lost))
    finally:
        over.set()
        feeder.join()
        finish(w)
    if wrong:
        raise Fail("%d of 60 clients that join a capture: %s"
                   % (len(wrong), "; ".join(wrong[:6])))
    print("      60 clients joined %d frames as they came, %d rows, each once "
          "and in order" % (sent[0], seen))


class Table(threading.Thread):
    """The rows a page holds, checked as they come: a replay replaces them,
    each other row is the next one its filter takes."""
    TAKES = {"": range(5), "udp": range(5), "ip.dst == 10.0.1.2": (2,),
             "ip.dst == 10.0.1.4 || ip.dst == 10.0.1.1": (1, 4)}

    def __init__(self, w, what):
        super().__init__(daemon=True)
        self.ws, self.what = client(w), what
        self.filter, self.rows, self.wrong, self.nb = "", [], [], 0
        self.replays = 0
        self.halt = False
        self.start()

    def run(self):
        while not self.halt and not self.ws.closed:
            for m in self.ws.read(0.1):
                if m["type"] == "packet_list":
                    self.one(m)
                elif m["type"] == "flow":
                    self.wrong.append("told %s" % m)

    def one(self, m):
        if m.get("replay"):
            self.filter, self.rows = m["filter"], []
            self.replays += 1
        takes = self.TAKES[self.filter]
        for n in (p["num"] for p in m["packets"]):
            if self.rows:
                want = self.rows[-1] + 1
                while want % 5 not in takes:
                    want += 1
            else:
                want = n if n % 5 in takes else -1
            if n != want:
                self.wrong.append("filter %r: row %d where %d comes, %s of %d"
                                  % (self.filter, n, want, "a replay" if
                                     m.get("replay") else "a batch",
                                     len(m["packets"])))
            self.rows.append(n)
            self.nb += 1

    def end(self):
        self.halt = True
        self.join(5)
        self.ws.close()


def part_crossing(binary):
    w = start(binary, "cross")
    over, sent, tables = threading.Event(), [0], []
    saves, joined, asked = [], [0], []

    def pour():
        while not over.is_set() and sent[0] < 100000:
            w.feed(udp_records(sent[0] + 1, 20))
            sent[0] += 20
            time.sleep(0.01)

    def filters(k):
        t = Table(w, "filters %d" % k)
        tables.append(t)
        exprs = sorted(Table.TAKES)
        while not over.is_set():
            k += 1
            t.ws.send({"cmd": "filter", "expr": exprs[k % len(exprs)]})
            asked.append(k)
            time.sleep(0.2)

    def again(k):
        while not over.is_set():
            t = Table(w, "page %d loaded again" % k)
            tables.append(t)
            time.sleep(0.05 + 0.03 * k)
            t.end()
            joined[0] += 1

    def save():
        while not over.is_set():
            time.sleep(0.3)
            try:
                got = http(w, b"GET /save.pcap HTTP/1.1\r\n\r\n")
            except OSError:
                got = b""                  # the 8 places taken: a 503
            body = got.partition(b"\r\n\r\n")[2]
            if not got.startswith(b"HTTP/1.1 200"):
                continue
            nb = (len(body) - 24) // len(udp_records(1, 1))
            if body[24:] != udp_records(1, nb):
                saves.append("a save of %d frames is not the first %d"
                             % (nb, nb))

    w.feed(udp_records(1, 20))
    sent[0] = 20
    stay = Table(w, "the page that stays")
    tables.append(stay)
    jobs = [threading.Thread(target=f, args=a, daemon=True) for f, a in
            ((pour, ()), (filters, (0,)), (filters, (2,)), (again, (0,)),
             (again, (1,)), (save, ()))]
    try:
        for j in jobs:
            j.start()
        time.sleep(12)
        over.set()
        for j in jobs:
            j.join(20)
        # its first list, then one a filter: none on its way after those
        if not until(lambda: stay.replays > len(asked), 60):
            raise Fail("%d filters sent, %d lists told to the page that stays"
                       % (len(asked), stay.replays - 1))
        stay.ws.send({"cmd": "filter", "expr": "udp"})
        last = Table(w, "the last page")
        tables.append(last)
        end = time.time() + 30
        held = [t for t in tables if not t.halt]
        while time.time() < end and any(t.filter != "udp" or t.rows[-1:] !=
                                        [sent[0]] for t in held):
            time.sleep(0.2)
        wrong = ["%s: %s" % (t.what, x) for t in tables for x in t.wrong] + \
            saves
        for t in held:
            if t.rows[-1:] != [sent[0]] or t.filter != "udp" or \
                    len(t.rows) < 5000:
                wrong.append("%s ends with %d rows to %s of the filter %r, "
                             "%d frames sent" % (t.what, len(t.rows),
                                                 t.rows[-1:], t.filter,
                                                 sent[0]))
            t.end()
    finally:
        over.set()
        finish(w)
    if wrong:
        raise Fail("%d wrong: %s" % (len(wrong), "; ".join(wrong[:6])))
    print("      %d frames, %d pages, %d of them loaded again, %d rows, each "
          "once and in order" % (sent[0], len(tables), joined[0],
                                 sum(t.nb for t in tables)))


def part_ending(binary):
    wrong = []
    w = start(binary, "stop", udp_records(1, 100))
    try:
        rds = [Reader(client(w)) for _ in range(3)]
        rds[0].ws.send({"cmd": "stop"})
        for k, rd in enumerate(rds):
            try:
                rd.msg("the stop asked by the page 0, on the page %d" % k, 5,
                       "stopped")
            except Fail as err:
                wrong.append(str(err))
            rd.stop()
    finally:
        finish(w)
    for k in range(5):
        w = start(binary, "end")
        try:
            rd = Reader(client(w))
            w.feed(udp_records(1, 5000))
            w.done.set()
            m = rd.msg("the end of the capture", 30, "stopped",
                       reason="ended")
            settle(rd, 5000, 2, 10)
            nums = [p["num"] for r in rd.replays for p in r["packets"]] \
                + rd.nums
            if nums != list(range(1, 5001)) or m["frames"] != 5000:
                wrong.append("5000 frames then the end: %d rows, %d to %d, "
                             "told %d frames" % (len(nums), nums[0] if nums
                                                 else 0, nums[-1] if nums
                                                 else 0, m["frames"]))
            rd.stop()
        finally:
            finish(w)
    if wrong:
        raise Fail("; ".join(wrong))
    print("      a stop told to the 3 pages, 5000 frames before an end shown "
          "whole, 5 times")


def part_slow(binary):
    w = start(binary, "wsl")
    try:
        r = Reader(w.client())
        s1, s2 = client(w), client(w)
        mark = ti.syslog_mark()
        feed_paced(w, r, 1, 80000)
        in_order(r.nums, 1, 80000, "80000 frames beside 2 clients not reading")
        ws_kerr(mark, w, "2 clients not reading", "is behind", count=2)
        r2 = Reader(s2)
        r2.msg("xon", 60, "flow", state="xon")
        flows = [m for m in r2.msgs if m.get("type") == "flow"]
        xon = [m for m in flows if m["state"] == "xon"][0]
        lost = 80000 - len(r2.nums)
        if flows[0]["state"] != "xoff" or lost <= 0 or xon["dropped"] != lost:
            raise Fail("a client reading late: %s, %d rows not got" % (flows,
                                                                       lost))
        if r2.nums != sorted(set(r2.nums)):
            raise Fail("a client reading late: rows out of order")
        ws_kerr(mark, w, "a client reading late", "served again")
        print("      a client reading late: xoff, then xon with the %d rows "
              "it lost" % lost)
        ws_kerr(mark, w, "a client never reading",
                "took nothing for 30 seconds, closing it", timeout=90)
        closed_within(s1, 15, "a client cut")
        print("      a client never reading: cut after 30 s; the reader lost "
              "nothing")
        r.stop()
        r2.stop()
    finally:
        finish(w)


def part_capacity(binary):
    w = start(binary, "wsg")
    try:
        r = Reader(w.client())
        mark = ti.syslog_mark()
        chunk = udp_records(1, 5000)
        end = time.time() + 600
        def stopped():
            with r.lock:
                return [m for m in r.msgs if m.get("type") == "stopped"]
        while not stopped():
            if time.time() > end:
                raise Fail("capacity: no stop in 600 s, %d rows read"
                           % len(r.nums))
            try:
                w.feed(chunk)
            except OSError:
                break
            time.sleep(0.01)
        m = r.msg("stopped", 30, "stopped", reason="capacity")
        if m["frames"] != 500000:
            raise Fail("capacity: stopped at %s frames" % m["frames"])
        ws_kerr(mark, w, "capacity", "capacity: 500000 packets held")
        print("      stopped at 500000 frames, reason capacity")
        b = Reader(client(w))
        check_last(answer(b, 0, "the history of a new client"), 500000, "",
                   "the history of a new client")
        for cmd, kind, want in (
                ({"cmd": "select", "frame": 500000}, "proto_tree",
                 {"frame": 500000}),
                ({"cmd": "select", "frame": 1}, "error",
                 {"msg": "Frame bytes no longer kept"}),
                ({"cmd": "bytes", "frame": 300001}, "bytes",
                 {"frame": 300001, "len": 60}),
                ({"cmd": "bytes", "frame": 300000}, "error",
                 {"msg": "Frame bytes no longer kept"})):
            n0 = len(b.msgs)
            b.ws.send(cmd)
            b.msg(str(cmd), 10, kind, since=n0, **want)
        n0 = len(b.replays)
        b.ws.send({"cmd": "filter", "expr": "udp"})
        check_last(answer(b, n0, "udp", 120), 500000, "udp",
                   "udp on 500000 frames")
        dst = b.col("Destination")
        n0 = len(b.replays)
        b.ws.send({"cmd": "filter", "expr": "ip.dst == 10.0.1.2"})
        m = answer(b, n0, "ip.dst on 500000 frames", 120)
        nums = [p["num"] for p in m["packets"]]
        if m["shown"] != 5000 or len(nums) != 5000 or nums != sorted(nums) \
                or nums[0] <= 300000 or nums[-1] > 500000 or any(
                    p["cols"][dst] != "10.0.1.2" for p in m["packets"]):
            raise Fail("ip.dst == 10.0.1.2 on 500000 frames: shown %s, rows "
                       "%s to %s" % (m["shown"], nums[:1], nums[-1:]))
        print("      the history, select, bytes at the edge of the ring, two "
              "filters on the full capture")
        r.stop()
        b.stop()
    finally:
        finish(w)


def sub_webshark_saturation():
    binary = webshark_bin()
    steps(("clients, frames, errors, http, headers",
           lambda: part_clients(binary)),
          ("flood", lambda: part_flood(binary)),
          ("joining", lambda: part_joining(binary)),
          ("crossing", lambda: part_crossing(binary)),
          ("ending", lambda: part_ending(binary)),
          ("slow", lambda: part_slow(binary)),
          ("capacity", lambda: part_capacity(binary)))


if __name__ == "__main__":
    run("webshark saturation", sub_webshark_saturation)
