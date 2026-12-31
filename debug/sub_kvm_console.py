#!/usr/bin/env python3
"""sub_kvm_console - the serial console of a kvm never waits on a console
that does not read: a client attached to its dtach and reading nothing, the
guest writes 400 KB on its serial port, more than any socket holds, and
goes on; the end of its console is in dtach/<kvm>.tail, which the warning
of an agent that does not start quotes; the client, reading again, is told
what it lost. A console that ends by lines of spaces is quoted too: the server
turned for ever on one.
"""
import os
import socket
import struct
import time
from sublib import *

K = "tisubCo"
SOCK = "/var/lib/cloonix/%s/dtach/%s" % (NET, K)
MARK = "tisub-console-end"


def attach():
    """A client of the dtach of the kvm, MSG_ATTACH of dtach.h."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(SOCK)
    s.send(struct.pack("BB8s", 1, 0, b"\0" * 8))
    return s


def drain(s, wait):
    got = b""
    end = time.time() + wait
    s.setblocking(False)
    while time.time() < end:
        try:
            data = s.recv(1 << 20)
        except BlockingIOError:
            time.sleep(0.1)
            continue
        if not data:
            break
        got += data
    return got


def tail():
    try:
        with open(SOCK + ".tail", "rb") as f:
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def t_blank():
    ssh(K, "printf '  tisub-blank\\n    \\n  ' > /dev/ttyS0")
    end = time.time() + 5
    while ("tisub-blank" not in tail()) and (time.time() < end):
        time.sleep(0.2)
    said = must(cli("why", K), "why")
    if 'tisub-blank"' not in said:
        raise Fail("why does not quote the last line of text of the "
                   "console: %s" % said)
    print("      its last line of text said, lines of spaces behind it")


def sub_kvm_console():
    need_kvm()
    clean(K)
    try:
        kvm(K)
        if not os.path.exists(SOCK + ".tail"):
            raise Fail("no %s.tail: dtach keeps the end of the console there"
                       % SOCK)
        s = attach()
        try:
            time.sleep(0.5)
            t0 = time.time()
            ssh(K, "head -c 409600 /dev/zero | tr '\\\\0' x > /dev/ttyS0; "
                   "echo %s > /dev/ttyS0" % MARK, timeout=180)
            print("      400 KB on the serial port in %.1fs, a console "
                  "attached that reads nothing" % (time.time() - t0))
            end = time.time() + 5
            while (MARK not in tail()) and (time.time() < end):
                time.sleep(0.2)
            if MARK not in tail():
                raise Fail("%s is not at the end of %s.tail: %r"
                           % (MARK, SOCK, tail()[-200:]))
            print("      the end of the console in dtach/%s.tail" % K)
            drain(s, 1)
            ssh(K, "echo tisub-after > /dev/ttyS0")
            got = drain(s, 3)
            i = got.find(b"[dtach: ")
            if i < 0 or b"bytes of the console lost" not in got:
                raise Fail("the console that read nothing is not told what "
                           "it lost: %r" % got[:300])
            print("      told it: %s"
                  % got[i:got.find(b"]", i) + 1].decode("utf-8", "replace"))
        finally:
            s.close()
        t_blank()
        delete(K)
    finally:
        clean(K)


if __name__ == "__main__":
    run("kvm console", sub_kvm_console)
