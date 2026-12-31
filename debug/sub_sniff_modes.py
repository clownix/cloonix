#!/usr/bin/env python3
"""sub_sniff_modes - the three sniff outputs testitall does not read: --line
gives one hex body per packet that decodes to caplen bytes and carries the
pinged address, --dump gives the pcap header line and a hex dump per packet,
--count prints a rate line per second, --pcap the bytes of a capture file.
"""
import os
import struct
import subprocess
import threading
import time
from sublib import *

A, B, L = "tisubSa", "tisubSb", "tisubSl"


class Raw:
    def __init__(self, mode, filt):
        show("cloonix cli %s sniff %s eth0 %s %s" % (NET, B, mode, filt))
        cmd = CLOONIX + ["cli", NET, "sniff", B, "eth0", mode] + filt.split()
        self.p = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True)
        self.lines = []
        self.live = threading.Event()
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        for line in self.p.stdout:
            if line.startswith("# waiting"):
                self.live.set()
            self.lines.append(line.rstrip("\n"))
        self.live.set()

    def start(self):
        self.live.wait(15)
        if self.p.poll() is not None:
            raise Fail("sniff did not stay: %s" % self.p.stderr.read())
        time.sleep(1)
        return self

    def stop(self):
        time.sleep(1.5)
        self.p.terminate()
        self.p.wait(5)
        return self.lines


def t_pcap(where, link, some):
    """--pcap of an interface into a file: its header, whole records, some()
    of them holding what is looked for; what is said is on stderr"""
    path = "/tmp/tisub_sniff_%d.pcap" % os.getpid()
    show("cloonix cli %s sniff %s --pcap > %s" % (NET, " ".join(where), path))
    with open(path, "wb") as out:
        p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff"] + where +
                             ["--pcap"], stdout=out, stderr=subprocess.PIPE,
                             text=True)
        for line in p.stderr:
            if line.startswith("# waiting"):
                break
        some()
        time.sleep(1.5)
        p.terminate()
        p.wait(5)
    data = open(path, "rb").read()
    os.unlink(path)
    if len(data) < 24 or struct.unpack("<I", data[:4])[0] != 0xa1b2c3d4 or \
            struct.unpack("<I", data[20:24])[0] != link:
        raise Fail("--pcap: not the header of a capture of link type %d: %s"
                   % (link, data[:24].hex()))
    recs, off = [], 24
    while off < len(data):
        _, _, cap, wire = struct.unpack_from("<4I", data, off)
        if cap > wire or off + 16 + cap > len(data):
            raise Fail("--pcap: a record of %d/%d bytes at %d of %d"
                       % (cap, wire, off, len(data)))
        recs.append(data[off + 16:off + 16 + cap])
        off += 16 + cap
    return recs


def t_pcap_end():
    """--pcap with no filter of a capture that is stopped: what it had is in
    the file, it says that it ended. On a bundle its bytes come from the snf
    itself, no more by the server."""
    path = "/tmp/tisub_sniff_%d.pcap" % os.getpid()
    with open(path, "wb") as out:
        p = subprocess.Popen(CLOONIX + ["cli", NET, "sniff", B, "--pcap"],
                             stdout=out, stderr=subprocess.PIPE, text=True)
        first = p.stderr.readline()
        if not first.startswith("# waiting"):
            raise Fail("sniff %s --pcap, its eth0 sniffed: %r" % (B, first))
        ping(A, "10.22.0.2", 3)
        time.sleep(0.5)
        must(cli("cnf", B, "eth0", "sniff=off"), "sniff=off")
        said, rc = p.communicate(timeout=20)[1], p.returncode
    data = open(path, "rb").read()
    os.unlink(path)
    want = "the cloonix server ended" if TOY else "the capture ended"
    if rc != 1 or want not in said:
        raise Fail("--pcap of a capture stopped: exit %s, %r, exit 1 and '%s' "
                   "wanted" % (rc, said, want))
    if data.count(bytes([10, 22, 0, 2])) < 6:
        raise Fail("--pcap: 3 pings then sniff=off, %d bytes in the file"
                   % len(data))


def sub_sniff_modes():
    clean(A, B)
    try:
        add_cnt(A, "s")
        add_cnt(B, "s")
        must(cli("plug", A, "eth0", L), "plug")
        must(cli("plug", B, "eth0", L), "plug")
        wait_answer(A)
        wait_answer(B)
        address(A, 0, "10.22.0.1/24")
        address(B, 0, "10.22.0.2/24")
        ping(A, "10.22.0.2")

        s = Raw("--line", "icmp").start()
        ping(A, "10.22.0.2", 3)
        lines = [l for l in s.stop() if l.startswith("pkt ")]
        if len(lines) < 4:
            raise Fail("--line printed %d pkt lines" % len(lines))
        for l in lines:
            f = l.split()
            caplen = int(f[3].split("/")[0])
            body = bytes.fromhex(f[4])
            if len(body) != caplen:
                raise Fail("--line: %d hex bytes for caplen %d" % (len(body),
                                                                 caplen))
            if bytes([10, 22, 0, 2]) not in body:
                raise Fail("--line: no 10.22.0.2 in an icmp packet")

        s = Raw("--dump", "icmp").start()
        ping(A, "10.22.0.2", 3)
        lines = s.stop()
        if not any(l.startswith("# pcap file header, link type") for l in lines):
            raise Fail("--dump printed no pcap header line")
        heads = [l for l in lines if l.startswith("No. ")]
        hexs = [l for l in lines if l.startswith("0000   ")]
        if len(heads) < 4 or len(hexs) < 4:
            raise Fail("--dump printed %d headings and %d hex lines"
                       % (len(heads), len(hexs)))

        s = Raw("--count", "").start()
        ping(A, "10.22.0.2", 5)
        lines = [l for l in s.stop() if "pkt/s" in l]
        if not lines:
            raise Fail("--count printed no rate line")
        if not any(int(l.split()[0]) > 0 for l in lines):
            raise Fail("--count never saw a packet: %s" % lines[:3])

        recs = t_pcap([B, "eth0", "icmp"], 1, lambda: ping(A, "10.22.0.2", 3))
        if len(recs) != 6 or not all(bytes([10, 22, 0, 2]) in x for x in recs):
            raise Fail("--pcap: %d records of 3 pings, 6 wanted, 10.22.0.2 in "
                       "each" % len(recs))
        recs = t_pcap([B, "eth0"], 1, lambda: ping(A, "10.22.0.2", 3))
        recs = [x for x in recs if x[12:14] == b"\x08\0" and x[23] == 1]
        if len(recs) != 6:
            raise Fail("--pcap with no filter: %d icmp of 3 pings, 6 wanted"
                       % len(recs))
        t_pcap_end()
        delete(A)
        delete(B)
    finally:
        clean(A, B)


if __name__ == "__main__":
    run("sniff --line --dump --count --pcap", sub_sniff_modes)
