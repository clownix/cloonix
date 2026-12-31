#!/usr/bin/env python3
"""sub_open_ports - an unknown on the network, who has no password, at the
two tcp ports of the net, and a page of another site in the browser of the
user. One step an attack; after each the net answers its user, the server
kept its descriptors and its daemons their pid:

  silent     more connections that say nothing than each port takes: the
             oldest of them gives its place, the user gets in at once
  hello      as many that open a tls handshake and never finish it
  slow       a request header sent a byte at a time, as many as the web port
             takes: the user gets the page beside them
  frames     bytes that are no frame of the doors, a frame of a length of
             4 GB, of a negative one, one numbered 7, one cut: each closed,
             nothing answered, the client named in the syslog
  password   wrong ones on the doors port, in clear and in tls, and on the
             web port: nothing said but the refusal, the second one after a
             second; the right one is taken among them
  replay     a frame of the password sent again as it was: refused in the
             connection that saw it; one heard in clear opens another, tls
             is what hides it
  unsigned   the socket of the net on its machine: the first frame signed as
             everywhere, the next ones not when the client asks for it there;
             never without a first one signed, nor for who does not ask
  sender     every page and every websocket asked by another site, the
             credentials sent by the browser: 403, in a frame, an image, a
             script, a websocket; its lines put in the path do not pass for
             those of the header; a link followed to the canvas is taken
  answers    what every answer tells the browser: no guess of the type, no
             frame of another site, no script in the canvas but its files
  guest      a container behind a nat, which knows the password shipped with
             cloonix: refused at the two ports, by the gateway and by an
             address of the host; at another port of the host it is served
  flood      connections and handshakes as fast as they go for 5 s: a
             command of the user under 2 s, no heartbeat lost
"""
import hashlib
import hmac
import socket
import ssl
import struct
import threading
import time
from sublib import *

DOORS = int(cfg_value(NET, "cloonix_port"))
PASSWD = cfg_value(NET, "cloonix_passwd")
WEB = int(cfg_value(NET, "cloonix_web"))
MOST = {DOORS: 256, WEB: 128}              # MAX_DOORS_PEERS, MAX_WEB_PEERS
GUEST, NAT, LAN = "tisubOpg", "tisubOpn", "tisubOpl"
INIT_LINK, LINK_OK, SWITCH = 204, 205, 104


def frame(passwd, payload=b"OK", nb=1, length=None, val=INIT_LINK):
    """A frame of the doors as its first one, doors_val_init_link; not signed
    with no password."""
    key = (passwd or "").encode().ljust(32, b"\0")
    return (b"\xca\xfe" + struct.pack(">HIHHH", 0, len(payload)
                                      if length is None else length,
                                      SWITCH, val, nb)
            + (hmac.new(key, payload, hashlib.sha256).digest() if passwd
               else bytes(32)) + b"\xde\xca" + payload)


def tcp(port, first=b"", timeout=5):
    s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    if first:
        s.sendall(first)
    return s


def tls(port, timeout=5):
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    return ctx.wrap_socket(tcp(port, timeout=timeout))


def client_hello():
    ctx = ssl.create_default_context()
    out = ssl.MemoryBIO()
    try:
        ctx.wrap_bio(ssl.MemoryBIO(), out,
                     server_hostname="x").do_handshake()
    except ssl.SSLWantReadError:
        pass
    return out.read()


def answer(s, wait=3):
    """What comes back until the close or for wait seconds, and if it was
    closed."""
    s.settimeout(wait)
    got = b""
    try:
        while True:
            chunk = s.recv(4096)
            if not chunk:
                return got, True
            got += chunk
    except socket.timeout:
        return got, False
    except OSError:
        return got, True


def user_gets_in(when, most=2.0):
    """The page, and a leg of the doors port in tls, under most seconds
    each."""
    t = time.time()
    st, _ = Web().request("GET", "/", quiet=True)
    if st != 200 or time.time() - t > most:
        raise Fail("%s: the page of the user %d in %.1f s, 200 under %.1f s "
                   "wanted" % (when, st, time.time() - t, most))
    t = time.time()
    s = tls(DOORS)
    try:
        s.sendall(frame(PASSWD))
        got = s.recv(4096)
    finally:
        s.close()
    if len(got) < 14 or struct.unpack(">H", got[10:12])[0] != LINK_OK:
        raise Fail("%s: the password of the net at the doors port: %r"
                   % (when, got[:60]))
    if time.time() - t > most:
        raise Fail("%s: a leg of the user in %.1f s" % (when, time.time() - t))


