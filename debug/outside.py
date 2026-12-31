#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""outside.py - the internet of the tests, in the machine that plays them, as
root: 1.1.1.1 and 9.9.9.9 on its lo, that answer a ping, a nameserver there
that gives 9.9.9.9 for any name, a page of one line on port 80. The tests that
look outside, nat.py, the nat of testitall.py, sub_nat_ipv6_dns.py, find the
same on a host with internet and on one without. It says up and goes on behind.
"""
import http.server
import os
import socketserver
import struct
import subprocess
import sys
import threading

HERE = ("9.9.9.9", "1.1.1.1")
PAGE = b"the internet of the tests, debug/outside.py\n"


def answer(query):
    """9.9.9.9 to a question of type A, nothing to another, no name for an
    address."""
    end = query.index(b"\0", 12) + 5
    asked = query[12:end]
    kind = struct.unpack("!H", query[end - 4:end - 2])[0]
    no_name = 3 if kind == 12 else 0
    record = struct.pack("!HHHIH4s", 0xc00c, 1, 1, 60, 4,
                         bytes(int(b) for b in HERE[0].split(".")))
    found = record if kind == 1 else b""
    return query[:2] + struct.pack("!HHHHH", 0x8580 | no_name, 1,
                                   1 if found else 0, 0, 0) + asked + found


class Name(socketserver.BaseRequestHandler):
    def handle(self):
        data, sock = self.request
        try:
            sock.sendto(answer(data), self.client_address)
        except (ValueError, struct.error):
            pass


class NameTcp(socketserver.StreamRequestHandler):
    def handle(self):
        try:
            size = struct.unpack("!H", self.rfile.read(2))[0]
            said = answer(self.rfile.read(size))
            self.wfile.write(struct.pack("!H", len(said)) + said)
        except (ValueError, struct.error, OSError):
            pass


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


class Udp(socketserver.ThreadingUDPServer):
    allow_reuse_address = daemon_threads = True


class Tcp(socketserver.ThreadingTCPServer):
    allow_reuse_address = daemon_threads = True


def main():
    # of the scope of the machine: none of its own addresses for who looks
    for ip in HERE:
        subprocess.run(["ip", "addr", "replace", ip + "/32", "dev", "lo",
                        "scope", "host"], check=True)
    servers = [cls((ip, port), what) for ip in HERE for cls, port, what in (
        (Udp, 53, Name), (Tcp, 53, NameTcp), (Tcp, 80, Page))]
    print("the internet of the tests is up: %s" % " ".join(HERE), flush=True)
    if os.fork():
        os._exit(0)
    os.setsid()
    null = os.open(os.devnull, os.O_RDWR)
    for fd in (0, 1, 2):
        os.dup2(null, fd)
    for one in servers:
        threading.Thread(target=one.serve_forever).start()


if __name__ == "__main__":
    sys.exit(main())
