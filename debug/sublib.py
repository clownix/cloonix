"""sublib - what every sub_*.py shares: the testitall helpers, a kvm that
boots, a cleanup of the names a sub uses, the https of the web port, a
websocket client, and a webshark of its own fed by the test.

    ./sub_<name>.py [net] [peer]          defaults: nemo mito

Not a test: it has no main.
"""
import atexit
import base64
import collections
import glob
import importlib
import json
import os
import re
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import traceback

import kerr_triage
import points
import testitall as ti
from testitall import (cli, must, ssh, Fail, show, wait_answer, wait_topo, in_bulk,
                       add_cnt, snf_on, address, ping, ping_stats, Sniff, expect_count, in_topo,
                       topo, ftopo, erase, cfg_value, sudo, sudo_ok,
                       host_v6, host_port_free, NET, PEER, CNT_ROOTFS,
                       KVM_ROOTFS, FLOW_ROOTFS, PERF_ROOTFS, CLOONIX, TOY,
                       shared_file,
                       Skip, need_kvm, need_bulk, no_kvm, NO_KVM,
                       pgrep, cmdline, carries, spare_if, spare_done,
                       phy_name, phy_far, proxy_dir, lib_cloonix, skipped)

BULK = ti.BULK
WEBSHARK = [os.environ.get("TESTITALL_WEBSHARK", ""),
            "/usr/libexec/cloonix/cloonfs/bin/jscloonix/cloonix-webshark"]
BT = [os.environ.get("TESTITALL_BT", ""),
      "/usr/libexec/cloonix/cloonfs/bin/cloonix-bt-air"]
# the selftests of the sat, the lte, the nr and the bt, in no delivery:
# doitall leaves them in this file beside the bundle
DEBUG_TGZ = os.environ.get("TESTITALL_DEBUG",
                           os.path.expanduser("~/cloonix-debug.tar.gz"))
BOOT = int(os.environ.get("TESTITALL_BOOT", "240"))


def nothing_left():
    """At the exit of a sub that failed, its report given: what it left
    would fail those after it."""
    for net in (NET, PEER):
        try:
            erase(net)
        except (Fail, OSError) as err:
            print("the objects of the failed sub stay on %s: %s" % (net, err))


def run(name, fn):
    def played():
        try:
            fn()
        except Skip:
            raise
        except BaseException:
            atexit.register(nothing_left)
            raise
    ti.run_checks([(name, played)], "%s on %s, peer %s" % (name, NET, PEER),
                  "SUB OK")


def steps(*todo, mend=None):
    """The steps of a sub, a function t_<name> or a pair (name, function),
    each played even after one that fails: its failure told whole with the
    last commands given, then mend(), if any, puts back what the steps
    after it stand on. A mend that fails ends the steps. Every failure is
    raised together at the end, one line each."""
    failed = []
    for step in todo:
        name, fn = step if isinstance(step, tuple) else (step.__name__[2:],
                                                          step)
        print("    %s" % name)
        points.check(name, NET, PEER)
        try:
            fn()
            continue
        except Skip as why:
            ti.skipped(name, why)
            continue
        except Fail as err:
            text = str(err)
        except Exception as err:
            text = "a python error of the test, %s: %s\n%s" % (
                type(err).__name__, err, traceback.format_exc().rstrip())
        failed.append((name, text.strip().splitlines()[0][:200]))
        print("      STEP %s FAILED, the steps go on:" % name)
        print("        %s" % text.replace("\n", "\n        "))
        print("      the last commands given:")
        for line in ti.LAST:
            print(line)
        if mend is None:
            continue
        print("      put back for the steps after it")
        try:
            mend()
        except Exception as err:
            failed.append(("put back after %s" % name, str(err).strip()
                           .splitlines()[0][:200]))
            print("      the put back failed, the steps end: %s" % err)
            break
    if failed:
        raise Fail("%d step(s) failed: %s; each told above with its last "
                   "commands\n%s" % (len(failed), ", ".join(n for n, _ in
                                                            failed),
                                     "\n".join("%s: %s" % f for f in failed)))


def each(what, cases, check):
    """check(case) for every case of a table, a Fail noted and the next case
    checked: one Fail at the end names every wrong one, one run every fix."""
    wrong = []
    for case in cases:
        try:
            check(case)
        except Fail as err:
            wrong.append(str(err))
    if wrong:
        raise Fail("%d of the %d %s wrong:\n%s"
                   % (len(wrong), len(cases), what, "\n".join(wrong)))


# the origin of the map of a net as it starts: a test that moves it puts
# it back
MAP_ORIGIN = ("lat=51.4779", "lon=0")