def daemons():
    """The first pid of each command line: the gui server has a child for
    each console, which comes and goes."""
    out = {}
    for line in subprocess.run(["pgrep", "-af", "cloonix-(proxymous|doorways|"
                                "gui-server|main-server) "],
                               capture_output=True,
                               text=True).stdout.splitlines():
        pid, args = line.split(" ", 1)
        out.setdefault(args, pid)
    return out


def held(what, first):
    """More connections than each port takes, first sent on each and no
    more: the user gets in."""
    socks, mark = [], ti.syslog_mark()
    try:
        for port, most in MOST.items():
            show("%d connections to 127.0.0.1:%d, %s" % (most + 20, port, what))
            for _ in range(most + 20):
                socks.append(tcp(port, first))
        time.sleep(0.3)
        user_gets_in("beside connections that are %s" % what)
    finally:
        for s in socks:
            s.close()
    user_gets_in("after connections that were %s" % what)
    return mark


def t_silent():
    mark = held("silent", b"")
    for port in ("doors", "web"):
        kerr(mark, "the %s port full" % port, "%s port: %d connections, the "
             "most, the oldest with no password shown closed" % (
                 port, MOST[DOORS if port == "doors" else WEB]),
             ("cloonix-proxymous",))


def t_hello():
    held("a tls hello and no more", client_hello())


def t_slow():
    show("%d requests to %d, a byte of header each 0.2 s"
         % (MOST[WEB] - 8, WEB))
    socks = [tls(WEB) for _ in range(MOST[WEB] - 8)]
    try:
        for s in socks:
            s.sendall(b"GET / HTTP/1.1\r\nX-A: ")
        for _ in range(5):
            for s in socks:
                s.sendall(b"a")
            user_gets_in("beside slow requests")
            time.sleep(0.2)
    finally:
        for s in socks:
            s.close()


def t_frames():
    good = frame(PASSWD)
    for what, sent in (
            ("bytes that are no frame", b"\x01" * 100),
            ("a frame of 4 GB", frame(PASSWD, length=0xfffffffe)),
            ("a frame of 2 GB", frame(PASSWD, length=0x7fffffff)),
            ("a frame of nothing", frame(PASSWD, length=0)),
            ("a first frame numbered 7", frame(PASSWD, nb=7)),
            ("a frame with its end marker wrong",
             good[:46] + b"\0\0" + good[48:])):
        mark = ti.syslog_mark()
        show("%s to 127.0.0.1:%d" % (what, DOORS))
        s = tcp(DOORS, sent)
        got, closed = answer(s)
        port = s.getsockname()[1]
        s.close()
        if got or not closed:
            raise Fail("%s: %d bytes answered, %s" % (
                what, len(got), "closed" if closed else "left open"))
        kerr(mark, what, "doors port: 127.0.0.1:%d to port %d refused"
             % (port, DOORS), ("cloonix-proxymous",))
    s = tcp(DOORS, good[:30])
    s.close()
    user_gets_in("after bad frames")


def t_password():
    for how, opened in (("in clear", tcp), ("in tls", tls)):
        show("a wrong password %s to 127.0.0.1:%d" % (how, DOORS))
        s = opened(DOORS)
        s.sendall(frame("not_" + PASSWD))
        got, closed = answer(s)
        s.close()
        if got or not closed:
            raise Fail("a wrong password %s: %r" % (how, got[:80]))
    w = Web()
    right, w.auth = w.auth, base64.b64encode(
        ("%s:not_%s" % (NET, PASSWD)).encode()).decode()
    t, mark = time.time(), ti.syslog_mark()
    st, body = w.request("GET", "/ctl/topo")
    if st != 401 or body or time.time() - t < 0.9:
        raise Fail("a wrong password on the web port: %d %r in %.1f s, a 401 "
                   "and nothing more after a second wanted"
                   % (st, body[:80], time.time() - t))
    kerr(mark, "a wrong password on the web port",
         "web port: wrong password from 127.0.0.1:", ("cloonix-proxymous",))
    w.auth = right
    user_gets_in("after wrong passwords")


def t_replay():
    show("a frame of the password twice in one connection")
    s = tcp(DOORS, frame(PASSWD))
    first = s.recv(4096)
    if struct.unpack(">H", first[10:12])[0] != LINK_OK:
        raise Fail("the first frame of the password: %r" % first[:60])
    s.sendall(frame(PASSWD))
    got, closed = answer(s)
    s.close()
    if not closed:
        raise Fail("a frame sent again as it was is taken: %r" % got[:60])


