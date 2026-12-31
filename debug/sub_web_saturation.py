#!/usr/bin/env python3
"""sub_web_saturation - the web port of the net past its bounds, with no
browser: through the https of proxymous to the gui server, and on the unix
socket of the gui server where the test reaches it.

  info       8 clients at once, 10 requests each of /ctl/topo, /ctl/commands,
             /files/list and the page: each a 200, the descriptors of the
             gui server and of proxymous back after
  push       64 /topo websockets: one more is closed by a close frame, with
             a KERR, a place freed is taken again; the same for /images
  frames     on /topo: a ping answered with its payload, a ping cut in two
             tls records answered, a frame declaring 2^63 bytes closed with
             a KERR, the gui server the same process after
  stuck      on the unix socket of the gui server, a /topo websocket pinged
             and reading nothing: cut after 5 s of nothing taken, with a
             KERR; the beats of a /topo through https go on, and no late
             loop of the gui server: no one waits on that socket
  deadlines  a tls connection that sends nothing, half a header, a header
             one byte every 5 s, a POST with 10 of its 100 bytes: closed
             after 30 s, a KERR for the three last
  ports      140 connections to the web port with no tls: 128 kept, the
             others closed with a KERR; 270 to the doors port: 256 kept; all
             closed 20 s after with a KERR; each port answers after, the
             descriptors of proxymous back
  webshark   a webshark of the gui server on a capture served by the test:
             started by /ctl/start, reached through /ws-<sock>/ws, its rows,
             10 filters in a burst answered in order, a ping through the
             relay; /ctl/stop and the process is gone; 32 run at most, the
             33rd start a 503 with a KERR; 20 starts and stops leave no
             webshark, no watchdog and no zombie
  consoles   5 consoles of a container opened and closed: the console
             process holds no descriptor of the gui server, no zombie left

The webshark and console parts need the gui server on this host: in a toy,
or with the snf directory of the net not writable here, they are left out.
"""
import os
import re
import socket
import struct
import subprocess
import threading
from sublib import *

TAG = "tisubWsat"
CNT = "tisubWs"
SNF = "/var/lib/cloonix/%s/snf" % NET
GUI_SOCK = "%s/proxy_pjsweb.sock" % proxy_dir(NET)
GUI = "cloonix-gui-server /var/lib/cloonix/%s/snf " % NET
PROXYMOUS = "cloonix-proxymous[^ ]* %s %s" % (proxy_dir(NET), NET)


def pid_of(pattern):
    """The oldest process of that command line: forks of it share it."""
    r = subprocess.run(["pgrep", "-o", "-f", pattern], capture_output=True,
                       text=True)
    return int(r.stdout.split()[0]) if r.stdout.split() else None


def pids_of(pattern):
    r = subprocess.run(["pgrep", "-f", pattern], capture_output=True,
                       text=True)
    return [int(x) for x in r.stdout.split()]


def nb_fds(pid):
    try:
        return len(os.listdir("/proc/%d/fd" % pid))
    except (OSError, TypeError):
        return None


def fds_back(before, seen, what, slack=4, secs=30):
    """The descriptors of each pid of before, of the web, back to it, slack
    and the connections of another client since seen aside."""
    end = time.time() + secs
    while True:
        now = dict((p, nb_fds(p)) for p in before)
        aside = ti.web_aside(seen)
        high = ["pid %d %d->%d" % (p, before[p], now[p]) for p in before
                if None not in (before[p], now[p])
                and now[p] > before[p] + slack + aside]
        kept = len(ti.web_conns("08"))
        if kept:
            high.append("%d connection(s) of the web port closed by their "
                        "client, kept by proxymous" % kept)
        if not high:
            return
        if time.time() > end:
            raise Fail("%s: descriptors not back: %s"
                       % (what, ", ".join(high)))
        time.sleep(0.2)


