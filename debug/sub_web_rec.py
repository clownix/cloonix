#!/usr/bin/env python3
"""sub_web_rec - the record panel of the web gui, /rec: eth0 of tisubZa
recorded into pcap/tisub of the share directory while it pings tisubZb,
the count of its packets sent back as they come, stopped; the file got by
/files/get, a pcap of as many records as counted, the echoes in it. A
second start while one runs, a directory going up, no interface, an
interface named with a slash, a message neither start nor stop: each an
error message and a KERR of the gui server; sniff=off of the port recorded, a
409 that names PcapRec; the record goes on after them. The peer has a tisubZa
too: both record its 8 eths in that same directory at the same instant, 5
times: no file is given to both nets.
"""
import base64
import os
import struct
import time
from sublib import *

A, B, L = "tisubZa", "tisubZb", "tisubZl"
DIR = "pcap/tisub"
SHARE = "/usr/share/cloonix"


def message(ws, kind, secs, msgs):
    """The first message of kind within secs, all the messages read kept in
    msgs."""
    end = time.time() + secs
    while time.time() < end:
        for m in ws.read(1):
            msgs.append(m)
            if m.get("type") == kind:
                return m
        if ws.closed:
            break
    raise Fail("/rec: no %s message in %d s, read: %s"
               % (kind, secs, msgs[-5:]))


def start(ws, dir_, ifaces):
    ws.send({"cmd": "start", "dir": dir_, "ifaces": ifaces})


def refusals(ws, msgs):
    """Each refused with its error and a KERR, the record running on."""
    cases = ((lambda: start(ws, DIR, [{"name": A, "num": 0}]),
              "record already running"),
             (lambda: ws.send({"cmd": "bogus"}), "neither start nor stop"))
    for send, words in cases:
        mark = ti.syslog_mark()
        send()
        m = message(ws, "error", 10, msgs)
        if m.get("msg") != words:
            raise Fail("/rec: the error %r, %r wanted" % (m, words))
        kerr(mark, "/rec %s" % words, "rec refused: " + words,
             ("cloonix-gui-server",), timeout=5)


def refusals_idle(w):
    """Refusals of a start with no record running, each on its own /rec."""
    cases = (("%s/../x" % DIR, [{"name": A, "num": 0}], "bad directory"),
             (DIR, [], "no sniffable interfaces"),
             (DIR, [{"name": "a/b", "num": 0}], "no sniffable interfaces"))
    for dir_, ifaces, words in cases:
        mark = ti.syslog_mark()
        ws = w.ws("/rec")
        try:
            start(ws, dir_, ifaces)
            m = message(ws, "error", 10, [])
        finally:
            ws.close()
        if m.get("msg") != words:
            raise Fail("/rec start of %s in %s: the error %r, %r wanted"
                       % (ifaces, dir_, m, words))
        kerr(mark, "/rec %s" % words, "rec refused: " + words,
             ("cloonix-gui-server",), timeout=5)
    print("      a directory going up, no interface, a name with a slash: "
          "each refused with its error and a KERR")


def pcap_records(data):
    """The number of records of a pcap, and of icmp echoes among them."""
    if len(data) < 24 or struct.unpack("<I", data[:4])[0] not in (
            0xa1b2c3d4, 0xa1b23c4d):
        raise Fail("the recorded file is not a pcap: %r" % data[:24])
    off, nb, icmp = 24, 0, 0
    while off + 16 <= len(data):
        incl = struct.unpack("<I", data[off + 8:off + 12])[0]
        frame = data[off + 16:off + 16 + incl]
        if len(frame) < incl:
            raise Fail("the recorded pcap is cut in its record %d" % nb)
        nb += 1
        if len(frame) > 34 and frame[12:14] == b"\x08\x00" and \
                frame[23] == 1:
            icmp += 1
        off += 16 + incl
    return nb, icmp


