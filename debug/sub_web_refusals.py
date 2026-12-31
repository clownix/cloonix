#!/usr/bin/env python3
"""sub_web_refusals - what the web port must say no to: no credentials 401, a
browser origin that is not this host 403, a GET of /ctl sent by another site
403 and one of /ctl/rma 404, the net kept, a path with .. 403, a directory 404, a demo file
outside the demos 400, /topo without an upgrade 400, an unknown /ctl or /files
404, a POST with no name, a name with a backslash, a control character or
a leading dot, or a body over its bound 400 and nothing created, a
request line that is not one 400, a header with no end, a console path
with a net name too long 500, and a console of a container of the peer net,
its reason in the terminal and a close, while one of its own net opens. Each refusal but
the 401 of no credentials, the start of every login, leaves a KERR of the gui
server. The password of the net is on the command line of no process.
Logins that are none, not Basic, not base64, no colon, another user, an empty
password: a 401 and the reason in the syslog; the requests of the canvas with
a field missing, out of its values, or a path for a name: 400.
"""
import base64
import os
import socket
from sublib import *

OWN, OTHER = "tisubWo", "tisubWp"


def console(w, net, cnt):
    """What the web port sends within 5 s on a box console of cnt of net:
    the 101 of the upgrade, then a pty, or the reason of a refusal written
    in the terminal and a close frame."""
    path = "/sh-%s/box/%s/ws" % (net, cnt)
    show("websocket https://%s%s" % (w.host, path))
    key = base64.b64encode(os.urandom(16)).decode()
    hdr = ["GET %s HTTP/1.1" % path, "Host: " + w.host,
           "Upgrade: websocket", "Connection: Upgrade",
           "Sec-WebSocket-Key: " + key, "Sec-WebSocket-Version: 13",
           "Authorization: Basic " + w.auth]
    s = w._sock()
    s.settimeout(5)
    got = b""
    try:
        s.sendall(("\r\n".join(hdr) + "\r\n\r\n").encode())
        while True:
            chunk = s.recv(4096)
            if not chunk:
                break
            got += chunk
    except socket.timeout:
        pass
    finally:
        s.close()
    if b" 101 " not in got.split(b"\r\n", 1)[0]:
        raise Fail("websocket %s: %r" % (path, got[:120]))
    return got


def gui_kerr(mark, what, words=None):
    """A KERR of the gui server of the net since mark, with words in it when
    given."""
    kerr(mark, what, words or "", ("cloonix-gui-server",), timeout=5)


def no_passwd_on_argv(w):
    """The password of the net on the command line of no process: ps shows
    a command line to every user."""
    if w.passwd == NET:
        print("      (the password is the name of the net, not checked)")
        return
    pw, bad = w.passwd.encode(), []
    for d in os.listdir("/proc"):
        try:
            args = open("/proc/%s/cmdline" % d, "rb").read().split(b"\0")
        except OSError:
            continue
        if pw in args:
            bad.append(b" ".join(a for a in args if a != pw)[:100]
                       .decode(errors="replace"))
    if bad:
        raise Fail("the password of %s on the command line of: %s"
                   % (NET, "; ".join(bad)))
    print("      the password of %s on no command line" % NET)


def no_end(w, size, wait):
    """A request header of size bytes with no end, the connection closed
    wait seconds after: over 16384 bytes, a 431; under, the peer left."""
    show("tls -> web port %s: a header of %d bytes with no end" % (w.port, size))
    blob = b"GET / HTTP/1.1\r\nHost: x\r\nX-A: "
    blob += b"a" * (size - len(blob))
    s = w._sock()
    try:
        s.sendall(blob)
        time.sleep(wait)
    except OSError:
        pass
    finally:
        s.close()