def clean(*names):
    """Delete the names a sub uses, so it runs after a failed run too."""
    for n in names:
        if in_topo(n):
            cli("del", n, quiet=True)
    for n in names:
        wait_topo(n, False)


def client_modules(*names):
    """Those modules of the client that runs, cloonix_<name>.py beside it."""
    path = os.environ.get("CLOONIX_CLIENT") or shutil.which("cloonix")
    if not path:
        raise Fail("no cloonix client: CLOONIX_CLIENT unset, none in PATH")
    here = os.path.dirname(os.path.realpath(path))
    if here not in sys.path:
        sys.path.insert(0, here)
    return [importlib.import_module("cloonix_" + n) for n in names]


def has(node, tool):
    """That program is in the image of node."""
    return bool(ssh(node, "command -v %s" % tool, check=False,
                    quiet=True).strip())


def need_in(node, tool):
    """A check ends here when the image of node lacks that program, the
    self_rootfs of a toy most often."""
    if not has(node, tool):
        raise Skip("no %s in the image of %s" % (tool, node))


def images():
    return must(cli("dump", "images", quiet=True), "dump images").split()



def cnt_image_copy(dst, image=None):
    """A writable copy of a cnt image of bulk under a new name: cp -a of
    the directory when bulk holds one, an extraction of <image>.tar.gz
    as this user otherwise. Either is a directory --persistent takes."""
    image = image or CNT_ROOTFS
    if image == "self_rootfs":
        raise Skip("self_rootfs is the root of the toy, no directory of "
                   "bulk to copy for --persistent")
    src = os.path.join(BULK, image)
    tgz = src + ".tar.gz"
    if os.path.isdir(src):
        show("cp -a %s %s" % (src, dst))
        r = subprocess.run(["cp", "-a", "--reflink=auto", src, dst],
                           capture_output=True, text=True)
        if r.returncode:
            raise Fail("cp %s: %s" % (src, r.stderr.strip()))
    elif os.path.isfile(tgz):
        show("mkdir %s && tar --no-same-owner -xzf %s -C %s" % (dst, tgz, dst))
        os.mkdir(dst)
        r = subprocess.run(["tar", "--no-same-owner", "-xzf", tgz, "-C", dst],
                           capture_output=True, text=True)
        if r.returncode:
            raise Fail("tar %s: %s" % (tgz, r.stderr.strip()))
    else:
        raise Fail("%s is in bulk neither as a directory nor as a tar.gz"
                   % image)


def kvm(name, *args, eth="s", ram=1024, cpu=1, rootfs=None):
    """eth: one letter an eth, s sniffed, v not."""
    need_kvm()
    must(cli("add", "kvm", name, "ram=%d" % ram, "cpu=%d" % cpu,
             "eth=%d" % len(eth), *args, rootfs or KVM_ROOTFS),
         "add kvm %s" % name)
    wait_answer(name, timeout=BOOT)
    snf_on(name, eth)


def kvm_or_cnt(name, *args, eth="s"):
    """A kvm, or in a run that makes none a cnt of the same eths and args."""
    if KVM_ROOTFS:
        kvm(name, *args, eth=eth)
        return
    print("      %s is a cnt: %s" % (name, NO_KVM))
    add_cnt(name, eth, args)
    wait_answer(name)


def delete(name):
    must(cli("del", name), "del %s" % name)
    wait_topo(name, False, timeout=60)


def dump_list():
    return must(cli("dump", "commands", quiet=True), "dump commands")


def raw_rpc(msg, wait=3):
    """Every json the server sends back to one verbatim message."""
    show("cloonix --raw --wait %d cli %s rpc '%s'" % (wait, NET, msg))
    r = subprocess.run(CLOONIX + ["--raw", "--wait", str(wait), "cli",
                                  NET, "rpc", msg],
                       capture_output=True, text=True, stdin=subprocess.DEVNULL)
    out, dec, pos = [], json.JSONDecoder(), 0
    text = r.stdout
    while pos < len(text):
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if pos >= len(text):
            break
        try:
            obj, pos = dec.raw_decode(text, pos)
        except ValueError:
            break
        out.append(obj)
    return out


