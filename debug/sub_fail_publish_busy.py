#!/usr/bin/env python3
"""sub_fail_publish_busy - publish= on a host port something else already
holds: proxymous cannot bind it, the server answers ko "the host could not
hold the ports" at once, the nat still carries traffic, and a publish on a
free port works right after. The port and why are a KERR of proxymous in the
syslog of the net. A nat added on that port is refused with the same words,
its name free at once.
Then 16 ports, the most, each with its address, all open.
"""
import socket
import threading
import time
import http.server
import socketserver
import testitall as ti
from sublib import *

C, N, L, N2 = "tisubPb", "tisubPbn", "tisubPbl", "tisubPbm"


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


def fetch(port):
    return ssh(C, "exec 3<>/dev/tcp/10.117.0.1/%d; printf 'GET / HTTP/1.0"
               "\\r\\n\\r\\n' >&3; head -c 12 <&3" % port)


def port_said(mark, port):
    """The KERR of proxymous on the port it cannot hold, since mark."""
    want = ("nat %s: port tcp %d of the host cannot be held: " % (N, port)
            ).encode()
    end = time.time() + 10
    while True:
        got = [l for l in ti.syslog_after(mark).splitlines()
               if want in l and b"KERR" in l]
        if got:
            print("      %s" % got[-1].decode("utf-8", "replace")[-200:])
            return
        if time.time() > end:
            raise Fail("no KERR \"%s\" in %s 10 s after the refusal"
                       % (want.decode(), ti.SYSLOG))
        time.sleep(0.2)


def add_refused(bport):
    r = cli("add", "nat", N2, "publish=%d:80" % bport, ack=90)
    why = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or "could not hold" not in why:
        raise Fail("add nat on a port already held: exit %d: %s"
                   % (r.returncode, why))
    must(cli("add", "nat", N2, "publish=%d:80" % host_port_free()),
         "add nat of the same name, on a free port")
    delete(N2)


def sixteen():
    """the most a nat publishes, an address to each, by the add and by a cnf"""
    ports, spec = [], []
    while len(ports) < 16:
        port = host_port_free()
        if port not in ports:
            ports.append(port)
    for port in ports:
        spec.append("publish=127.0.0.1:%d:%d" % (port, port))
    must(cli("add", "nat", N2, *spec), "add nat, 16 ports")
    for how in ("add nat", "cnf"):
        shut = []
        for port in ports:
            try:
                socket.create_connection(("127.0.0.1", port), 5).close()
            except ConnectionResetError:
                pass
            except OSError:
                shut.append(port)
        if shut:
            raise Fail("%s of 16 ports with an address: ok said, %d are not "
                       "open" % (how, len(shut)))
        if dump_list().count("publish=127.0.0.1:") != 16:
            raise Fail("%s of 16 ports: dump commands has %s"
                       % (how, dump_list()))
        if how == "add nat":
            must(cli("cnf", N2, "publish=none"), "cnf publish=none")
            must(cli("cnf", N2, *spec), "cnf, 16 ports")
    delete(N2)


def sub_fail_publish_busy():
    clean(C, N, N2)
    srv = socketserver.TCPServer(("127.0.0.1", 0), Quiet)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    show("python3 -m http.server %d --bind 127.0.0.1" % port)
    busy = socket.socket()
    busy.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    busy.bind(("0.0.0.0", 0))
    busy.listen(1)
    bport = busy.getsockname()[1]
    show("a listener of this test holds 0.0.0.0:%d" % bport)
    try:
        must(cli("add", "nat", N), "add nat")
        wait_topo(N, True)
        must(cli("plug", N, L), "plug")
        add_cnt(C, "s")
        must(cli("plug", C, "eth0", L), "plug")
        wait_answer(C)
        address(C, 0, "10.117.0.10/24")
        ssh(C, "ip route replace default via 10.117.0.1")
        if not fetch(port).startswith("HTTP/1.0 200"):
            raise Fail("the nat does not carry traffic before the test")
        hmark = ti.syslog_mark()
        r = cli("cnf", N, "publish=%d:8080" % bport, ack=90)
        if r.returncode == 0:
            raise Fail("a publish on a port already held was reported ok")
        why = (r.stdout + r.stderr).strip()
        if "could not hold" not in why:
            raise Fail("the refusal does not say the host could not hold the "
                       "ports: %s" % why)
        port_said(hmark, bport)
        add_refused(bport)
        sixteen()
        if not fetch(port).startswith("HTTP/1.0 200"):
            raise Fail("the nat does not carry traffic after the refusal")
        must(cli("cnf", N, "publish=%d:8080" % host_port_free(),
                 ack=90), "cnf publish on a free port after the failure")
        must(cli("cnf", N, "publish=none", ack=90),
             "cnf <nat> publish=none")
        if not fetch(port).startswith("HTTP/1.0 200"):
            raise Fail("the nat does not carry traffic after the recovery")
        delete(C)
        delete(N)
    finally:
        busy.close()
        srv.shutdown()
        clean(C, N, N2)


if __name__ == "__main__":
    run("publish on a busy port", sub_fail_publish_busy)
