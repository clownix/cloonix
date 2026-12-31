"""translib - what the demos of transport_demo share: the programs they run
in the containers, written here and copied into /root by scp; the cable, an
a2b between the client and the server; the certificate of the server; the
reading of the results. The rest is toylib.py.

Three programs, python3 in the containers:
  quicdemo.py   QUIC on aioquic: an HTTP/3 file server, a timed GET that keeps
                its session ticket, and ten streams of messages; each end
                sends its TLS secrets on the 5-tuple of the connection, so
                the webshark of a lan opens every packet
  flowdemo.py   the standard library only: bulk flows and messages over TCP,
                MPTCP and SCTP, and the same ten streams
  initial.py    the Initial packets of a capture opened with the keys the
                destination connection id gives, RFC 9001
Standard library only, on this side.
"""
import json
import os
import re
import statistics
import tempfile
import threading
from demolib import (
    NET, iperf_idle, run, ssh, story, unavailable, wait_exists)
from toylib import (
    forwarding, need_module, opening, ping, proof, put_any, until, verdict)

# What the demos import from here, toylib re-exported with it.
__all__ = ["forwarding", "opening", "ping", "proof", "put_any", "until",
           "verdict", "SERVER_NAME", "install", "cable", "cable_set",
           "certificate", "json_of", "late", "longest_run", "streams_hit",
           "median", "say", "sink", "samples", "rate", "mptcp_up",
           "send_in_thread", "need_module", "ss_fields", "busiest",
           "iperf_idle", "iperf_mbit", "acked_by_source"]

SERVER_NAME = "www.example"