class Web:
    """The https port of the net, as the browser uses it."""

    def __init__(self):
        self.port = cfg_value(NET, "cloonix_web")
        self.passwd = cfg_value(NET, "cloonix_passwd")
        if not self.port or not self.passwd:
            raise Fail("no cloonix_web or cloonix_passwd for %s in cloonix.cfg"
                       % NET)
        self.host = "127.0.0.1:%s" % self.port
        self.auth = base64.b64encode(("%s:%s" % (NET, self.passwd))
                                     .encode()).decode()

    def _sock(self):
        ctx = ssl.create_default_context()
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        s = socket.create_connection(("127.0.0.1", int(self.port)), timeout=15)
        return ctx.wrap_socket(s)

    def request(self, method, path, body=None, origin=None, auth=True,
                quiet=False, raw=False, more=()):
        """(status, body) of one request, connection closed after; the body
        as bytes when raw; more, other header lines."""
        if not quiet:
            show("curl -k -X %s %s https://%s%s" % (method, "-d '%s'" % body
                                                   if body else "", self.host,
                                                   path))
        hdr = ["%s %s HTTP/1.1" % (method, path), "Host: " + self.host,
               "Connection: close"] + list(more)
        if auth:
            hdr.append("Authorization: Basic " + self.auth)
        if origin:
            hdr.append("Origin: " + origin)
        data = (body or "").encode()
        if body is not None:
            hdr.append("Content-Length: %d" % len(data))
        s = self._sock()
        try:
            s.sendall(("\r\n".join(hdr) + "\r\n\r\n").encode() + data)
            got = b""
            while True:
                try:
                    chunk = s.recv(65536)
                except socket.timeout:
                    break
                if not chunk:
                    break
                got += chunk
        finally:
            s.close()
        head, _, rest = got.partition(b"\r\n\r\n")
        try:
            status = int(head.split()[1])
        except (IndexError, ValueError):
            raise Fail("%s %s: no http status in %r" % (method, path, got[:80]))
        return status, rest if raw else rest.decode(errors="replace")

    def ws(self, path, quiet=False):
        """A websocket of the page at path, past its 101."""
        if not quiet:
            show("websocket https://%s%s" % (self.host, path))
        return WsClient(self._sock(), path, self.host,
                        ["Authorization: Basic " + self.auth])

    def websocket(self, path):
        """The first text frame of a websocket at path."""
        ws = self.ws(path)
        try:
            got = ws.frames(15, first=True)
            if not got:
                raise Fail("websocket %s: no frame in 15 s" % path)
            op, payload = got[0]
            if op != 1:
                raise Fail("websocket %s: first frame is opcode %d, not text"
                           % (path, op))
            return payload.decode(errors="replace")
        finally:
            ws.close()


