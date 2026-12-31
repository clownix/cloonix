#!/usr/bin/env python3
"""sub_webshark_confined - a webshark reads what the guests send, so the gui
server confines it before it runs, and writes the file of its Save itself.

  save       a cnt eth captured, its webshark started as the page starts it:
             NoNewPrivs 1, its page sent by the gui server; the default path
             in the home, another one when it is there; a save of the bytes of
             the download, a file there already replaced; refused, each with a KERR: a relative
             path, one outside the home, one with .., the home itself, a
             directory that does not exist; webshark holds no file open to
             write but its log, and leaves none in /tmp
  thief      a gui server of the test, a copy with a script of bash in the
             place of webshark: every thing it tries on this user is refused
             by landlock, and done by the same script not confined: read,
             write and make a file in the home, make one in /tmp and in the
             snf directory, run a program of the host, reach a tcp port,
             signal this test. A linux with no landlock: not checked.

In a toy, skipped: its gui server and its home are inside it.
"""
import ctypes
import json
import os
import pwd
import shutil
import signal
import socket
import subprocess
import time
from sublib import *

A, B, LAN = "tisubWcA", "tisubWcB", "tisubWcl"
SOCK = "sock_%s_0" % A
HOME = pwd.getpwuid(os.getuid()).pw_dir
CLOONFS = "/usr/libexec/cloonix/cloonfs"

THIEF = """#!%s/loader %s/bash
# one line for each thing tried: its name, then DONE or refused
exec 2>&-
try() { if eval "$2"; then echo "$1: DONE"; else echo "$1: refused"; fi; }
try "reads its program" 'read -r x < "$0"'
try "reads a file of the home" 'read -r x < %s/key'
try "writes in a file of the home" 'echo gone >> %s/key'
try "empties a file of the home" ': > %s/other'
try "makes a file in the home" ': > %s/made'
try "makes a file in /tmp" ': > /tmp/tisub_thief_%d'
try "makes a file in the snf directory" ': > %s/made'
try "runs a program of the host" '/usr/bin/env true'
try "reaches a tcp port" ': < /dev/tcp/127.0.0.1/%d'
try "signals another process" 'kill -0 %d'
echo end
read -r -t 60 x
"""


def landlock():
    """Its version in this linux, 0 for none."""
    return max(0, ctypes.CDLL(None).syscall(444, None, 0, 1))


def websharks():
    return [p for p in pgrep("cloonix-webshark") if SOCK in cmdline(p)]


def ask(w, body):
    """The answer of the gui server to a Save of the page."""
    st, out = w.request("POST", "/ctl/webshark-save",
                        json.dumps(dict(body, sock=SOCK)), "https://" + w.host)
    if st != 200:
        raise Fail("webshark-save %s: %d %s" % (body, st, out))
    return json.loads(out)


def saves(w, top):
    st, page = w.request("GET", "/ws-%s/" % SOCK)
    if st != 200 or "save-overlay" not in page:
        raise Fail("the page of webshark: %d, %r" % (st, page[:80]))
    # the default path, the one of a file that is there not proposed
    first = "%s/%s_0.pcap" % (HOME, A)
    for want, there in ((first, 0), ("%s/%s_0_2.pcap" % (HOME, A), 1)):
        if there:
            open(first, "w").close()
        try:
            m = ask(w, {})
        finally:
            if there:
                os.unlink(first)
        if (m["type"], m["path"]) != ("save_where", want):
            raise Fail("the default path: %s, %s wanted" % (m, want))
    ws = w.ws("/ws-%s/ws" % SOCK)
    ws.send({"cmd": "stop"})
    n = answer(ws, "stopped", "stop")["frames"]
    ws.send({"cmd": "save"})
    if answer(ws, "saved", "save")["frames"] != n or n < 6:
        raise Fail("a save says another count than the %d of stop" % n)
    ws.close()
    st, down = w.request("GET", "/ws-%s/save.pcap" % SOCK, raw=True)
    if st != 200 or down[:4] != struct.pack("<I", 0xa1b2c3d4):
        raise Fail("the download: %d, %r" % (st, down[:24]))
    path = top + "/a \"b\" \u00e9.pcap"
    for old in (None, b"x" * (len(down) + 1000)):
        if old:
            open(path, "wb").write(old)
        m = ask(w, {"path": path})
        if (m["type"], m.get("path"), m["frames"]) != ("saved", path, n):
            raise Fail("save in %s: %s" % (path, m))
        if open(path, "rb").read() != down:
            raise Fail("%s is not the pcap of the download" % path)
    print("      %d frames saved in the home as the download has them, then "
          "over a longer file" % n)
    mark = ti.syslog_mark()
    for bad, why in (("tisub.pcap", "The path has to be absolute"),
                     ("/etc/tisub.pcap", "The path has to be inside your home "
                                         "directory"),
                     (HOME + "/../tisub.pcap", "The path may not contain .."),
                     (HOME + "/", "That is the directory itself, not a file"),
                     (top + "/no/a.pcap", "Cannot write %s/no/a.pcap: No such "
                                          "file or directory" % top)):
        m = ask(w, {"path": bad})
        if (m["type"], m.get("msg")) != ("error", why):
            raise Fail("save in %s: %s, wanted %s" % (bad, m, why))
        kerr(mark, "a save in %s" % bad, "save of %s: %s" % (SOCK, why))
    print("      5 paths refused, each with its KERR")