QUICDEMO = r"""# quicdemo - the QUIC programs of the transport toy, on aioquic.
# quicdemo.py serve CERT KEY PORT DIR LOG     an HTTP/3 file server
# quicdemo.py get HOST PORT PATH OUT TICKET   one GET, timed, a session ticket kept
# quicdemo.py hol-serve MODE PORT             MODE quic or tcp: ten streams, one message every 10 ms
# quicdemo.py hol-get MODE HOST PORT COUNT    receive COUNT messages, print their one-way delays
# Each end sends the secrets of its connection as they come, in datagrams of
# its own 5-tuple: a first byte 0, which every QUIC stack discards, then
# "cloonix keylog" and lines of an SSLKEYLOGFILE; the webshark opens the
# packets with them. Only a demo gives its keys away.
import asyncio
import dataclasses
import json
import os
import pickle
import socket
import ssl
import struct
import sys
import time

from contextlib import asynccontextmanager

from aioquic.asyncio import QuicConnectionProtocol, serve
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import DataReceived, HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from aioquic.quic.connection import QuicConnection
from aioquic.quic.events import ConnectionTerminated, HandshakeCompleted, StreamDataReceived

STREAMS = 10
GAP = 0.01
SIZE = 100
REC = struct.Struct("!HId")


def lane(seq):
    return seq - STREAMS * (seq // STREAMS)


def say(log, **kw):
    kw["t"] = round(time.time(), 3)
    with open(log, "a") as f:
        f.write(json.dumps(kw) + "\n")


class KeyLog:
    def __init__(self, proto):
        self.proto = proto

    def write(self, line):
        paths = self.proto._quic._network_paths
        if paths and self.proto._transport:
            self.proto._transport.sendto(b"\x00cloonix keylog\n" + line.encode(),
                                         paths[0].addr)

    def flush(self):
        pass


class Quic(QuicConnectionProtocol):
    # every connection with a KeyLog of its own, its secrets to its peer
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._quic._configuration = dataclasses.replace(
            self._quic._configuration, secrets_log_file=KeyLog(self))


class FileServer(Quic):
    # GET /<name> answers the file DIR/<name>; every change of the peer
    # address and the resumption of a session are logged.

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._http = None
        self._addr = None

    def datagram_received(self, data, addr):
        if addr != self._addr:
            say(LOG, ev="peer", addr="{}:{}".format(addr[0], addr[1]),
                cid=self._quic.host_cid.hex())
            self._addr = addr
        super().datagram_received(data, addr)

    def quic_event_received(self, event):
        if isinstance(event, HandshakeCompleted):
            say(LOG, ev="handshake", resumed=event.session_resumed,
                early_data=event.early_data_accepted,
                cid=self._quic.host_cid.hex())
        if self._http is None and isinstance(event, StreamDataReceived):
            self._http = H3Connection(self._quic)
        if self._http is None:
            return
        for h in self._http.handle_event(event):
            if isinstance(h, HeadersReceived):
                path = dict(h.headers).get(b":path", b"/").decode()
                name = os.path.join(DIR, os.path.basename(path) or "index.html")
                if os.path.isfile(name):
                    body = open(name, "rb").read()
                    status = b"200"
                else:
                    body = b"not found\n"
                    status = b"404"
                say(LOG, ev="get", path=path, status=status.decode(),
                    bytes=len(body), early=not self._quic._handshake_complete)
                self._http.send_headers(h.stream_id, [
                    (b":status", status),
                    (b"content-length", str(len(body)).encode())])
                self._http.send_data(h.stream_id, body, end_stream=True)
        self.transmit()


TICKETS = {}


@asynccontextmanager
async def connect(host, port, configuration, create_protocol,
                  wait_connected=True, session_ticket_handler=None):
    # The connect of aioquic on an IPv4 socket: its own opens an IPv6
    # one, refused by a kernel without IPv6.
    loop = asyncio.get_running_loop()
    quic = QuicConnection(configuration=configuration,
                          session_ticket_handler=session_ticket_handler)
    transport, protocol = await loop.create_datagram_endpoint(
        lambda: create_protocol(quic), local_addr=("0.0.0.0", 0))
    try:
        protocol.connect((host, port))
        if wait_connected:
            await protocol.wait_connected()
        yield protocol
    finally:
        protocol.close()
        await protocol.wait_closed()
        transport.close()


async def run_serve(cert, key, port):
    cfg = QuicConfiguration(is_client=False, alpn_protocols=H3_ALPN)
    cfg.load_cert_chain(cert, key)
    await serve("0.0.0.0", int(port), configuration=cfg,
                create_protocol=FileServer,
                session_ticket_fetcher=TICKETS.pop,
                session_ticket_handler=lambda t: TICKETS.__setitem__(t.ticket, t))
    await asyncio.Future()


class Getter(Quic):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._http = H3Connection(self._quic)
        self.first = None
        self.got = bytearray()
        self.status = None
        self.done = asyncio.get_event_loop().create_future()

    def quic_event_received(self, event):
        if isinstance(event, ConnectionTerminated) and not self.done.done():
            self.done.set_exception(RuntimeError(event.reason_phrase or "closed"))
        for h in self._http.handle_event(event):
            if isinstance(h, HeadersReceived):
                self.first = self.first or time.time()
                self.status = dict(h.headers).get(b":status", b"").decode()
            elif isinstance(h, DataReceived):
                self.first = self.first or time.time()
                self.got += h.data
            if getattr(h, "stream_ended", False) and not self.done.done():
                self.done.set_result(True)


async def keepalive(c):
    # a PING every half second, as clients do to keep their NAT mapping:
    # after a rebinding the next one goes out by the new mapping
    while True:
        await asyncio.sleep(0.5)
        c._quic.send_ping(0)
        c.transmit()


async def run_get(host, port, path, out, ticket_file):
    cfg = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN,
                            server_name="www.example")
    cfg.verify_mode = ssl.CERT_NONE
    if os.path.exists(ticket_file):
        with open(ticket_file, "rb") as f:
            cfg.session_ticket = pickle.load(f)
    tickets = []
    t0 = time.time()
    async with connect(host, int(port), configuration=cfg,
                       create_protocol=Getter, wait_connected=False,
                       session_ticket_handler=tickets.append) as c:
        sid = c._quic.get_next_available_stream_id()
        c._http.send_headers(sid, [
            (b":method", b"GET"), (b":scheme", b"https"),
            (b":authority", b"www.example"), (b":path", path.encode())],
            end_stream=True)
        c.transmit()
        keep = asyncio.ensure_future(keepalive(c))
        await asyncio.wait_for(c.done, 600)
        keep.cancel()
        t1 = time.time()
        await asyncio.sleep(0.3)
        tls = c._quic.tls
        res = {"status": c.status, "bytes": len(c.got),
               "first_byte_ms": round((c.first - t0) * 1000, 1),
               "total_ms": round((t1 - t0) * 1000, 1),
               "resumed": tls.session_resumed,
               "early_data": tls.early_data_accepted}
        c.close()
    with open(out, "wb") as f:
        f.write(bytes(c.got))
    if tickets:
        with open(ticket_file, "wb") as f:
            pickle.dump(tickets[-1], f)
    print(json.dumps(res))


def record(stream, seq):
    return REC.pack(stream, seq, time.time()).ljust(SIZE, b".")


class HolServer(Quic):
    # The client opens the ten streams; then one message every GAP, stream
    # after stream, each message flushed in its own packet.

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.ids = []
        self.seq = 0

    def quic_event_received(self, event):
        if isinstance(event, StreamDataReceived) and event.stream_id not in self.ids:
            self.ids.append(event.stream_id)
            if len(self.ids) == STREAMS:
                self.tick()

    def tick(self):
        if self._quic._close_event is not None:
            return
        sid = self.ids[lane(self.seq)]
        self._quic.send_stream_data(sid, record(lane(self.seq), self.seq))
        self.transmit()
        self.seq += 1
        asyncio.get_event_loop().call_later(GAP, self.tick)


class HolClient(Quic):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.buf = {}
        self.delays = {}

    def quic_event_received(self, event):
        if isinstance(event, StreamDataReceived):
            b = self.buf.get(event.stream_id, b"") + event.data
            while len(b) >= SIZE:
                stream, seq, sent = REC.unpack_from(b)
                self.delays[seq] = (stream, time.time() - sent)
                b = b[SIZE:]
            self.buf[event.stream_id] = b


async def tcp_serve(port):
    async def one(reader, writer):
        await reader.readexactly(2)
        sock = writer.get_extra_info("socket")
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        seq = 0
        while not writer.is_closing():
            writer.write(record(lane(seq), seq))
            seq += 1
            await asyncio.sleep(GAP)
    srv = await asyncio.start_server(one, "0.0.0.0", int(port))
    async with srv:
        await srv.serve_forever()


async def quic_hol_serve(port):
    cfg = QuicConfiguration(is_client=False, alpn_protocols=["hol"])
    cfg.load_cert_chain("/root/cert.pem", "/root/key.pem")
    await serve("0.0.0.0", int(port), configuration=cfg, create_protocol=HolServer)
    await asyncio.Future()


async def hol_get(mode, host, port, count):
    count = int(count)
    if mode == "tcp":
        reader, writer = await asyncio.open_connection(host, int(port))
        writer.write(b"go")
        delays = {}
        while len(delays) < count:
            b = await reader.readexactly(SIZE)
            stream, seq, sent = REC.unpack_from(b)
            delays[seq] = (stream, time.time() - sent)
        writer.close()
    else:
        cfg = QuicConfiguration(is_client=True, alpn_protocols=["hol"])
        cfg.verify_mode = ssl.CERT_NONE
        async with connect(host, int(port), configuration=cfg,
                           create_protocol=HolClient) as c:
            for _ in range(STREAMS):
                c._quic.send_stream_data(c._quic.get_next_available_stream_id(), b"go")
            c.transmit()
            while len(c.delays) < count:
                await asyncio.sleep(0.05)
            delays = c.delays
            c.close()
    seqs = sorted(delays)[:count]
    print(json.dumps([[delays[s][0], round(delays[s][1] * 1000, 2)] for s in seqs]))


def main():
    global LOG, DIR
    a = sys.argv[1:]
    if a[0] == "serve":
        LOG, DIR = a[5], a[4]
        asyncio.run(run_serve(a[1], a[2], a[3]))
    elif a[0] == "get":
        asyncio.run(run_get(*a[1:6]))
    elif a[0] == "hol-serve":
        asyncio.run(tcp_serve(a[2]) if a[1] == "tcp" else quic_hol_serve(a[2]))
    elif a[0] == "hol-get":
        asyncio.run(hol_get(*a[1:5]))


main()
"""