class WsClient:
    """A websocket client on a connected socket, unix or tls: the upgrade,
    then frames sent masked as a browser masks them. One thread may read
    while another sends: io keeps them apart, as a tls socket needs."""

    def __init__(self, sock, path="/ws", host="x", headers=()):
        self.s = sock
        self.io = threading.Lock()
        self.s.settimeout(15)
        key = base64.b64encode(os.urandom(16)).decode()
        hdr = ["GET %s HTTP/1.1" % path, "Host: " + host,
               "Upgrade: websocket", "Connection: Upgrade",
               "Sec-WebSocket-Key: " + key,
               "Sec-WebSocket-Version: 13"] + list(headers)
        self.s.sendall(("\r\n".join(hdr) + "\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            c = self.s.recv(4096)
            if not c:
                raise Fail("websocket %s: closed during the handshake" % path)
            buf += c
        head, _, self.buf = buf.partition(b"\r\n\r\n")
        self.status = head.split(b"\r\n")[0].decode(errors="replace")
        if " 101 " not in self.status:
            raise Fail("websocket %s: %s" % (path, self.status))
        proto = b"sec-websocket-protocol:"
        if proto in head.lower() and not any(
                h.lower().encode().startswith(proto) for h in headers):
            raise Fail("websocket %s: a protocol not asked is in the answer, "
                       "chrome refuses it: %s" % (path, head.decode()))
        self.closed = False
        self.ctrl = []

    def send(self, obj, op=1, fin=True):
        """A dict as json, or bytes as they are; fin False: more to come, the
        next frames with op=0."""
        d = obj if isinstance(obj, bytes) else json.dumps(obj).encode()
        n, op = len(d), op | (0x80 if fin else 0)
        if n < 126:
            h = bytes([op, 0x80 | n])
        elif n < 65536:
            h = bytes([op, 0x80 | 126]) + struct.pack(">H", n)
        else:
            h = bytes([op, 0x80 | 127]) + struct.pack(">Q", n)
        m = os.urandom(4)
        self.raw(h + m + bytes(b ^ m[i % 4] for i, b in enumerate(d)))

    def raw(self, data):
        """Bytes as they are, a frame or a piece of one."""
        with self.io:
            self.s.settimeout(15)
            self.s.sendall(data)

    def frames(self, secs, first=False):
        """(opcode, payload) of every frame whole within secs, or of the
        first one; closed is set when the peer closes."""
        out, end = [], time.time() + secs
        while time.time() < end and not self.closed and not (first and out):
            try:
                with self.io:
                    self.s.settimeout(max(0.01, min(0.3, end - time.time())))
                    c = self.s.recv(65536)
                if not c:
                    self.closed = True
                self.buf += c
            except socket.timeout:
                pass
            except OSError:
                self.closed = True
            while len(self.buf) >= 2:
                n, o = self.buf[1] & 0x7f, 2
                if n == 126:
                    if len(self.buf) < 4:
                        break
                    n, o = struct.unpack(">H", self.buf[2:4])[0], 4
                elif n == 127:
                    if len(self.buf) < 10:
                        break
                    n, o = struct.unpack(">Q", self.buf[2:10])[0], 10
                if len(self.buf) < o + n:
                    break
                out.append((self.buf[0] & 0x0f, self.buf[o:o + n]))
                self.buf = self.buf[o + n:]
        return out

    def read(self, secs, until=None):
        """The json of the text frames within secs, or up to the first of
        that type; the others go to ctrl."""
        msgs, end = [], time.time() + secs
        while True:
            for op, payload in self.frames(end - time.time(),
                                           until is not None):
                if op == 1:
                    msgs.append(json.loads(payload.decode()))
                else:
                    self.ctrl.append((op, payload))
            if until is None or self.closed or time.time() >= end or \
               any(m.get("type") == until for m in msgs):
                break
        return msgs

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


class Reader:
    """A thread draining a websocket of a webshark: the num of each live row
    and the last 20000 rows, the replays (the answers to a filter and the
    history of a new client), the other messages, each apart; cols, the
    column titles."""

    def __init__(self, ws):
        self.ws = ws
        self.nums, self.replays, self.msgs = [], [], []
        self.last = collections.deque(maxlen=20000)
        self.cols = None
        self.lock = threading.Lock()
        self.halt = threading.Event()
        self.t = threading.Thread(target=self._run, daemon=True)
        self.t.start()

    def _run(self):
        while not self.halt.is_set() and not self.ws.closed:
            for op, payload in self.ws.frames(0.3):
                with self.lock:
                    if op != 1:
                        self.ws.ctrl.append((op, payload))
                        continue
                    m = json.loads(payload.decode())
                    if m.get("type") != "packet_list":
                        self.msgs.append(m)
                        continue
                    if isinstance(m.get("cols"), list):
                        self.cols = m["cols"]
                    if m.get("replay"):
                        self.replays.append(m)
                        continue
                    for p in m["packets"]:
                        self.nums.append(p["num"])
                        self.last.append(p)

    def col(self, title):
        """The index of the column of that title."""
        if not self.cols or title not in self.cols:
            raise Fail("no column %s in %s" % (title, self.cols))
        return self.cols.index(title)

    def wait(self, what, secs, cond):
        """cond(), taken under the lock, true within secs, else a Fail."""
        end = time.time() + secs
        while True:
            with self.lock:
                if cond():
                    return
            if time.time() > end or not self.t.is_alive():
                raise Fail("%s: not within %d s%s" % (what, secs,
                           ", the websocket closed" if self.ws.closed else ""))
            time.sleep(0.1)

    def msg(self, what, secs, kind, since=0, **want):
        """The first message of type kind holding want, from the message
        since on, within secs."""
        got = []
        def found():
            got[:] = [m for m in self.msgs[since:] if m.get("type") == kind
                      and all(m.get(k) == v for k, v in want.items())]
            return got
        self.wait(what, secs, found)
        return got[0]

    def stop(self):
        self.halt.set()
        self.t.join(5)
        self.ws.close()


def eof_within(s, secs, what):
    """What came on the socket s until its peer closed it."""
    got, end = b"", time.time() + secs
    s.settimeout(0.5)
    while time.time() < end:
        try:
            c = s.recv(65536)
        except socket.timeout:
            continue
        except OSError:
            return got
        if not c:
            return got
        got += c
    raise Fail("%s: still open after %d s" % (what, secs))


def closed_within(ws, secs, what):
    end = time.time() + secs
    while not ws.closed and time.time() < end:
        ws.frames(0.5)
    if not ws.closed:
        raise Fail("%s: still open after %d s" % (what, secs))


PCAP_HDR = struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1)


def udp_frame(k):
    """Frame number k of a capture as a pcap record: UDP from 10.0.0.1 to
    10.0.1.<k % 5>, 60 bytes on the wire."""
    payload = struct.pack("!I", k) + b"tisub-flood..."
    udp = struct.pack("!HHHH", 44444, 33333, 8 + len(payload), 0) + payload
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 1, 0, 64, 17,
                     0, bytes([10, 0, 0, 1]), bytes([10, 0, 1, k % 5]))
    f = bytes.fromhex("020000000001020000000002") + b"\x08\x00" + ip + udp
    return struct.pack("<IIII", 1000 + k // 10000, (k % 10000) * 100,
                       len(f), len(f)) + f