def children(pid):
    """(pid, state, command line) of each child of pid."""
    out = []
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            st = open("/proc/%s/stat" % d).read()
            cmd = open("/proc/%s/cmdline" % d, "rb").read()
        except OSError:
            continue
        rest = st[st.rindex(")") + 2:].split()
        if int(rest[1]) == pid:
            out.append((int(d), rest[0], cmd.replace(b"\0", b" ")
                        .decode(errors="replace")))
    return out


def zombies(pid):
    return [c for c in children(pid) if c[1] == "Z"]


def src_kerr(mark, what, words, src, timeout=10):
    return kerr(mark, what, words, (src + ":",), timeout=timeout)


def closed_now(socks):
    """The sockets of socks whose peer has closed, without waiting."""
    out = []
    for s in socks:
        s.setblocking(False)
        try:
            if s.recv(1) == b"":
                out.append(s)
        except BlockingIOError:
            pass
        except OSError:
            out.append(s)
    return out


def ping_frame(payload, mask=b"tisu"):
    return bytes([0x89, 0x80 | len(payload)]) + mask + bytes(
        b ^ mask[i % 4] for i, b in enumerate(payload))


class Feed:
    """A capture socket at path, served as a capture is:
    data to each subscriber, held until close()."""

    def __init__(self, path, data):
        if os.path.exists(path):
            os.unlink(path)
        self.path, self.conns = path, []
        self.done = threading.Event()
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(path)
        self.srv.listen(8)
        threading.Thread(target=self._serve, args=(data,), daemon=True).start()

    def _serve(self, data):
        self.srv.settimeout(0.5)
        while not self.done.is_set():
            try:
                c, _a = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            try:
                c.sendall(data)
            except OSError:
                pass
            self.conns.append(c)

    def close(self):
        self.done.set()
        self.srv.close()
        for c in self.conns:
            c.close()
        if os.path.exists(self.path):
            os.unlink(self.path)


def part_info(w):
    before = dict((p, nb_fds(p)) for p in (pid_of(GUI), pid_of(PROXYMOUS))
                  if p)
    seen = ti.web_conns()
    paths = ["/ctl/topo", "/ctl/commands", "/files/list", "/"]
    bad, lock = [], threading.Lock()
    def one(i):
        for k in range(10):
            path = paths[(i + k) % 4]
            try:
                st, _ = w.request("GET", path, quiet=True)
            except (OSError, Fail) as err:
                st = str(err)
            if st != 200:
                with lock:
                    bad.append("%s: %s" % (path, st))
    show("8 clients at once, 10 requests each of %s" % " ".join(paths))
    ts = [threading.Thread(target=one, args=(i,)) for i in range(8)]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    if bad:
        raise Fail("80 requests at once: %d not a 200: %s" % (len(bad),
                                                              bad[:3]))
    fds_back(before, seen, "80 requests at once")
    print("      80 requests at once, each a 200, descriptors back")


def push_bound(w, path):
    mark = ti.syslog_mark()
    show("websockets https://%s%s until one is refused" % (w.host, path))
    held = []
    try:
        for _ in range(65):
            held.append(w.ws(path, quiet=True))
        time.sleep(1.5)
        refused = [ws for ws in held if any(op == 8 for op, _p in
                                            ws.frames(0.1)) or ws.closed]
        if not refused:
            raise Fail("65 websockets %s, none refused" % path)
        src_kerr(mark, "65 websockets %s" % path, "%s websocket: 64 clients, "
                 "the most, a new one closed" % path[1:], "web_ws.c")
        kept = [ws for ws in held if ws not in refused]
        kept[0].send(b"", op=8)
        kept[0].close()
        time.sleep(0.5)
        again = w.ws(path, quiet=True)
        held.append(again)
        time.sleep(1.5)
        if any(op == 8 for op, _p in again.frames(0.3)) or again.closed:
            raise Fail("a websocket %s in a place freed: refused" % path)
    finally:
        for ws in held:
            ws.close()
    print("      64 websockets %s, one more closed with a KERR, a place freed "
          "taken again" % path)