FLOWDEMO = r"""# flowdemo - the stdlib programs of the transport toy: bulk flows over TCP,
# MPTCP or SCTP, numbered messages, and ten streams of messages.
# flowdemo.py sink PROTO PORT LOG              count what arrives, a json line a second
# flowdemo.py send PROTO HOST PORT SECONDS     send as fast as allowed
# flowdemo.py msgsink PROTO PORT LOG           numbered messages: seq and arrival time
# flowdemo.py msgsend PROTO HOST PORT COUNT    COUNT messages, one every 10 ms,
#                                              the connection then kept 10 min
# flowdemo.py hol-serve PROTO PORT             ten streams, one message every 10 ms
# flowdemo.py hol-get PROTO HOST PORT COUNT    their one-way delays, json
# PROTO is tcp, mptcp or sctp.
import json
import os
import socket
import struct
import sys
import threading
import time

IPPROTO_MPTCP = 262
IPPROTO_SCTP = 132
SCTP_NODELAY = 3
SCTP_INITMSG = 2
SCTP_SNDINFO = 2
STREAMS = 10
GAP = 0.01
SIZE = 100
KEEP = 600
REC = struct.Struct("!HId")


def lane(seq):
    return seq - STREAMS * (seq // STREAMS)


def make(proto):
    num = {"tcp": socket.IPPROTO_TCP, "mptcp": IPPROTO_MPTCP,
           "sctp": IPPROTO_SCTP}[proto]
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM, num)
    if proto == "sctp":
        s.setsockopt(IPPROTO_SCTP, SCTP_NODELAY, 1)
        s.setsockopt(IPPROTO_SCTP, SCTP_INITMSG,
                     struct.pack("=HHHH", STREAMS, STREAMS, 0, 0))
    else:
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s


def listener(proto, port):
    s = make(proto)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", int(port)))
    s.listen(8)
    return s


def write(log, obj):
    with open(log, "a") as f:
        f.write(json.dumps(obj) + "\n")


def sink(proto, port, log):
    srv = listener(proto, port)
    while True:
        c, addr = srv.accept()
        threading.Thread(target=sink_one, args=(c, log), daemon=True).start()


def sink_one(c, log):
    total, nxt = 0, time.time() + 1
    c.settimeout(0.2)
    while True:
        try:
            b = c.recv(65536)
            if not b:
                break
            total += len(b)
        except socket.timeout:
            pass
        except OSError:
            break
        if time.time() >= nxt:
            write(log, {"t": round(time.time(), 2), "bytes": total})
            nxt += 1
    write(log, {"t": round(time.time(), 2), "bytes": total, "end": True})


def send(proto, host, port, seconds):
    s = make(proto)
    s.connect((host, int(port)))
    buf = b"x" * 16384
    end = time.time() + float(seconds)
    sent = 0
    s.settimeout(1)
    while time.time() < end:
        try:
            sent += s.send(buf)
        except socket.timeout:
            pass
    # linger 0: closed with a reset, what is still queued is dropped
    s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    s.close()
    print(json.dumps({"sent": sent, "seconds": float(seconds)}))


def msgsink(proto, port, log):
    srv = listener(proto, port)
    c, addr = srv.accept()
    while True:
        b = c.recv(SIZE)
        if not b:
            break
        if len(b) < SIZE and proto != "sctp":
            b += c.recv(SIZE - len(b), socket.MSG_WAITALL)
        stream, seq, sent = REC.unpack_from(b)
        write(log, {"seq": seq, "t": round(time.time(), 3)})


def msgsend(proto, host, port, count):
    s = make(proto)
    s.connect((host, int(port)))
    for seq in range(int(count)):
        s.send(REC.pack(0, seq, time.time()).ljust(SIZE, b"."))
        time.sleep(GAP)
    time.sleep(2)
    # detached, the connection kept KEEP s: its paths stay in /proc
    if os.fork():
        os._exit(0)
    os.setsid()
    nul = os.open(os.devnull, os.O_RDWR)
    for fd in (0, 1, 2):
        os.dup2(nul, fd)
    time.sleep(KEEP)
    s.close()


def to_stream(s, proto, stream, data):
    if proto == "sctp":
        info = struct.pack("=HHIIi", stream, 0, 0, 0, 0)
        s.sendmsg([data], [(IPPROTO_SCTP, SCTP_SNDINFO, info)])
    else:
        s.sendall(data)


def hol_serve(proto, port):
    srv = listener(proto, port)
    while True:
        c, addr = srv.accept()
        c.recv(2)
        seq = 0
        try:
            while True:
                to_stream(c, proto, lane(seq),
                          REC.pack(lane(seq), seq, time.time()).ljust(SIZE, b"."))
                seq += 1
                time.sleep(GAP)
        except OSError:
            c.close()


def hol_get(proto, host, port, count):
    s = make(proto)
    s.connect((host, int(port)))
    s.send(b"go")
    delays = []
    while len(delays) < int(count):
        b = s.recv(SIZE)
        if len(b) < SIZE and proto != "sctp":
            b += s.recv(SIZE - len(b), socket.MSG_WAITALL)
        stream, seq, sent = REC.unpack_from(b)
        delays.append([seq, stream, round((time.time() - sent) * 1000, 2)])
    s.close()
    delays.sort()
    print(json.dumps([[d[1], d[2]] for d in delays]))


def main():
    a = sys.argv[1:]
    fn = {"sink": sink, "send": send, "msgsink": msgsink, "msgsend": msgsend,
          "hol-serve": hol_serve, "hol-get": hol_get}[a[0]]
    fn(*a[1:])


main()
"""