def udp_records(first, n):
    return b"".join(udp_frame(k) for k in range(first, first + n))


def dst_answer_ok(m, col, total):
    """The answer of a webshark to ip.dst == 10.0.1.<j> on the udp_frame 1
    to total: the last 5000 frames that match, those only."""
    j = int(m["filter"].rsplit(".", 1)[1])
    want = [k for k in range(1, total + 1) if k % 5 == j][-5000:]
    nums = [p["num"] for p in m["packets"]]
    if nums != want:
        raise Fail("filter %s: %d rows from %s, wanted %d from %s"
                   % (m["filter"], len(nums), nums[:1], len(want), want[:1]))
    bad = [p for p in m["packets"] if p["cols"][col] != "10.0.1.%d" % j]
    if bad:
        raise Fail("filter %s: frame %d to %s" % (m["filter"], bad[0]["num"],
                                                  bad[0]["cols"][col]))
    if (m["shown"], m["from"], m["total"]) != (len(want), want[0], total):
        raise Fail("filter %s: shown %s from %s total %s, wanted %d %d %d"
                   % (m["filter"], m["shown"], m["from"], m["total"],
                      len(want), want[0], total))


def kerr(mark, what, words, where=(), count=1, timeout=10):
    """count KERR of the net since mark, with words, each on a line that
    holds one of where when given: a file of the source, a program."""
    stamp = ("KERR: %s " % NET).encode()
    where = [x.encode() for x in where]
    end = time.time() + timeout
    while True:
        got = [l for l in ti.syslog_after(mark).splitlines()
               if stamp in l and words.encode() in l
               and (not where or any(x in l for x in where))]
        if len(got) >= count:
            return got
        if time.time() > end:
            raise Fail("%s: %d KERR with \"%s\"%s, %d wanted"
                       % (what, len(got), words, " of %s" % "|".join(
                           x.decode() for x in where) if where else "", count))
        time.sleep(0.3)


# the code of an item: its server side, the part shared with the other
# items, its helper; the lines of the a2b record and of the control link
# that name it; for snf, the captures: the server's side, the snf, its
# receivers
ITEM_SRC = {k: re.compile(rb" (?:%s|item|%s_\w+)\.c:| (?:a2b|"
                          rb"ctrl_link)\.c:\S+ line:\d+ \w+ %s "
                          % (k.encode(), k.encode(), k.encode()))
            for k in ("sat", "lte")}
# an nr: the lte helper run as an nr, its nr files beside
ITEM_SRC["nr"] = re.compile(rb" (?:lte|item|lte_\w+|nr_\w+)\.c:| "
                            rb"(?:a2b|ctrl_link)\.c:\S+ line:\d+ \w+ nr ")
ITEM_SRC["snf"] = re.compile(rb" (?:snf|snf_main|pcap_fan|port_ring)\.c:| "
                             rb"ctrl_link\.c:\S+ line:\d+ \w+ snf ")


def not_the_host(lines):
    """Those lines of the syslog, as text, from their KERR on, but the stalls
    the machine made: a loop that did not beat, a late loop, with no cpu or
    held by the disk by their own figures, as kerr_triage.py reads them. They
    are printed, no fault of what is tested."""
    got = []
    for l in lines:
        text = l[l.find(b"KERR"):].decode(errors="replace")
        head = kerr_triage.HEAD.match(text)
        if head and kerr_triage.held(head.group(5)):
            print("      the machine held a program, not its fault: %s"
                  % text[:300])
        else:
            got.append(text)
    return got


def item_kerr_none(mark, what, kind):
    """no KERR nor KOUT of the code of a sat, an lte or the captures since
    mark but its refusals: a warning of either is a bound crossed or a
    fault, each to look at"""
    stamps = (("KERR: %s " % NET).encode(), ("KERR KILL %s " % NET).encode())
    got = not_the_host(
        l for l in ti.syslog_after(mark).splitlines()
        if any(s in l for s in stamps) and ITEM_SRC[kind].search(l) and
        b"refused" not in l)
    if got:
        raise Fail("%s: %d KERR of the %s code, none wanted:\n  %s"
                   % (what, len(got), kind, "\n  ".join(got[:20])))
    print("      no KERR of the %s code but its refusals" % kind)


def captures_of(name):
    """The snf of the captures of name on the net: {<name>_<num>: [pid]}."""
    found = {}
    word = re.compile(r"[ /](%s_\d+)(?=[ /]|$)" % re.escape(name))
    for p in pgrep("cloonix-snf"):
        cl = cmdline(p)
        m = word.search(cl)
        if m and carries(cl, NET):
            found.setdefault(m.group(1), []).append(p)
    return found