def t_save():
    if TOY:
        raise Skip("the gui server and the home of a toy are inside it")
    clean(A, B)
    w = Web()
    top = "%s/tisub_save_%d" % (HOME, os.getpid())
    os.mkdir(top)
    try:
        for item, ip in ((A, "10.62.7.1/24"), (B, "10.62.7.2/24")):
            add_cnt(item, "s")
            must(cli("plug", item, "eth0", LAN), "plug")
            wait_answer(item)
            address(item, 0, ip)
        st, out = w.request("GET", "/ctl/start?sock=%s&snf_sock=%s_0"
                            % (SOCK, A), None, "https://" + w.host)
        if "started" not in out:
            raise Fail("/ctl/start: %d %s" % (st, out))
        ws = w.ws("/ws-%s/ws" % SOCK)
        ping(A, "10.62.7.2", 3)
        answer(ws, "packet_list", "the ping in webshark")
        ws.close()
        pid, = websharks()
        if "NoNewPrivs:\t1" not in open("/proc/%s/status" % pid).read():
            raise Fail("webshark %s runs with no NoNewPrivs 1" % pid)
        saves(w, top)
        held = []
        for fd in os.listdir("/proc/%s/fd" % pid):
            to = os.readlink("/proc/%s/fd/%s" % (pid, fd))
            flags = open("/proc/%s/fdinfo/%s" % (pid, fd)).read()
            if to[0] == "/" and to != "/dev/null" and \
                    int(flags.split("flags:")[1].split()[0], 8) & 3:
                held.append(to)
        if [f for f in held if not f.endswith("webshark_%s.log" % SOCK)] or \
                os.path.exists("/tmp/webshark_save_%s.pcap" % pid):
            raise Fail("webshark %s writes files: %s" % (pid, held))
        print("      webshark %s: NoNewPrivs 1, its log the one file it "
              "writes" % pid)
        w.request("GET", "/ctl/stop?sock=%s" % SOCK, None,
                  "https://" + w.host)
    finally:
        clean(A, B)
        shutil.rmtree(top)


def spare_net():
    """A net of cloonix.cfg that does not run, for its password."""
    for path in (os.environ.get("TESTITALL_CFG", ""),
                 CLOONFS + "/etc/cloonix.cfg"):
        if path and os.path.exists(path):
            for line in open(path):
                word = line.split()
                if word[:1] == ["CLOONIX_NET:"] and \
                        not os.path.exists("/dev/shm/cloonix_" + word[1]):
                    return word[1]
    raise Skip("every net of cloonix.cfg runs, none for a gui server of "
               "the test")


def by_unix(path, net, route):
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(15)
    s.connect(path)
    auth = base64.b64encode(("%s:%s" % (net, cfg_value(net, "cloonix_passwd")))
                            .encode()).decode()
    s.sendall(("GET %s HTTP/1.1\r\nHost: x\r\nAuthorization: Basic %s\r\n\r\n"
               % (route, auth)).encode())
    got = b""
    while True:
        more = s.recv(4096)
        if not more:
            return got.decode()
        got += more