INITIAL = r"""# initial - the QUIC Initial packets of a capture, opened with the keys
# anyone derives from the destination connection id, RFC 9001 section 5.2.
# initial.py PCAP PORT
# Prints a json object: what each Initial packet carries, the server name and
# the ALPN of the ClientHello, the cipher of the ServerHello, and the count of
# the packets these keys cannot open.
import json
import struct
import sys

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.hmac import HMAC

SALT_V1 = bytes.fromhex("38762cf7f55934b34d179ae6a4c80cadccbb7f0a")


def hkdf_extract(salt, ikm):
    h = HMAC(salt, hashes.SHA256())
    h.update(ikm)
    return h.finalize()


def expand_label(secret, label, length):
    full = b"tls13 " + label.encode()
    info = struct.pack("!HB", length, len(full)) + full + b"\x00"
    out, block, i = b"", b"", 1
    while len(out) < length:
        h = HMAC(secret, hashes.SHA256())
        h.update(block + info + bytes([i]))
        block = h.finalize()
        out += block
        i += 1
    return out[:length]


def keys(dcid, side):
    secret = expand_label(hkdf_extract(SALT_V1, dcid), side, 32)
    return (expand_label(secret, "quic key", 16),
            expand_label(secret, "quic iv", 12),
            expand_label(secret, "quic hp", 16))


def varint(b, i):
    n = 1 << (b[i] >> 6)
    v = b[i] & 0x3f
    for k in range(1, n):
        v = (v << 8) | b[i + k]
    return v, i + n


def udp_payloads(path, port):
    # (to_server, payload) of every udp datagram of the port, ipv4 over
    # ethernet or linux cooked.
    data = open(path, "rb").read()
    magic = struct.unpack_from("<I", data)[0]
    endian = "<" if magic in (0xa1b2c3d4, 0xa1b23c4d) else ">"
    link = struct.unpack_from(endian + "I", data, 20)[0]
    off = 24
    while off + 16 <= len(data):
        incl = struct.unpack_from(endian + "I", data, off + 8)[0]
        pkt = data[off + 16:off + 16 + incl]
        off += 16 + incl
        l2 = 14 if link == 1 else 16 if link == 113 else 0
        if len(pkt) < l2 + 28 or pkt[l2] >> 4 != 4 or pkt[l2 + 9] != 17:
            continue
        ip = l2 + (pkt[l2] & 15) * 4
        sport, dport = struct.unpack_from("!HH", pkt, ip)
        if int(port) in (sport, dport):
            yield dport == int(port), pkt[ip + 8:]


def open_packet(dgram, start, key, iv, hp):
    # One long header Initial at start: (packet number, plaintext, end).
    b = bytearray(dgram)
    i = start + 5
    dl = b[i]
    i += 1 + dl
    sl = b[i]
    i += 1 + sl
    tl, i = varint(b, i)
    i += tl
    length, i = varint(b, i)
    pn_off, end = i, i + length
    sample = bytes(b[pn_off + 4:pn_off + 20])
    enc = Cipher(algorithms.AES(hp), modes.ECB()).encryptor()
    mask = enc.update(sample) + enc.finalize()
    b[start] ^= mask[0] & 0x0f
    pn_len = (b[start] & 3) + 1
    pn = 0
    for k in range(pn_len):
        b[pn_off + k] ^= mask[1 + k]
        pn = (pn << 8) | b[pn_off + k]
    head = bytes(b[start:pn_off + pn_len])
    nonce = bytes(x ^ y for x, y in zip(iv, pn.to_bytes(12, "big")))
    plain = AESGCM(key).decrypt(nonce, bytes(b[pn_off + pn_len:end]), head)
    return pn, plain, end


def crypto_frames(plain):
    # (offset, data) of the CRYPTO frames; PADDING, PING, ACK skipped.
    out, i = [], 0
    while i < len(plain):
        t = plain[i]
        if t in (0x00, 0x01):
            i += 1
        elif t in (0x02, 0x03):
            i += 1
            _, i = varint(plain, i)
            _, i = varint(plain, i)
            n, i = varint(plain, i)
            _, i = varint(plain, i)
            for _ in range(n):
                _, i = varint(plain, i)
                _, i = varint(plain, i)
            if t == 0x03:
                for _ in range(3):
                    _, i = varint(plain, i)
        elif t == 0x06:
            o, i = varint(plain, i + 1)
            n, i = varint(plain, i)
            out.append((o, plain[i:i + n]))
            i += n
        else:
            break
    return out


def hello(msg):
    # server name, alpn, groups offered, cipher of a Client or ServerHello.
    res = {}
    kind = msg[0]
    p = 4 + 2 + 32
    p += 1 + msg[p]
    if kind == 1:
        n = struct.unpack_from("!H", msg, p)[0]
        p += 2 + n
        p += 1 + msg[p]
    else:
        res["cipher"] = "0x{:04x}".format(struct.unpack_from("!H", msg, p)[0])
        p += 3
    ext_end = p + 2 + struct.unpack_from("!H", msg, p)[0]
    p += 2
    while p + 4 <= ext_end:
        et, el = struct.unpack_from("!HH", msg, p)
        body = msg[p + 4:p + 4 + el]
        if et == 0 and len(body) > 5:
            res["server_name"] = body[5:5 + struct.unpack_from("!H", body, 3)[0]].decode()
        elif et == 16:
            names, q = [], 2
            while q < len(body):
                names.append(body[q + 1:q + 1 + body[q]].decode())
                q += 1 + body[q]
            res["alpn"] = names
        elif et == 51 and kind == 1:
            groups, q = [], 2
            while q + 4 <= len(body):
                g, n = struct.unpack_from("!HH", body, q)
                groups.append("0x{:04x}".format(g))
                q += 4 + n
            res["key_shares"] = groups
        p += 4 + el
    return res


def main():
    path, port = sys.argv[1], sys.argv[2]
    dcid = None
    sides = {True: ([], "client in"), False: ([], "server in")}
    packets, closed = [], 0
    for to_server, d in udp_payloads(path, port):
        start = 0
        while start < len(d):
            first = d[start]
            if not first & 0x80:
                closed += 1
                break
            ptype = (first >> 4) & 3
            ver = struct.unpack_from("!I", d, start + 1)[0]
            dl = d[start + 5]
            if dcid is None and to_server and ptype == 0:
                dcid = d[start + 6:start + 6 + dl]
            if ptype != 0 or dcid is None:
                closed += 1
                i = start + 6 + dl
                i += 1 + d[i]
                if ptype == 0:
                    tl, i = varint(d, i)
                    i += tl
                length, i = varint(d, i)
                start = i + length
                continue
            frames, label = sides[to_server]
            pn, plain, start = open_packet(d, start, *keys(dcid, label))
            got = crypto_frames(plain)
            frames += got
            packets.append({"from": "client" if to_server else "server",
                            "version": "0x{:08x}".format(ver), "pn": pn,
                            "crypto_bytes": sum(len(x) for _, x in got)})
    res = {"dcid": dcid.hex() if dcid else None, "initial_packets": packets,
           "closed_packets": closed}
    for to_server, (frames, _) in sides.items():
        stream = bytearray()
        for o, x in sorted(frames):
            if o <= len(stream):
                stream[o:o + len(x)] = x
        if len(stream) >= 4 and len(stream) >= 4 + int.from_bytes(stream[1:4], "big"):
            key = "client_hello" if to_server else "server_hello"
            res[key] = hello(bytes(stream[:4 + int.from_bytes(stream[1:4], "big")]))
    print(json.dumps(res))


main()
"""