def rows(msgs):
    """The packet rows of the packet_list messages of a webshark."""
    return [p for m in msgs if m.get("type") == "packet_list"
            for p in m.get("packets", [])]


def labels(tree):
    """Every label of a proto_tree of a webshark, depth first."""
    out = []
    for n in tree:
        out.append(n.get("label", ""))
        out += labels(n.get("children", []))
    return out


def answer(ws, kind, what):
    """The first message of a kind, 20 s at most."""
    end = time.time() + 20
    while time.time() < end:
        for op, payload in ws.frames(end - time.time(), first=True):
            m = json.loads(payload.decode()) if op == 1 else {}
            if m.get("type") == "error":
                raise Fail("%s: %s" % (what, m))
            if m.get("type") == kind:
                return m
    raise Fail("%s: no %s in 20 s" % (what, kind))


def shown(ws, expr):
    """The rows a filter keeps: its answer is one replay that names it."""
    ws.send({"cmd": "filter", "expr": expr})
    while True:
        m = answer(ws, "packet_list", "filter %s" % expr)
        if m.get("filter") == expr:
            return [r["num"] for r in m.get("packets", [])]


def tree_of(ws, num):
    ws.send({"cmd": "select", "frame": num})
    return labels(answer(ws, "proto_tree", "frame %d" % num)["tree"])


def module_loaded():
    if os.path.isdir("/sys/module/mac80211_hwsim"):
        return True
    if not sudo_ok():
        print("      (mac80211_hwsim not loaded and no sudo: not checked)")
        return False
    # Not every kernel has the module (RHEL ships none): the wifi
    # emulation is optional, so is this check.
    r = sudo("modprobe", "mac80211_hwsim", "radios=0")
    said = (r.stderr or "") + (r.stdout or "")
    # "command not found" is a modprobe sudo could not find, not a
    # kernel without the module: that one fails below, in full.
    if (r.returncode != 0 and "not found" in said
            and "command not found" not in said):
        print("      (no mac80211_hwsim module in this kernel: not checked)")
        return False
    must(r, "modprobe")
    return True


TOPO_SUB = '{"fctident":"event_topo_sub","tid":0}'


def layout():
    """The places of the items and the angles of their eths, as the switch
    replays them to a canvas that opens."""
    pos, eth = {}, {}
    for m in raw_rpc(TOPO_SUB):
        if m.get("fctident") == "item_pos":
            pos[m.get("name")] = (m.get("x"), m.get("y"))
        elif m.get("fctident") == "item_poseth":
            eth[(m.get("name"), m.get("num"))] = m.get("deg")
    return pos, eth


def env_i(name, default):
    try:
        return int(os.environ.get(name, default))
    except ValueError:
        return default


def wait_path(path, present, secs=15):
    end = time.time() + secs
    while time.time() < end:
        if os.path.exists(path) == present:
            return True
        time.sleep(0.2)
    return False


def until(fn, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.2)
    return fn()


def webshark_bin():
    return item_bin(WEBSHARK, "cloonix-webshark")


def item_state(name):
    """cnf <sat|lte> show: the item, then one line per part of it."""
    return must(cli("cnf", name, "show", quiet=True), "cnf %s show" % name)


def item_line(name, who):
    """The line of a part of an item in cnf <item> show: gw<k>, st<k> of a
    sat, enb<k>, pdn<k>, ue<k> of an lte."""
    text = item_state(name)
    for line in text.splitlines():
        if line.startswith(who + " "):
            return line
    raise Fail("cnf %s show has no %s:\n%s" % (name, who, text))


def radio_points(name, *parts):
    """The test points of a sat, an lte or an nr that carries frames: its beat,
    where the time of one in 64 goes, its queues."""
    path = "%s/a2b/%s.points" % (lib_cloonix(NET), name)
    with open(path) as fd:
        text = fd.read()
    lacks = [p for p in ["timer:radio_beat.c:timer_beat", "queue:packets"] +
             ["tick64:" + p for p in parts]
             if not re.search(r"(?m)^%s nb [1-9]" % re.escape(p), text)]
    if lacks:
        raise Fail("%s lacks %s:\n%s" % (path, ", ".join(lacks), text))


def field(line, key):
    """The value of key= in a line of cnf <item> show, None when absent."""
    m = re.search(r"\b%s=(\S+)" % key, line)
    return m.group(1) if m else None


def sat_logged(sat, st, secs=10):
    end = time.time() + secs
    while time.time() < end:
        if " logged " in item_line(sat, st):
            return
        time.sleep(0.2)
    raise Fail("%s of %s not logged on in %d s: %s"
               % (st, sat, secs, item_line(sat, st)))