def part_frames(w):
    gp = pid_of(GUI)
    ws = w.ws("/topo")
    try:
        ws.frames(1)
        ws.send(b"tisub-topo-ping", op=9)
        if (10, b"tisub-topo-ping") not in ws.frames(3):
            raise Fail("/topo: no pong with the payload of the ping")
        f = ping_frame(b"tisub-cut")
        try:
            ws.raw(f[:1])
            time.sleep(0.3)
            ws.raw(f[1:])
        except OSError as err:
            raise Fail("/topo: closed after a piece of a ping: %s" % err)
        if (10, b"tisub-cut") not in ws.frames(3) or ws.closed:
            raise Fail("/topo: a ping in two tls records not answered")
    finally:
        ws.close()
    mark = ti.syslog_mark()
    ws = w.ws("/topo")
    try:
        ws.raw(bytes([0x81, 0xFF]) + struct.pack(">Q", 1 << 63)
                     + os.urandom(4))
        closed_within(ws, 5, "/topo: a frame of 2^63 bytes")
    finally:
        ws.close()
    src_kerr(mark, "/topo: a frame of 2^63 bytes", "a frame of %d bytes, "
             "2097152 at most, closed" % (1 << 63), "web_ws.c")
    st, _ = w.request("GET", "/")
    if st != 200 or pid_of(GUI) != gp:
        raise Fail("after a frame of 2^63 bytes: GET / %d, gui server pid "
                   "%s, was %s" % (st, pid_of(GUI), gp))
    print("      /topo: pings answered with their payload, one cut in two "
          "records too, a frame of 2^63 bytes closed")


def part_stuck(w):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(5)
    try:
        s.connect(GUI_SOCK)
    except OSError as err:
        s.close()
        print("      (%s: %s, not checked)" % (GUI_SOCK, err))
        return
    show("websocket %s /topo, pinged, reading nothing" % GUI_SOCK)
    stuck = WsClient(s, "/topo", w.host, ["Authorization: Basic " + w.auth])
    r = Reader(w.ws("/topo"))
    beats = lambda: len([m for m in r.msgs if m.get("type") == "beat"])
    try:
        r.wait("beats on /topo", 5, lambda: beats() >= 2)
        mark = ti.syslog_mark()
        stuck.raw(ping_frame(b"") * 3000)
        src_kerr(mark, "a /topo reading nothing", "nothing taken in 5 s, "
                 "closed", "web_ws.c", timeout=60)
        with r.lock:
            n = beats()
        r.wait("beats after the cut", 10, lambda: beats() >= n + 2)
        closed_within(stuck, 30, "a /topo reading nothing")
        late = not_the_host(l for l in ti.syslog_after(mark).splitlines()
                            if b"cloonix-gui-server" in l
                            and b"late loop" in l)
        if late:
            raise Fail("a /topo reading nothing held the main loop of the "
                       "gui server:\n%s" % late[0])
    finally:
        r.stop()
        stuck.close()
    print("      a /topo reading nothing: cut with a KERR, the beats of the "
          "others go on, the main loop never held")