def t_unsigned():
    CL = client_modules("client")[0]
    path = "%s/doors_%d.sock" % (proxy_dir(NET), DOORS)
    ask = b"OK\0unsigned"
    dump = b"\xca\xfe\xde\xca" * 2 + b'{"fctident":"list_commands_req","tid":0}'

    def talk(first, then=None):
        """the first frame answered: signed or not; the request after it: the
        bytes of its answer, 0 for a close"""
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(5)
        s.connect(path)
        try:
            s.sendall(first)
            got = s.recv(4096)
            if len(got) < 48:
                return None, 0
            signed = got[14:46] != bytes(32)
            if signed and got[14:46] != hmac.new(
                    PASSWD.encode().ljust(32, b"\0"), got[48:],
                    hashlib.sha256).digest():
                raise Fail("the answer to a first frame has a wrong hmac")
            s.sendall(then)
            try:
                return signed, len(s.recv(4096))
            except ConnectionResetError:
                return signed, 0
        finally:
            s.close()

    plain, sealed = (frame(who, dump, 2, val=202) for who in (None, PASSWD))
    for what, first, then, want in (
            ("asked, then not signed", frame(PASSWD, ask), plain,
             (False, True)),
            ("a client of before, signed", frame(PASSWD), sealed,
             (True, True)),
            ("not asked, then not signed", frame(PASSWD), plain,
             (True, False)),
            ("asked with a wrong password", frame("not_" + PASSWD, ask), plain,
             (None, False)),
            ("asked, itself not signed", frame(None, ask), plain,
             (None, False))):
        signed, nb = talk(first, then)
        print("      %-28s %s, %d bytes" % (what, {
            None: "closed", True: "signed", False: "not signed"}[signed], nb))
        if (signed, nb > 0) != want:
            raise Fail("%s: %s, %d bytes answered" % (what, signed, nb))
    os.environ["CLOONIX_REQUIRE_TLS"] = "1"
    try:
        door = CL.Doorways("127.0.0.1", DOORS, PASSWD)
    finally:
        del os.environ["CLOONIX_REQUIRE_TLS"]
    lines = CL.command_lines(door)
    door.close()
    if door.local or not door.signed or lines is None:
        raise Fail("the client in tls: local %s, signed %s, answer %s" % (
            door.local, door.signed, lines))


def t_sender():
    w = Web()
    evil = "https://evil.example"

    def site(dest, mode="no-cors"):
        return ("Sec-Fetch-Site: cross-site", "Sec-Fetch-Dest: " + dest,
                "Sec-Fetch-Mode: " + mode)

    def case(c):
        path, origin, more, want = c
        st, _ = w.request("GET", path, None, origin, more=more)
        if st != want:
            raise Fail("GET %s of another site (%s, %s): %d, %d wanted"
                       % (path, origin, " ".join(more), st, want))

    ws = ("Upgrade: websocket", "Connection: Upgrade",
          "Sec-WebSocket-Version: 13", "Sec-WebSocket-Key: "
          + base64.b64encode(b"0123456789abcdef").decode())
    cases = [(p, evil, ws, 403) for p in
             ("/topo", "/images", "/play", "/rec", "/sh-%s/box/x/ws" % NET,
              "/vnc-x/ws", "/ws-sock_x_0/ws",
              "/play?Host:evil.example", "/play?Origin:https://" + w.host)]
    cases += [(p, None, site(d), 403) for p, d in
              (("/", "iframe"), ("/", "image"), ("/cr-topo-core.js", "script"),
               ("/files/list?dir=", "script"), ("/files/get?dir=&name=x",
                                                "image"),
               ("/ctl/topo", "document"), ("/ws-sock_x_0/", "iframe"),
               ("/?Sec-Fetch-Site:none", "iframe"))]
    cases += [("/", None, site("document", "navigate"), 200),
              ("/", "null", (), 403)]
    # http_fail logs 10 lines in 10 s, more are counted
    each("requests of another site", cases, case)