def echoes(src, ip, count, interval=0.2, tos=None):
    """count pings of src to ip: the round trip of each, in ms, by its
    icmp_seq, the lost ones missing, and what ping said."""
    out = ssh(src, "ping -c %d -i %s -W 4 %s%s"
              % (count, interval, "-Q %s " % tos if tos else "", ip),
              check=False, timeout=count * interval + 60)
    got = {}
    for seq, ms in re.findall(r"icmp_seq=(\d+) [^\n]*?time=([\d.]+) ms", out):
        got.setdefault(int(seq), float(ms))
    return got, out


def rtt_list(src, ip, count, interval=0.2, tos=None):
    """The round trips of count pings, in ms, the lost ones missing."""
    got, _ = echoes(src, ip, count, interval, tos)
    return [got[s] for s in sorted(got)]


def no_loss(src, ip, count, what, item, interval=0.2, tos=None):
    """The round trips of count pings, none lost. A loss names the echoes,
    with what ping said and the cnf show of item, the lte or the sat that
    carried them: ping waits for the reply of its last echo twice its
    slowest round trip, its interval at least, not its -W."""
    got, out = echoes(src, ip, count, interval, tos)
    lost = [s for s in range(1, count + 1) if s not in got]
    if lost:
        last = ""
        if lost == [count] and got:
            last = ("the last echo: ping waited %.0f ms for its reply\n"
                    % max(2 * max(got.values()), 1000 * interval))
        raise Fail("%s: %d echoes of %d, icmp_seq %s lost\n%s%s\n%s"
                   % (what, count - len(lost), count,
                      " ".join(str(s) for s in lost), last, out.strip(),
                      item_state(item)))
    return [got[s] for s in range(1, count + 1)]