PROGRAMS = {"quicdemo.py": QUICDEMO, "flowdemo.py": FLOWDEMO,
            "initial.py": INITIAL}


def install(node, *names):
    """The programs named copied into /root of node: written on this side
    first, so the scp line can be pasted."""
    here = os.path.join(tempfile.gettempdir(),
                        "transport_demo_%s" % os.environ.get("USER", "root"))
    os.makedirs(here, exist_ok=True)
    for name in names:
        path = os.path.join(here, name)
        with open(path, "w") as f:
            f.write(PROGRAMS[name])
        r = run("cloonix cli %s scp %s %s:/root" % (NET, path, node), check=False)
        if r.returncode:
            raise RuntimeError("scp of %s into %s refused: %s" % (
                name, node, (r.stdout + r.stderr).strip() or "no reason"))


def cable(name, lan_a, lan_b):
    """An a2b between two lans: side A on lan_a, side B on lan_b."""
    r = run("cloonix cli %s add a2b %s" % (NET, name), check=False)
    if r.returncode or not wait_exists(name, 20):
        raise RuntimeError("the server would not add the a2b %s: %s" % (
            name, (r.stdout + r.stderr).strip() or "no reason"))
    for side, lan in (("A", lan_a), ("B", lan_b)):
        r = run("cloonix cli %s plug %s %s %s" % (NET, name, side, lan), check=False)
        if r.returncode:
            raise RuntimeError("plug %s %s %s refused: %s" % (
                name, side, lan, (r.stdout + r.stderr).strip()))