def two_nets(w):
    """the files that two nets that record at once say theirs, one each"""
    if TOY:
        print("      (a toy has a share directory of its own, not checked)")
        return
    m, both = Web(), []
    m.port, m.passwd = [cfg_value(PEER, "cloonix_" + k)
                        for k in ("web", "passwd")]
    m.host = "127.0.0.1:%s" % m.port
    m.auth = base64.b64encode(("%s:%s" % (PEER, m.passwd)).encode()).decode()
    mine = [{"name": A, "num": k} for k in range(8)]
    clean(A)
    try:
        for net in (NET, PEER):
            add_cnt(A, "s" * 8, net=net)
        for _ in range(5):
            pair = [x.ws("/rec", quiet=True) for x in (w, m)]
            try:
                for ws in pair:
                    start(ws, DIR, mine)
                said = [[i["file"] for i in message(ws, "started", 20, [])
                         ["ifaces"]] for ws in pair]
                both += [f for f in said[0] if f in said[1]]
                for ws in pair:
                    ws.send({"cmd": "stop"})
                    message(ws, "stopped", 20, [])
            finally:
                for ws in pair:
                    ws.close()
        if both:
            raise Fail("two nets recorded in the same file: %s" % both)
    finally:
        clean(A)
        cli("del", A, net=PEER)
        sudo("find", os.path.join(SHARE, DIR), "-name", A + "_eth*.pcap",
             "-delete")
    print("      two nets that record %s at once, 5 times 8 eths: no file is "
          "of both" % A)


def sub_web_rec():
    w = Web()
    origin = "https://" + w.host
    got = None
    try:
        add_cnt(A)
        add_cnt(B)
        for n in (A, B):
            wait_answer(n)
            must(cli("plug", n, "eth0", L), "plug %s" % n)
        address(A, 0, "10.71.0.1/24")
        address(B, 0, "10.71.0.2/24")
        ping(A, "10.71.0.2")
        refusals_idle(w)
        ws = w.ws("/rec")
        msgs = []
        try:
            start(ws, DIR, [{"name": A, "num": 0}])
            m = message(ws, "started", 10, msgs)
            files = [i.get("file") for i in m.get("ifaces", [])]
            if len(files) != 1 or not files[0].startswith("%s_eth0_" % A):
                raise Fail("/rec started: %s, one file of %s eth0 wanted"
                           % (m, A))
            got = files[0]
            # its capture comes up in a few seconds: pings until counted
            end = time.time() + 30
            while not [c for c in msgs if c.get("type") == "count"]:
                if time.time() > end:
                    raise Fail("/rec of %s eth0: no packet counted in 30 s"
                               % A)
                ping(A, "10.71.0.2", 2, check=False)
                msgs += ws.read(1)
            first = max(c["pkts"] for c in msgs if c.get("type") == "count")
            refusals(ws, msgs)
            # sniff=off from the canvas would cut the record: refused, it goes on
            mark = ti.syslog_mark()
            st, body = w.request("POST", "/ctl/snf", json.dumps(
                {"name": A, "num": 0, "on": 0}), origin)
            if st != 409 or "in use by the main record (PcapRec)" not in body:
                raise Fail("/ctl/snf off of the port recorded: %d %s, a 409 "
                           "that names PcapRec wanted" % (st, body))
            kerr(mark, "sniff=off while recording", "in use by the main record",
                 ("cloonix-gui-server",), timeout=5)
            print("      sniff=off of the port recorded: refused, PcapRec named")
            ping(A, "10.71.0.2", 10)
            time.sleep(2)
            ws.send({"cmd": "stop"})
            message(ws, "stopped", 10, msgs)
        finally:
            ws.close()
        counts = [c["pkts"] for c in msgs if c.get("type") == "count"]
        if counts != sorted(counts) or max(counts) - first < 20:
            raise Fail("/rec counted %s, 20 packets more than %d in order "
                       "wanted" % (counts[-10:], first))
        st, data = w.request("GET", "/files/get?dir=%s&name=%s"
                             % (DIR, got), None, origin, raw=True)
        if st != 200:
            raise Fail("/files/get of the record %s: %d" % (got, st))
        nb, icmp = pcap_records(data)
        if nb != max(counts) or icmp < 20:
            raise Fail("the record %s: %d records, %d icmp; %d counted, 20 "
                       "echoes wanted" % (got, nb, icmp, max(counts)))
        print("      %s recorded into %s/%s: %d packets counted as they came, "
              "the pcap of as many, %d icmp" % (A, DIR, got, nb, icmp))
        print("      while recording, a second start and a message neither "
              "start nor stop: each refused with its error and a KERR")
        two_nets(w)
    finally:
        clean(A, B)
        path = os.path.join(SHARE, DIR, got or "")
        if got and not TOY and os.path.exists(path):
            sudo("rm", "-f", path)


if __name__ == "__main__":
    run("web record panel", sub_web_rec)
