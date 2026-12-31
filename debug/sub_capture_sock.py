#!/usr/bin/env python3
"""sub_capture_sock - the socket of a capture, <name>_<num>_pcap_sock, that the
main server, webshark and PcapRec subscribe to, read here byte by byte:

  records    ROUNDS bursts of iperf3 between two containers: two subscribers
             get the header then whole records, their lengths and their times
             sound, the same ones from the moment the second came
  slow       a third that does not read costs the two others nothing, and
             gets whole records only
  idle       nobody there any more: the snf takes no cpu under the traffic

    ./sub_capture_sock.py [net] [peer]          defaults: nemo mito
"""
import os
import socket
import struct
import threading
import time
from sublib import *

A, B, L = "tisubYa", "tisubYb", "tisubYl"
ROUNDS = 3


class Reader(threading.Thread):
    """a subscriber: its records checked as they come, the ids of its ip kept"""

    def __init__(self, path, slow=False):
        super().__init__(daemon=True)
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect(path)
        self.bad, self.nb, self.keys = None, 0, []
        self.go = threading.Event()
        if not slow:
            self.go.set()

    def run(self):
        self.go.wait()
        buf, hdr = b"", False
        while True:
            d = self.s.recv(1 << 20)
            if not d:
                break
            buf += d
            off = 0
            if not hdr and len(buf) >= 24:
                if struct.unpack("<IHHiIII", buf[:24]) != (
                        0xa1b2c3d4, 2, 4, 0, 0, 65535, 1):
                    self.bad = "header %s" % buf[:24].hex()
                    return
                hdr, off = True, 24
            while hdr and len(buf) - off >= 16:
                sec, usec, cap, ln = struct.unpack_from("<IIII", buf, off)
                if cap > 1514 or cap != ln or usec > 999999 or \
                        abs(sec - time.time()) > 60:
                    self.bad = "record %d: %d.%06d, %d of %d bytes" % (
                        self.nb, sec, usec, cap, ln)
                    return
                if len(buf) - off < 16 + cap:
                    break
                # time and ip id: the same record at two subscribers
                self.keys.append((sec, usec, buf[off + 34:off + 36],
                                  buf[off + 54:off + 58]))
                off += 16 + cap
                self.nb += 1
            buf = buf[off:]
        if buf:
            self.bad = "%d bytes of a record not whole at its end" % len(buf)


def cpu_ms(pid):
    with open("/proc/%d/stat" % pid) as f:
        w = f.read().rsplit(")", 1)[1].split()
    return (int(w[11]) + int(w[12])) * 1000 // os.sysconf("SC_CLK_TCK")


def blast(secs):
    ssh(A, "iperf3 -c 10.72.0.2 -t %d -b 200M >/dev/null" % secs,
        timeout=secs + 30)


def sub_capture_sock():
    path = "/var/lib/cloonix/%s/snf/%s_0_pcap_sock" % (NET, B)
    clean(A, B)
    try:
        for name, ip in ((A, "10.72.0.1/24"), (B, "10.72.0.2/24")):
            add_cnt(name, "v", rootfs=PERF_ROOTFS)
            must(cli("plug", name, "eth0", L), "plug %s" % name)
            wait_answer(name)
            address(name, 0, ip)
        ssh(B, "iperf3 -s -D")
        must(cli("cnf", B, "eth0", "sniff=on"), "cnf %s sniff=on" % B)
        if not os.path.exists(path):
            print("      (%s is not there: the files of the toy are in its "
                  "container, nothing read)" % path)
            return
        one = Reader(path)
        one.start()
        blast(1)
        two, slow = Reader(path), Reader(path, slow=True)
        two.start()
        slow.start()
        for _ in range(ROUNDS):
            blast(2)
        time.sleep(0.5)
        slow.go.set()
        time.sleep(1)
        for r in (one, two, slow):
            r.s.shutdown(socket.SHUT_RDWR)
        for r, who in ((one, "the first"), (two, "the second"),
                       (slow, "the one that did not read")):
            r.join(20)
            # what a shutdown cuts is no fault
            if r.bad and "not whole at its end" not in r.bad:
                raise Fail("%s: %s" % (who, r.bad))
            if not r.nb:
                raise Fail("%s got no record" % who)
        both = set(two.keys)
        since = one.keys.index(two.keys[0]) if two.keys[0] in one.keys else -1
        lost = len([k for k in one.keys[since:] if k not in both])
        if since < 0 or lost > 200:
            raise Fail("the second has %d records of the %d the first has since "
                       "it came, %d not the same" % (two.nb, one.nb - since,
                                                     lost))
        if slow.nb >= two.nb:
            raise Fail("the one that did not read lost nothing: %d of %d"
                       % (slow.nb, two.nb))
        print("      %d records whole at the first, %d at the second, %d at "
              "the one that did not read" % (one.nb, two.nb, slow.nb))
        pids = captures_of(B).get(B + "_0", [])
        if len(pids) == 1:
            time.sleep(0.3)
            was = cpu_ms(pids[0])
            blast(2)
            used = cpu_ms(pids[0]) - was
            if used > 100:
                raise Fail("%d ms of cpu in 2 s of traffic nobody watches"
                           % used)
            print("      nobody there: %d ms of cpu in 2 s of traffic" % used)
    finally:
        clean(A, B)


if __name__ == "__main__":
    run("the socket of a capture", sub_capture_sock)
