#!/usr/bin/env python3
"""sub_web_consoles - the terminals and the desktop of the canvas, opened as
the browser opens them on the web port.

  ssh        /sh-<net>/ssh/<guest>/ws of a container and of a kvm, the
             cloonix exec pipe in a pty: a command typed and its answer, a
             resize message read back by stty size, exit closes it
  shk        /sh-<net>/shk/<kvm>/ws, the serial console of the kvm: a
             return gives its login prompt
  box        /sh-<net>/box/<cnt>/ws, the console of the container: a
             command typed and its answer
  late       a page that tells what its terminal has shown is never more
             than some 1 MB late: 4 MB of output stop there, and come
             whole once they are told as shown
  refused    an ssh console of a name of no guest: KO_name_not_found
             written in the terminal; a console of no kind: the reason of
             the server written in the terminal, then a close frame
  desktop    POST /ctl/vnc-desktop of the kvm gives /vnc-<kvm>/, the page
             and rfb.js of novnc are served under it, its websocket gives
             the RFB greeting of the kvm and the security types after the
             version; the desktop of a container and of no item a 404 with
             a KERR of the gui server, for the POST, the page and the
             websocket; after the del of the kvm, its desktop a 404
"""
import re
import time
import testitall as ti
from sublib import *

C, K = "tisubXc", "tisubXk"
NONE = "tisubXnone"


def term(w, kind, guest):
    return w.ws("/sh-%s/%s/%s/ws" % (NET, kind, guest))


def typed(ws, keys):
    """keys typed in the terminal, as xterm sends them: binary frames"""
    ws.send(keys.encode(), op=2)


def until(ws, what, want, secs):
    """the bytes of the terminal until want, a regex of bytes, is in them"""
    got, end = b"", time.time() + secs
    while time.time() < end and not ws.closed:
        for op, payload in ws.frames(0.5):
            if op in (1, 2):
                got += payload
        m = re.search(want, got)
        if m:
            return m
    raise Fail("%s: no %r in %d s%s, the terminal shows: %r"
               % (what, want, secs, " (closed)" if ws.closed else "",
                  got[-300:]))


def ssh_console(w, guest):
    ws = term(w, "ssh", guest)
    try:
        # the typed line shows TI$((6*7))X, the answer only TI42X
        typed(ws, "echo TI$((6*7))X\r")
        until(ws, "ssh console of %s" % guest, rb"TI42X", 30)
        # as the page sends it, JSON.stringify: no space
        ws.send(b'{"cols":101,"rows":37}', op=1)
        typed(ws, "echo SZ$(stty size | tr ' ' x)Z\r")
        until(ws, "ssh console of %s, resized" % guest, rb"SZ37x101Z", 15)
        typed(ws, "exit\r")
        closed_within(ws, 15, "the ssh console of %s after exit" % guest)
    finally:
        ws.close()
    print("      ssh console of %s: a command, a resize to 101x37 read back, "
          "exit closes it" % guest)


def paste(ws, guest, size=300000):
    """A long paste, cut in frames of 131000 bytes as chrome cuts it, on a
    console that echoes it: whole, both ways."""
    typed(ws, "stty raw -echo; echo RA$((6*7))W; head -c %d | tee /dev/stderr "
              "| wc -c; stty sane\r" % size)
    until(ws, "box console of %s, raw" % guest, rb"RA42W", 20)
    data = b"p" * size
    for i in range(0, size, 131000):
        ws.send(data[i:i + 131000], op=0 if i else 2, fin=i + 131000 >= size)
    until(ws, "a paste of %d bytes in the box console of %s" % (size, guest),
          rb"p%d\b" % size, 60)
    typed(ws, "echo CR$((6*7))N\r")
    until(ws, "box console of %s after the paste" % guest, rb"CR42N", 20)


def late(w, guest, size=4000000, ahead=1000000):
    """The output of a program held by a page that has not shown it, SHELL_AHEAD
    of web_pty.c, then whole."""
    ws = term(w, "ssh", guest)
    try:
        typed(ws, "stty -echo; echo RA$((6*7))W\r")
        until(ws, "ssh console of %s" % guest, rb"RA42W", 30)
        ws.send(b'{"ack":1}', op=1)
        typed(ws, "head -c %d /dev/zero | tr '\\0' x; echo EN$((6*7))D\r" % size)
        got, tail, told, quiet, end = 0, b"", False, 0, time.time() + 90
        while b"EN42D" not in tail and time.time() < end and not ws.closed:
            nb = 0
            for op, payload in ws.frames(0.5):
                if op in (1, 2):
                    nb += len(payload)
                    tail = (tail + payload)[-200:]
            got += nb
            quiet = 0 if nb else quiet + 1
            if told and nb:
                ws.send(b'{"ack":%d}' % nb, op=1)
            # what came before this count is part of what the server holds
            elif not told and got > 0.9 * ahead and quiet >= 4:
                held = got
                ws.send(b'{"ack":%d}' % got, op=1)
                told = True
        if not told or held > 2 * ahead or got < size:
            raise Fail("ssh console of %s, %d bytes of output for a page that "
                       "shows nothing: %s, then %d in all, the end %r"
                       % (guest, size, "held at %d" % held if told else
                          "not held", got, tail[-40:]))
    finally:
        ws.close()
    print("      ssh console of %s: %d bytes of output held at %d while the "
          "page has not shown them, then whole" % (guest, size, held))