def cable_set(name, way, **settings):
    """way A2B, B2A or both; delay in ms, loss in 1/10000, rate in kB/s,
    qsize in kB. rate first: a rate sizes the queue again."""
    keys = sorted(settings, key=lambda k: k != "rate")
    for w in (("A2B", "B2A") if way == "both" else (way,)):
        for k in keys:
            r = run("cloonix cli %s cnf %s %s %s=%d" % (NET, name, w, k,
                                                        settings[k]), check=False)
            if r.returncode:
                raise RuntimeError("the a2b %s refused %s %s=%d: %s" % (
                    name, w, k, settings[k], (r.stdout + r.stderr).strip()))


def certificate(node):
    """/root/key.pem and /root/cert.pem of node, a P-256 key and a
    certificate of SERVER_NAME signed by itself; the pem of the certificate
    returned, for the clients to trust."""
    ssh(node, "openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 "
              "-nodes -keyout /root/key.pem -out /root/cert.pem -days 30 "
              "-subj /CN=%s -addext subjectAltName=DNS:%s 2>/dev/null"
              % (SERVER_NAME, SERVER_NAME))
    return ssh(node, "cat /root/cert.pem")


def json_of(node, cmd):
    """The last line of the output of cmd that parses as json, None if none."""
    out = ssh(node, cmd, check=False)
    for line in reversed(out.strip().split("\n")):
        try:
            return json.loads(line)
        except ValueError:
            continue
    return None