def consoles(w):
    clean(OWN)
    if in_topo(OTHER, net=PEER):
        cli("del", OTHER, net=PEER, quiet=True)
        wait_topo(OTHER, False, net=PEER)
    add_cnt(OWN, "v")
    add_cnt(OTHER, "v", net=PEER)
    wait_answer(OWN)
    wait_answer(OTHER, net=PEER)
    said = b"\x1b[31mcloonix: "
    got = console(w, NET, OWN)
    if (b"500 Internal" in got) or (said in got):
        raise Fail("the console of %s, a container of %s, was refused: %r"
                   % (OWN, NET, got[-160:]))
    mark = ti.syslog_mark()
    got = console(w, PEER, OTHER)
    if (said + b"this port serves the consoles of its own net only"
            not in got) or (b"\x88\x00" not in got):
        raise Fail("the web port of %s opened the console of %s, a container "
                   "of %s, or refused it with no reason and no close: %r"
                   % (NET, OTHER, PEER, got[-160:]))
    # the journal of a rocky gives its lines to the syslog up to 10 s late
    end = time.time() + 30
    while b"refused a console of the net %s" % PEER.encode() \
            not in ti.syslog_after(mark):
        if time.time() > end:
            raise Fail("the console of %s refused with no KERR" % OTHER)
        time.sleep(0.2)
    cli("del", OTHER, net=PEER, quiet=True)
    clean(OWN)
    wait_topo(OTHER, False, net=PEER)


def logins(w):
    """What is no login of this net: a 401 each, that asks again, and why in
    the syslog; the user typed is told, never the password."""
    def basic(text):
        return "Basic " + base64.b64encode(text.encode()).decode()
    for sent, words in (
            ("Bearer abc", "is not Basic"),
            ("Basic", "is not Basic"),
            ("Basic !!!!", "is not base64"),
            (basic(NET), "no colon in"),
            (basic("root:" + w.passwd), "not the net name, root was offered"),
            (basic(NET + ":"), "wrong password from")):
        mark = ti.syslog_mark()
        st, _ = w.request("GET", "/", auth=False,
                          more=("Authorization: " + sent,))
        if st != 401:
            raise Fail("Authorization: %s: %d, wanted 401" % (sent, st))
        kerr(mark, "Authorization: %s" % sent, words, timeout=30)
    print("      six logins that are none: a 401 and its reason each")


def malformed(w, mine):
    """A field missing, out of its values, a path for a name: 400"""
    for path, body in (
            ("link", {"name": "x", "num": 0, "up": 2}),
            ("position", {"name": "x", "x": 1}),
            ("poseth", {"name": "x", "num": 0}),
            ("note", {"name": "x"}),
            ("snf", {"name": "x", "num": 0, "on": 7}),
            ("cnf-sat", {"name": "x", "cmd": "st1 fade_down=f", "txt": ""}),
            ("cnf-sat", {"name": "x", "cmd": "st1 fade_down=f",
                         "txt": "0 1\n" * 10001}),
            ("cnf-map", {"name": "x", "cmd": "x=1\ny=2"}),
            ("cnf-a2b", {"name": "x", "dir": 2, "cmd": "loss", "val": 1}),
            ("cnf-a2b-profile", {"name": "x", "dir": 0, "file": "a/b",
                                 "txt": "0 loss=1"}),
            ("cnf-a2b-profile", {"name": "x", "dir": 0, "file": "f",
                                 "txt": ""}),
            ("webshark-save", {"sock": "../x"}),
            ("start?sock=", None), ("start?sock=../x", None),
            ("start?sock=x&snf_sock=../y", None), ("stop?sock=../x", None)):
        st, got = w.request("POST" if body else "GET", "/ctl/" + path,
                            json.dumps(body) if body else None, mine)
        if st != 400:
            raise Fail("/ctl/%s %s: %d %s, wanted 400" % (
                path, json.dumps(body)[:100], st, got[:200]))
    print("      sixteen requests malformed: a 400 each")