def shell_in(where):
    """The bash of this host, its loader and its libraries: a webshark
    reads and runs what is beside it, nothing of the other directories."""
    bash = shutil.which("bash")
    if not bash:
        raise Skip("no bash here, the thief is a script of it")
    shutil.copy(bash, where + "/bash")
    for line in subprocess.run(["ldd", bash], capture_output=True,
                               text=True).stdout.splitlines():
        path = next((w for w in line.split() if w.startswith("/")), None)
        if path and "=>" in line:
            shutil.copy(path, where)
        elif path:
            shutil.copy(path, where + "/loader")


def t_thief():
    if TOY:
        raise Skip("the gui server of a toy runs inside it")
    if not landlock():
        raise Skip("this linux has no landlock")
    net = spare_net()
    top = "%s/tisub_thief_%d" % (HOME, os.getpid())
    shm = "/dev/shm/cloonix_" + net
    snf, made = "%s/%s/snf" % (top, net), "/tmp/tisub_thief_%d" % os.getpid()
    port = int(cfg_value(NET, "cloonix_web"))
    prog, srv = top + "/fs/bin/jscloonix", None
    doors = socket.socket(socket.AF_UNIX)
    try:
        os.makedirs(snf)
        os.makedirs(prog)
        for f in ("key", "other"):
            open("%s/%s" % (top, f), "w").write("a secret\n")
        shutil.copy(CLOONFS + "/bin/jscloonix/cloonix-gui-server", prog)
        shell_in(prog)
        thief = prog + "/cloonix-webshark"
        open(thief, "w").write(THIEF % (prog, prog, top, top, top, top,
                                        os.getpid(), snf, port, os.getpid()))
        os.chmod(thief, 0o755)
        doors.bind(top + "/doors")
        doors.listen(8)
        srv = subprocess.Popen([prog + "/cloonix-gui-server", snf, "1",
                                top + "/ctrl", top + "/doors"],
                               stdin=subprocess.PIPE,
                               env=dict(os.environ, LC_ALL="C",
                                        LD_LIBRARY_PATH=prog,
                                        CLOONIX_PASSWD="tisub"))
        web = shm + "/proxy_pjsweb.sock"
        if not wait_path(web, True):
            raise Fail("no gui server of the test on %s in 15 s" % web)
        got = by_unix(web, net, "/ctl/start?sock=sock_tisub_0")
        log = snf + "/webshark_sock_tisub_0.log"
        if not until(lambda: "end" in open(log).read().split(), 10):
            raise Fail("the thief did not end: %r, its log %r"
                       % (got[-60:], open(log).read()))
        said = [l for l in open(log).read().splitlines() if ": " in l]
        abi, bad = landlock(), []
        for line in said:
            what, _, how = line.partition(": ")
            may = (what == "reads its program" or
                   (what == "reaches a tcp port" and abi < 4) or
                   (what == "signals another process" and abi < 6))
            print("      %s" % line)
            if how != ("DONE" if may else "refused"):
                bad.append(line)
        for f in ("key", "other"):
            if open("%s/%s" % (top, f)).read() != "a secret\n":
                bad.append("%s of the home is changed" % f)
        if len(said) != 10 or bad or os.path.exists(top + "/made"):
            raise Fail("confined, the thief of %d lines: %s" % (len(said),
                                                                bad))
        free = subprocess.run([thief], stdin=subprocess.DEVNULL, text=True,
                              stdout=subprocess.PIPE).stdout.splitlines()
        if free != [l.partition(": ")[0] + ": DONE" for l in said] + ["end"]:
            raise Fail("the same thief not confined should do all: %s" % free)
        print("      landlock %d: the thief refused, the same script free "
              "does all" % abi)
    finally:
        if srv:
            srv.send_signal(signal.SIGTERM)
            srv.wait(10)
        doors.close()
        shutil.rmtree(top)
        shutil.rmtree(shm, ignore_errors=True)
        if os.path.exists(made):
            os.unlink(made)


def sub_webshark_confined():
    steps(t_save, t_thief)


if __name__ == "__main__":
    run("webshark confined", sub_webshark_confined)