def median(values):
    return statistics.median(values) if values else 0


def late(delays, margin=30):
    """The messages of [[stream, ms], ...] more than margin ms over the
    fastest one: those that waited for something."""
    base = min(ms for _s, ms in delays)
    return [i for i, (_s, ms) in enumerate(delays) if ms > base + margin]


def longest_run(indexes):
    """The longest run of consecutive message numbers among indexes."""
    best = run_len = 0
    prev = None
    for i in indexes:
        run_len = run_len + 1 if prev is not None and i == prev + 1 else 1
        best = max(best, run_len)
        prev = i
    return best


def streams_hit(delays, indexes):
    return sorted(set(delays[i][0] for i in indexes))


def say(line):
    """One line of result in the Comments panel, a blank line after it."""
    story("    %s" % line)
    story()


def sink(node, proto, port, log):
    """flowdemo.py sink on node, in the background: a json line a second,
    the bytes received so far, into log."""
    ssh(node, "rm -f %s; nohup python3 /root/flowdemo.py sink %s %d %s "
              "</dev/null >/dev/null 2>&1 &" % (log, proto, port, log))


def samples(node, log):
    """[(time, bytes received)] of a sink log."""
    out = []
    for line in ssh(node, "cat %s" % log, check=False).split("\n"):
        try:
            d = json.loads(line)
            out.append((d["t"], d["bytes"]))
        except (ValueError, KeyError):
            continue
    return out