def part_deadlines(w):
    mark = ti.syslog_mark()
    half = b"GET / HTTP/1.1\r\nHost: x\r\n"
    post = (b"POST /ctl/add-lan HTTP/1.1\r\nHost: %s\r\nAuthorization: Basic "
            b"%s\r\nContent-Length: 100\r\n\r\n{\"tisub\":1"
            % (w.host.encode(), w.auth.encode()))
    show("tls -> web port %s: nothing, half a header, a header one byte "
         "every 5 s, a POST with 10 of its 100 bytes" % w.port)
    socks = [w._sock() for _ in range(4)]
    gone = {}
    def drip(s):
        """A byte every 5 s, this thread alone on its tls socket."""
        t0 = time.time()
        for b in b"GET / HTTP/1.1\r\nX-Tisub: " + b"d" * 20:
            try:
                s.sendall(bytes([b]))
                s.settimeout(5)
                if s.recv(1) == b"":
                    break
            except socket.timeout:
                continue
            except OSError:
                break
        gone["after"] = time.time() - t0
    try:
        socks[1].sendall(half)
        socks[3].sendall(post)
        th = threading.Thread(target=drip, args=(socks[2],), daemon=True)
        th.start()
        t = time.time()
        for s, what in zip((socks[0], socks[1], socks[3]),
                           ("nothing", "half a header", "a short body")):
            eof_within(s, 45, what)
        th.join(20)
        if time.time() - t < 25 or not 25 < gone.get("after", 0) < 45:
            raise Fail("closed after %d s, a drip after %s s, 30 s wanted"
                       % (time.time() - t, gone.get("after")))
    finally:
        for s in socks:
            s.close()
    kerr(mark, "half a header, a drip", "bytes of a request header and no "
         "end in 30 s, closed", ("web_http.c:",), count=2)
    src_kerr(mark, "a short body", "the body ended at 10 of its 100 bytes: "
             "nothing more in time", "web_http.c")
    print("      nothing, half a header, a drip, half a body: closed after "
          "30 s")


def part_ports(w):
    doors = int(cfg_value(NET, "cloonix_port") or 45211)
    ip = cfg_value(NET, "cloonix_ip") or "127.0.0.1"
    pp = pid_of(PROXYMOUS)
    before = {pp: nb_fds(pp)} if pp else {}
    seen = ti.web_conns()
    mark = ti.syslog_mark()
    show("140 connections to the web port %s, 270 to the doors port %d, no "
         "byte sent" % (w.port, doors))
    web, door = [], []
    try:
        for socks, port, n in ((web, int(w.port), 140), (door, doors, 270)):
            for _ in range(n):
                socks.append(socket.create_connection((ip if socks is door
                                                       else "127.0.0.1", port),
                                                      timeout=15))
        time.sleep(3)
        for socks, n, most, port in ((web, 140, 128, "web"),
                                     (door, 270, 256, "doors")):
            gone = closed_now(socks)
            if len(gone) < n - most:
                raise Fail("%d connections: %d closed at once, %d wanted"
                           % (n, len(gone), n - most))
            src_kerr(mark, "%d connections" % n, "%s port: %d connections, "
                     "the most, the oldest with no password" % (port, most),
                     "relay_peer.c")
        end = time.time() + 40
        while len(closed_now(web)) < 140 or len(closed_now(door)) < 270:
            if time.time() > end:
                raise Fail("connections with nothing sent still open after "
                           "40 s: %d to the web port, %d to the doors port"
                           % (140 - len(closed_now(web)),
                              270 - len(closed_now(door))))
            time.sleep(0.2)
    finally:
        for s in web + door:
            s.close()
    # a line each second for a port; on a slow machine more of them than the
    # 10 in 10 s that a KERR site logs: the half is enough, all are closed above
    said = b" port: %d connection(s) with no first byte or tls handshake in " \
           b"20 s, closed"
    want, end = {b"web": 60, b"doors": 120}, time.time() + 10
    while True:
        shut = {p: sum(int(n) for n in re.findall(
            re.escape(p + said).replace(b"%d", rb"(\d+)"),
            ti.syslog_after(mark))) for p in want}
        if all(shut[p] >= n for p, n in want.items()):
            break
        if time.time() > end:
            raise Fail("connections said closed after 20 s: %s, %s wanted"
                       % (shut, want))
        time.sleep(0.3)
    st, _ = w.request("GET", "/")
    if st != 200:
        raise Fail("the web port after: GET / %d" % st)
    must(cli("dump", "commands", quiet=True), "the doors port after")
    fds_back(before, seen, "410 connections")
    print("      web port 128 kept, doors port 256 kept, the others closed, "
          "all after 20 s, both ports answer after")