def t_answers():
    w = Web()
    for path, want in (("/", 200), ("/sh-%s/ssh/x/" % NET, 200),
                       ("/files/list?dir=", 200), ("/no_such", 404)):
        s = w._sock()
        s.sendall(("GET %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Basic %s"
                   "\r\n\r\n" % (path, w.host, w.auth)).encode())
        got, _ = answer(s)
        s.close()
        head = got.split(b"\r\n\r\n")[0].decode().split("\r\n")
        need = ["X-Content-Type-Options: nosniff",
                "X-Frame-Options: SAMEORIGIN",
                "Cross-Origin-Resource-Policy: same-origin"]
        if path == "/":
            need.append("Content-Security-Policy: script-src 'self';")
        lacks = [n for n in need if not any(h.startswith(n) for h in head)]
        if lacks or " %d " % want not in head[0]:
            raise Fail("GET %s: %s, without %s" % (path, head[0], lacks))
        print("      %s: %s" % (path, ", ".join(n.split(":")[0]
                                                for n in need)))


def t_guest():
    clean(GUEST, NAT)
    add_cnt(GUEST, "s")
    must(cli("add", "nat", NAT), "add nat")
    for what in ((GUEST, "eth0", LAN), (NAT, LAN)):
        must(cli("plug", *what), "plug %s" % what[0])
    wait_answer(GUEST)
    address(GUEST, 0, "10.117.0.10/24")
    ssh(GUEST, "ip route replace default via 10.117.0.1")
    srv = socket.create_server(("", 0))
    srv.settimeout(1)
    mine = [ip for ip in subprocess.run(
        ["hostname", "-I"], capture_output=True, text=True).stdout.split()
        if "." in ip][:1]
    free = srv.getsockname()[1]
    shipped = PASSWD == NET + "clown"
    try:
        for ip in ["10.117.0.1"] + mine:
            for port, wanted in ((free, True), (DOORS, not shipped),
                                 (WEB, not shipped)):
                mark = ti.syslog_mark()
                got = ssh(GUEST, "timeout 5 bash -c '</dev/tcp/%s/%d' "
                          "2>/dev/null && echo in || echo out" % (ip, port),
                          timeout=30).split()[-1] == "in"
                if got != wanted:
                    raise Fail("a guest at %s port %d of the host: %s" % (
                        ip, port, "let in" if got else "refused"))
                if port == DOORS and shipped and ip == "10.117.0.1":
                    kerr(mark, "a guest at the doors port", "10.117.0.10 "
                         "refused at port %d of the host" % DOORS)
    finally:
        srv.close()
        clean(GUEST, NAT)


def t_flood():
    mark, before, end = ti.syslog_mark(), daemons(), time.time() + 5
    nb = [0, 0]

    def many(i, opened, port):
        while time.time() < end:
            try:
                opened(port).close()
                nb[i] += 1
            except OSError:
                pass

    show("5 s of connections and of handshakes to %d and %d" % (DOORS, WEB))
    todo = [threading.Thread(target=many, args=a) for a in
            ((0, tcp, DOORS), (0, tcp, WEB), (1, tls, DOORS), (1, tls, WEB))]
    for t in todo:
        t.start()
    worst = 0
    while time.time() < end - 0.5:
        t = time.time()
        user_gets_in("in a flood", most=5)
        worst = max(worst, time.time() - t)
        time.sleep(0.2)
    for t in todo:
        t.join()
    print("      %d connections, %d handshakes; the user gets in under "
          "%.2f s" % (nb[0], nb[1], worst))
    if worst > 2:
        raise Fail("in a flood of connections the user waits %.1f s" % worst)
    if daemons() != before:
        raise Fail("a daemon did not live through the flood: %s, now %s"
                   % (before, daemons()))
    if b"heartbeats" in ti.syslog_after(mark):
        raise Fail("heartbeats lost in the flood")


def sub_open_ports():
    before = {b: ti.fds_of(b) for b in ("cloonix-proxymous",
                                        "cloonix-doorways")}
    seen = ti.web_conns()
    pids = daemons()
    steps(t_silent, t_hello, t_slow, t_frames, t_password, t_replay,
          t_unsigned, t_sender, t_answers, t_guest, t_flood)
    if daemons() != pids:
        raise Fail("a daemon died: %s, now %s" % (pids, daemons()))
    end = time.time() + 40
    while True:
        over = ["%s %d -> %d" % (b, n, ti.fds_of(b)) for b, n in before.items()
                if ti.fds_of(b) > n + 2 + ti.web_aside(seen)]
        if not over:
            break
        if time.time() > end:
            raise Fail("descriptors not back after the unknown: %s"
                       % ", ".join(over))
        time.sleep(1)
    must(cli("dump", "topo", quiet=True), "dump topo")


if __name__ == "__main__":
    run("an unknown at the open ports", sub_open_ports)