def refused(w):
    ws = term(w, "ssh", NONE)
    try:
        until(ws, "ssh console of no guest", rb"refused the leg to %s: "
              rb"KO_name_not_found" % NONE.encode(), 20)
    finally:
        ws.close()
    mark = ti.syslog_mark()
    ws = w.ws("/sh-%s/nokind/%s/ws" % (NET, C))
    try:
        until(ws, "console of no kind", rb"\x1b\[31mcloonix: a console is "
              rb"ssh, shk or box", 10)
        closed_within(ws, 10, "a console of no kind, refused")
    finally:
        ws.close()
    kerr(mark, "a console of no kind", "a console is ssh, shk or box",
         ("cloonix-gui-server",))
    print("      refused: KO_name_not_found of no guest, and the reason of "
          "the server for a console of no kind, in the terminal")


def no_desktop(w, name, what):
    """A desktop refused with a 404 and a KERR: the POST, the page, the
    websocket."""
    mark = ti.syslog_mark()
    st, body = w.request("POST", "/ctl/vnc-desktop",
                         '{"name":"%s"}' % name)
    if st != 404:
        raise Fail("the desktop of %s, %s: POST answered %d %s, a 404 wanted"
                   % (name, what, st, body.strip()))
    st, body = w.request("GET", "/vnc-%s/" % name)
    if st != 404:
        raise Fail("the desktop of %s, %s: the page answered %d, a 404 "
                   "wanted" % (name, what, st))
    try:
        w.ws("/vnc-%s/ws" % name).close()
        raise Fail("the desktop of %s, %s: its websocket opened" % (name, what))
    except Fail as err:
        if " 404 " not in str(err):
            raise
    kerr(mark, "the desktop of %s, %s" % (name, what),
         "the desktop of %s: the net has no kvm of that name" % name,
         ("cloonix-gui-server",), count=3)


def desktop(w):
    st, body = w.request("POST", "/ctl/vnc-desktop", '{"name":"%s"}' % K)
    if st != 200 or json.loads(body).get("url") != "/vnc-%s/" % K:
        raise Fail("POST /ctl/vnc-desktop of %s: %d %s" % (K, st, body))
    st, page = w.request("GET", "/vnc-%s/" % K)
    if st != 200 or "core/rfb.js" not in page:
        raise Fail("the desktop page of %s: %d, no core/rfb.js in it" % (K, st))
    st, js = w.request("GET", "/vnc-%s/novnc/core/rfb.js" % K)
    if st != 200 or "export default class RFB" not in js:
        raise Fail("rfb.js under /vnc-%s/: %d, not the RFB of novnc" % (K, st))
    ws = w.ws("/vnc-%s/ws" % K)
    try:
        got, end = b"", time.time() + 15
        while len(got) < 12 and time.time() < end and not ws.closed:
            got += b"".join(p for op, p in ws.frames(0.5) if op == 2)
        if not got.startswith(b"RFB 003."):
            raise Fail("the desktop of %s: %r, the RFB greeting wanted"
                       % (K, got[:40]))
        ws.send(got[:12], op=2)
        sec, end = b"", time.time() + 10
        while len(sec) < 2 and time.time() < end and not ws.closed:
            sec += b"".join(p for op, p in ws.frames(0.5) if op == 2)
        if len(sec) < 2 or sec[0] == 0:
            raise Fail("the desktop of %s: %r after the version, a list of "
                       "security types wanted" % (K, sec[:40]))
    finally:
        ws.close()
    print("      desktop of %s: its url, the page, rfb.js, %r and %d security "
          "type(s)" % (K, got[:11].decode(), sec[0]))
    # a KERR site logs 10 lines in 10 s: the refusals in a window of their own
    time.sleep(10)
    no_desktop(w, C, "a container")
    no_desktop(w, NONE, "no item")
    print("      the desktop of a container and of no item: a 404 and a KERR "
          "for the POST, the page and the websocket")


def sub_web_consoles():
    w = Web()
    clean(C, K)
    try:
        add_cnt(C, "s")
        wait_answer(C)
        ssh_console(w, C)
        late(w, C)
        ws = term(w, "box", C)
        try:
            typed(ws, "echo CR$((6*7))N\r")
            until(ws, "box console of %s" % C, rb"CR42N", 20)
            paste(ws, C)
        finally:
            ws.close()
        print("      box console of %s: a command answered, a paste of 300000 "
              "bytes whole" % C)
        refused(w)
        if not no_kvm("the ssh, the serial console and the desktop of a kvm"):
            kvm(K)
            ssh_console(w, K)
            ws = term(w, "shk", K)
            try:
                # a guest in french writes "login :"
                typed(ws, "\r")
                until(ws, "serial console of %s" % K, rb"login ?:", 30)
            finally:
                ws.close()
            print("      serial console of %s: its login prompt" % K)
            desktop(w)
            delete(K)
            time.sleep(10)
            no_desktop(w, K, "deleted")
            print("      the desktop of %s once deleted: a 404" % K)
        delete(C)
    finally:
        clean(C, K)


if __name__ == "__main__":
    run("web consoles and desktop", sub_web_consoles)