def start(w, sock, what):
    st, body = w.request("GET", "/ctl/start?sock=sock_%s_0&snf_sock=%s_0"
                         % (sock, sock), quiet=True)
    if st != 200 or "started" not in body:
        raise Fail("%s: /ctl/start of %s: %s %s" % (what, sock, st,
                                                    body.strip()))


def stop(w, sock, what):
    st, body = w.request("GET", "/ctl/stop?sock=sock_%s_0" % sock, quiet=True)
    if st != 200 or "stopped" not in body:
        raise Fail("%s: /ctl/stop of %s: %s %s" % (what, sock, st,
                                                   body.strip()))


def part_webshark(w):
    gp = pid_of(GUI)
    feed = Feed("%s/%s_0_pcap_sock" % (SNF, TAG),
                PCAP_HDR + udp_records(1, 2000))
    try:
        show("webshark sock_%s_0 on a capture of 2000 frames" % TAG)
        start(w, TAG, "a webshark")
        r = Reader(w.ws("/ws-sock_%s_0/ws" % TAG))
        end, k = time.time() + 30, 0
        while True:
            # each try its own text, its answer told from the others
            k += 1
            expr = "udp" + " " * k
            r.ws.send({"cmd": "filter", "expr": expr})
            r.wait("filter udp", 30, lambda: [a for a in r.replays
                                              if a["filter"] == expr])
            m = [a for a in r.replays if a["filter"] == expr][0]
            if m["total"] == 2000:
                break
            if time.time() > end:
                raise Fail("the webshark holds %s of 2000 frames after 30 s"
                           % m["total"])
            time.sleep(0.2)
        if m["shown"] != 2000 or [p["num"] for p in m["packets"]] != \
                list(range(1, 2001)):
            raise Fail("udp on 2000 frames: shown %s" % m["shown"])
        when = m["packets"][-1]["cols"][r.col("Time")]
        if not re.fullmatch(r"\d+\.\d{6}", when):
            raise Fail("the time of frame 2000 is %r, no microseconds" % when)
        dst = r.col("Destination")
        exprs = ["ip.dst == 10.0.1.%d" % (i % 5) for i in range(10)]
        n0 = len(r.replays)
        for e in exprs:
            r.ws.send({"cmd": "filter", "expr": e})
        r.wait("10 filters", 60, lambda: len(r.replays) >= n0 + 10)
        got = r.replays[n0:n0 + 10]
        if [g["filter"] for g in got] != exprs:
            raise Fail("10 filters answered as %s" % [g["filter"] for g in got])
        for g in got:
            dst_answer_ok(g, dst, 2000)
        r.ws.send(b"tisub-relay", op=9)
        r.wait("a pong through the relay", 5,
               lambda: (10, b"tisub-relay") in r.ws.ctrl)
        stop(w, TAG, "a webshark")
        if pids_of("sock_%s_0" % TAG):
            raise Fail("a webshark stopped: still there")
        r.wait("the websocket of a webshark stopped closed", 10,
               lambda: r.ws.closed)
        r.stop()
        print("      a webshark: 2000 rows, 10 filters answered in order, a "
              "pong through the relay, stopped and gone")

        z0 = zombies(gp) if gp else []
        n_gui = len(pids_of(GUI))
        for _ in range(20):
            start(w, TAG, "20 starts and stops")
            stop(w, TAG, "20 starts and stops")
        time.sleep(2.5)
        left = pids_of("sock_%s_0" % TAG)
        if left:
            raise Fail("20 starts and stops: webshark left, pid %s" % left)
        if len(pids_of(GUI)) > n_gui:
            raise Fail("20 starts and stops: %d watchdogs left"
                       % (len(pids_of(GUI)) - n_gui))
        if gp and len(zombies(gp)) > len(z0):
            raise Fail("20 starts and stops: %d zombies of the gui server"
                       % (len(zombies(gp)) - len(z0)))
        print("      20 starts and stops: no webshark, watchdog nor zombie "
              "left")
    finally:
        feed.close()

    names = ["%sq%d" % (TAG, i) for i in range(33)]
    feeds = [Feed("%s/%s_0_pcap_sock" % (SNF, n), PCAP_HDR) for n in names]
    started = []
    try:
        mark = ti.syslog_mark()
        show("websharks started until one is refused")
        refused = None
        for n in names:
            st, body = w.request("GET", "/ctl/start?sock=sock_%s_0&snf_sock="
                                 "%s_0" % (n, n), quiet=True)
            if st == 503:
                refused = n
                break
            if st != 200:
                raise Fail("start of %s: %d %s" % (n, st, body.strip()))
            started.append(n)
        if not refused:
            raise Fail("33 websharks started, none refused")
        src_kerr(mark, "%d websharks" % len(started), "websharks run, the "
                 "most: sock_%s_0 refused" % refused, "web_ctl.c")
    finally:
        for n in started:
            stop(w, n, "the websharks of the bound")
        for f in feeds:
            f.close()
    left = pids_of("sock_%sq" % TAG)
    if left:
        raise Fail("websharks of the bound left: %s" % left)
    print("      %d websharks, one more refused with a 503 and a KERR, all "
          "stopped and gone" % len(started))