def rate(points, t0=None, t1=None):
    """kB/s between t0 and t1 of [(time, bytes)], 0 if fewer than 2."""
    pts = [p for p in points if (t0 is None or p[0] >= t0)
           and (t1 is None or p[0] <= t1)]
    if len(pts) < 2 or pts[-1][0] <= pts[0][0]:
        return 0
    return (pts[-1][1] - pts[0][1]) / (pts[-1][0] - pts[0][0]) / 1000


def mptcp_up(client, server, signal):
    """MPTCP on the two machines: both accept two subflows; server announces
    signal, its second address, with ADD_ADDR. Unavailable when the host
    kernel has no MPTCP."""
    probe = ssh(client, "python3 -c 'import socket; socket.socket(2, 1, 262)' "
                        "2>&1 && echo yes", check=False)
    if "yes" not in probe:
        unavailable("the host kernel gives no MPTCP socket (CONFIG_MPTCP, "
                    "linux 5.6 and later):\n%s" % probe.strip())
    for node in (client, server):
        ssh(node, "sysctl -w net.mptcp.enabled=1 >/dev/null; "
                  "ip mptcp limits set subflow 2 add_addr_accepted 2")
    ssh(server, "ip mptcp endpoint add %s signal" % signal)


def send_in_thread(node, proto, dest, port, seconds):
    """flowdemo.py send, in a thread: the thread is returned, its json in
    thread.result once joined."""
    t = threading.Thread(target=lambda: setattr(t, "result", ssh(
        node, "python3 /root/flowdemo.py send %s %s %d %d"
        % (proto, dest, port, seconds), check=False)))
    t.result = ""
    t.start()
    return t


def ss_fields(line):
    """Of an info line of ss -ti: the algorithm, rtt, cwnd, pacing and
    delivery rates, retransmissions."""
    words = line.split()
    out = [w for w in words if w in ("cubic", "bbr", "reno")]
    for i, w in enumerate(words):
        if w.startswith(("rtt:", "cwnd:", "retrans:")):
            out.append(w)
        elif w in ("pacing_rate", "delivery_rate") and i + 1 < len(words):
            out.append("%s %s" % (w, words[i + 1]))
    return " ".join(out)


def busiest(ss, algo):
    """The info line of ss -ti with algo that acked the most bytes: the
    data connection of iperf3, not its control one."""
    best, most = "", -1
    for line in ss.split("\n"):
        if algo not in line:
            continue
        acked = re.search(r"bytes_acked:(\d+)", line)
        n = int(acked.group(1)) if acked else 0
        if n > most:
            best, most = line.strip(), n
    return best


def iperf_mbit(result):
    """(Mbit/s received, what iperf3 said when it failed) of iperf3 -J."""
    try:
        end = result["end"]
        bps = (end.get("sum_received") or end["sum"])["bits_per_second"]
    except (KeyError, TypeError):
        bps = 0
    if not isinstance(result, dict):
        return 0, "no json from iperf3"
    return bps / 1e6, result.get("error", "")


def acked_by_source(ss):
    """{source address: bytes acked} of ss -tinH: the subflows of an MPTCP
    connection, one per path."""
    out, src = {}, None
    for line in ss.split("\n"):
        if line[:1].strip():
            addr = re.findall(r"(\d+\.\d+\.\d+\.\d+):\d+", line)
            src = addr[0] if addr else None
        elif src:
            acked = re.search(r"bytes_acked:(\d+)", line)
            out[src] = out.get(src, 0) + (int(acked.group(1)) if acked else 0)
            src = None
    return out