def median(vals):
    return sorted(vals)[len(vals) // 2] if vals else 0


def static_arp(a, ip_a, b, ip_b):
    """a static arp each way: no broadcast to wait for across the sky"""
    mac = dict((n, ssh(n, "cat /sys/class/net/eth0/address").strip())
               for n in (a, b))
    ssh(a, "ip neigh replace %s lladdr %s dev eth0 nud permanent"
        % (ip_b, mac[b]))
    ssh(b, "ip neigh replace %s lladdr %s dev eth0 nud permanent"
        % (ip_a, mac[a]))


def item_bin(paths, name):
    """The binary of a helper; in a toy, whose binaries run inside it, none
    of this host: the check skipped."""
    if TOY:
        raise Skip("a toy run takes no binary of this host, those of the "
                   "toy run inside it only")
    binary = next((b for b in paths if b and os.access(b, os.X_OK)), None)
    if not binary:
        raise Fail("no %s in %s" % (name, ", ".join(b for b in paths if b)))
    return binary


def sky_records(item, num, link, magic, want, during, secs=15):
    """The records of the air of a sat, an lte or an nr while during() runs:
    the sniff --line read as it comes, so that the client never blocks on a
    full pipe, then on until every kind of want is seen or secs pass. Each a
    pcap header of that link, its records of that magic and version 1."""
    show("cloonix cli %s sniff %s --line" % (NET, item))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff", item, "--line"],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         text=True, stdin=subprocess.DEVNULL)
    lines = []
    reader = threading.Thread(target=lambda: lines.extend(p.stdout),
                              daemon=True)
    reader.start()

    def kinds():
        return set(int(f[4][4:6], 16) for f in (l.split() for l in list(lines))
                   if len(f) == 5 and f[0] == "pkt" and len(f[4]) >= 64)
    try:
        time.sleep(3)
        during()
        end = time.time() + secs
        while not want <= kinds() and time.time() < end:
            time.sleep(0.2)
    finally:
        p.terminate()
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(5)
        reader.join(5)
    err = p.stderr.read()
    hdr = [bytes.fromhex(l.split()[1]) for l in lines if l.startswith("hdr ")]
    pkts = [bytes.fromhex(l.split()[4]) for l in lines
            if l.startswith("pkt ") and len(l.split()) == 5]
    if not lines or not lines[0].startswith("# waiting for packets on %s %d"
                                            % (item, num)):
        raise Fail("sniff %s: %s %s" % (item, "".join(lines)[:200],
                                        (err or "")[:200]))
    if not hdr or hdr[0][20] != link:
        raise Fail("sniff %s: no pcap header of link %d: %s" % (item, link,
                                                                 hdr))
    bad = [r for r in pkts if len(r) < 32 or r[0] != magic or r[1] != 1]
    got = set(r[2] for r in pkts if len(r) >= 32)
    print("      sniff %s: %d records, kinds %s" % (item, len(pkts),
                                                   sorted(got)))
    if bad or not want <= got:
        raise Fail("sniff %s: %d records not of the header 0x%02X, kinds %s, "
                   "%s wanted" % (item, len(bad), magic, sorted(got),
                                  sorted(want)))
    return pkts


def bt_bin():
    return item_bin(BT, "cloonix-bt-air")


def build_id(elf):
    at = elf.find(b"\4\0\0\0\24\0\0\0\3\0\0\0GNU\0")
    return elf[at + 16:at + 36] if at >= 0 else b""


def selftest(item, *args):
    """What cloonix-<item>-selftest of DEBUG_TGZ said, its checks all right:
    run by the loader and the libraries of the cloonfs under test, that of
    the toy in a toy run, whatever the libc of this distro. One of another
    build than the program there is told."""
    tested = "cloonix-" + item
    name = tested + "-selftest"
    fs = (os.path.join(TOY, NET, "rootfs/cloonix/cloonfs") if TOY else
          "/usr/libexec/cloonix/cloonfs")
    with tempfile.TemporaryDirectory(prefix="tisub_") as tmp:
        prog = os.path.join(tmp, name)
        try:
            with tarfile.open(DEBUG_TGZ) as tar, open(prog, "wb") as f, \
                    open(os.path.join(fs, "bin", tested), "rb") as there:
                f.write(tar.extractfile(name).read())
                if build_id(tar.extractfile(tested).read()) != \
                        build_id(there.read()):
                    print("      %s is of another build than %s" % (name,
                                                                    there.name))
        except (OSError, KeyError, tarfile.TarError) as err:
            raise Fail("no %s of %s, that doitall leaves beside the bundle: "
                       "%s" % (name, DEBUG_TGZ, err))
        r = subprocess.run([fs + "/lib64/ld-linux-x86-64.so.2",
                            "--library-path",
                            fs + "/lib:" + fs + "/lib/x86_64-linux-gnu",
                            prog] + list(args), capture_output=True,
                           text=True, timeout=600)
    out = (r.stdout + r.stderr).strip()
    if r.returncode != 0 or out.splitlines()[-1:] != ["selftest ok"]:
        raise Fail("%s: exit %d\n%s" % (" ".join((name,) + args),
                                        r.returncode, out))
    return out


def selftest_told(item, *args):
    for line in selftest(item, *args).splitlines():
        print("      %s" % line)


def selftest_sky(item, *args, tails=("",)):
    """The captures cloonix-<item>-selftest keeps, <path><tail> each."""
    with tempfile.TemporaryDirectory(prefix="tisub_") as tmp:
        path = os.path.join(tmp, "sky.pcap")
        selftest(item, *args, path)
        return [open(path + t, "rb").read() for t in tails]


class Webshark:
    """A cloonix-webshark of the test on <base>.sock. Its capture socket,
    <base>_pcap_sock, is served here as a capture serves it:
    data at once, more by feed(), held open until close(), a close ending
    the capture. Its KERR carry the net, a SIGSEGV on its stderr is a Fail."""

    def __init__(self, binary, tag, data=b""):
        self.base = "/tmp/tisub_%s_%d" % (tag, os.getpid())
        self.sock, feed = self.base + ".sock", self.base + "_pcap_sock"
        for f in (self.sock, feed):
            if os.path.exists(f):
                os.unlink(f)
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(feed)
        self.srv.listen(1)
        self.err = open(self.base + ".err", "w")
        self.proc = subprocess.Popen([binary, "-f", self.sock, self.base],
                                     stdout=subprocess.DEVNULL,
                                     stderr=self.err,
                                     env=dict(os.environ, CLOONIX_NET=NET))
        self.conn = None
        self.done = threading.Event()
        threading.Thread(target=self._serve, args=(data,), daemon=True).start()
        end = time.time() + 15
        while not os.path.exists(self.sock) and time.time() < end:
            time.sleep(0.2)

    def _serve(self, data):
        self.srv.settimeout(20)
        try:
            conn, _a = self.srv.accept()
        except OSError:
            return
        with conn:
            if data:
                conn.sendall(data)
            self.conn = conn
            self.done.wait()

    def feed(self, data):
        """More of the capture, once webshark has subscribed."""
        end = time.time() + 20
        while self.conn is None:
            if time.time() > end:
                raise Fail("webshark did not subscribe to %s_pcap_sock in 20 s"
                           % self.base)
            time.sleep(0.1)
        self.conn.sendall(data)

    def connect(self):
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(5)
        s.connect(self.sock)
        return s

    def client(self):
        return WsClient(self.connect())

    def alive(self):
        return self.proc.poll() is None

    def close(self):
        self.done.set()
        self.srv.close()
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.err.close()
        bad = [line.strip() for line in open(self.base + ".err")
               if "SIGSEGV" in line]
        for f in glob.glob(self.base + "*"):
            os.unlink(f)
        if bad:
            raise Fail("webshark: %s" % bad[0])