def part_consoles(w):
    gp = pid_of(GUI)
    clean(CNT)
    add_cnt(CNT, "v")
    wait_answer(CNT)
    try:
        z0 = zombies(gp)
        for i in range(5):
            ws = w.ws("/sh-%s/box/%s/ws" % (NET, CNT), quiet=i > 0)
            try:
                ws.frames(1.5)
                con = [c for c in children(gp) if c[1] != "Z"
                       and "cloonix-dtach" in c[2]]
                if len(con) != 1:
                    raise Fail("an open console: %d console processes of the "
                               "gui server: %s" % (len(con), con))
                fd_dir = "/proc/%d/fd" % con[0][0]
                past = [os.readlink("%s/%s" % (fd_dir, f))
                        for f in os.listdir(fd_dir) if int(f) > 2]
                if len(past) != 1 or not past[0].startswith("socket:"):
                    raise Fail("the console process %d holds, past 2, %s: "
                               "the socket of its dtach only is its own"
                               % (con[0][0], past))
                ws.send(b"", op=8)
            finally:
                ws.close()
            end = time.time() + 5
            while [c for c in children(gp) if c[1] != "Z"
                   and "cloonix-dtach" in c[2]]:
                if time.time() > end:
                    raise Fail("a console closed: its process still there 5 s "
                               "after")
                time.sleep(0.2)
        time.sleep(1.5)
        if len(zombies(gp)) > len(z0):
            raise Fail("5 consoles: %d zombies of the gui server"
                       % (len(zombies(gp)) - len(z0)))
    finally:
        clean(CNT)
    print("      5 consoles: no descriptor of the gui server in them, no "
          "zombie left")


def gui_here():
    """The gui server on this host, its /proc readable; said if not."""
    gp = pid_of(GUI)
    if TOY or not gp or not os.access("/proc/%d/stat" % gp, os.R_OK):
        print("      (the gui server is not on this host, not checked)")
        return False
    return True


def webshark_part(w):
    if not gui_here():
        return
    if not os.access(SNF, os.W_OK):
        print("      (%s is not writable here, not checked)" % SNF)
        return
    part_webshark(w)


def sub_web_saturation():
    w = Web()
    steps(("info", lambda: part_info(w)),
          ("push", lambda: (push_bound(w, "/topo"),
                            push_bound(w, "/images"))),
          ("frames", lambda: part_frames(w)),
          ("stuck", lambda: part_stuck(w)),
          ("deadlines", lambda: part_deadlines(w)),
          ("ports", lambda: part_ports(w)),
          ("webshark", lambda: webshark_part(w)),
          ("consoles", lambda: gui_here() and part_consoles(w)))


if __name__ == "__main__":
    run("web saturation", sub_web_saturation)