def sub_web_refusals():
    w = Web()
    mine = "https://" + w.host
    logins(w)
    cases = (
        ("GET", "/", None, None, False, 401),
        ("GET", "/", None, "https://evil.example:4444", True, 403),
        ("GET", "/", None, "null", True, 403),
        ("GET", "/../../etc/passwd", None, mine, True, 403),
        ("GET", "/files/get?dir=../../etc&name=passwd", None, mine, True, 400),
        ("GET", "/files/get?dir=x&name=../../../etc/passwd", None, mine, True,
         400),
        ("GET", "/files/nosuch", None, mine, True, 404),
        ("GET", "/topo", None, mine, True, 400),
        ("GET", "/images", None, mine, True, 400),
        ("GET", "/ctl/no_such_thing", None, mine, True, 404),
        ("POST", "/ctl/add-lan", "{}", mine, True, 400),
        ("POST", "/ctl/add-lan", '{"name": "%s"}' % ("x" * 600), mine, True,
         400),
        ("POST", "/ctl/add-lan", '{"name": "a\\\\b"}', mine, True, 400),
        ("POST", "/ctl/add-lan", '{"name": "a\x01b"}', mine, True, 400),
        ("POST", "/ctl/add-lan", '{"name": ".a"}', mine, True, 400),
        ("POST", "/ctl/add-cnt", '{"image":"x"}', mine, True, 400),
        ("POST", "/ctl/add-edge", '{"name":"x"}', mine, True, 400),
        ("POST", "/ctl/save-vm", "{}", mine, True, 400),
        ("POST", "/ctl/wireshark-start", "{}", mine, True, 400),
        ("POST", "/ctl/cnf-setting", "{}", mine, True, 400),
        ("GET", "/no_such_file.html", None, mine, True, 404),
        ("GET", "/audio", None, mine, True, 404),
        ("GET", "/ctl/rma", None, None, True, 404),
        ("GET", "/sh-%s/box/x/ws" % ("n" * 200), None, mine, True, 500),
    )
    # a link or an image of another site: no Origin, the credentials sent
    mark = ti.syslog_mark()
    for path in ("/ctl/rma", "/ctl/start?sock=sock_x_0", "/ctl/stop?sock=x"):
        st, _ = w.request("GET", path, more=("Sec-Fetch-Site: cross-site",))
        if st != 403:
            raise Fail("GET %s sent by another site: %d, wanted 403"
                       % (path, st))
    gui_kerr(mark, "a GET of /ctl sent by another site", "another origin")
    # a KERR site logs 10 lines in 10 s at most, http_fail is one: the
    # refusals start in a window of their own
    time.sleep(10)
    for method, path, body, origin, auth, want in cases:
        mark = ti.syslog_mark()
        st, _ = w.request(method, path, body, origin, auth)
        if st != want:
            raise Fail("%s %s (origin %s, auth %s): %d, wanted %d"
                       % (method, path, origin, auth, st, want))
        if want != 401:
            gui_kerr(mark, "%s %s, a %d" % (method, path, want),
                     "at most, not read" if body and len(body) > 510 else
                     "no name or a bad one" if path == "/ctl/add-lan" else
                     None)
    mark = ti.syslog_mark()
    no_end(w, 20000, 1)
    gui_kerr(mark, "a header of 20000 bytes", "no end in its first 16384")
    mark = ti.syslog_mark()
    no_end(w, 100, 1)
    gui_kerr(mark, "a header of 100 bytes, then gone", "header with no end")
    st, _ = w.request("GET", "/", None, mine)
    if st != 200:
        raise Fail("GET / with the right origin: %d" % st)
    if "(no objects)" not in topo():
        raise Fail("a refused request created something:\n%s" % topo())
    malformed(w, mine)
    if "(no objects)" not in topo():
        raise Fail("a malformed request created something:\n%s" % topo())
    no_passwd_on_argv(w)
    consoles(w)


if __name__ == "__main__":
    run("web refusals", sub_web_refusals)
