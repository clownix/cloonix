#!/usr/bin/env python3
"""sub_webshark_bt - webshark on the capture of a Bluetooth air, with no bt
running: the capture the air writes in its selftest, every pdu its
controllers sent (advertising, scanning, a connection, its control pdus,
the L2CAP and ATT of its data), served on the capture socket webshark
subscribes to as a bt serves it. Read first here, record
by record, then checked on the websocket of webshark:

  link       the link type 256 sent to the page
  rows       one row per record, LE LL, ATT, SMP or L2CAP as the record
             carries, nothing malformed
  fields     btle.advertising_header.pdu_type of each type, btle.control_
             opcode, btle.data_header.llid, btatt.opcode, the flag
             decrypted of the pdus of the encrypted link, btle.crc: as many
             rows as records of each here, some decrypted
  tree       a CONNECT_IND, its link layer data, and an LL control pdu, by
             their labels

    ./sub_webshark_bt.py [net] [peer]          defaults: nemo mito
"""
import collections
import struct
from sublib import *

ADV_AA = 0x8E89BED6
ADV = {0: "ADV_IND", 1: "ADV_DIRECT_IND", 2: "ADV_NONCONN_IND",
       3: "SCAN_REQ", 4: "SCAN_RSP", 5: "CONNECT_IND", 6: "ADV_SCAN_IND"}
PROTO = {4: "ATT", 5: "L2CAP", 6: "SMP"}


def capture():
    """The records of the air of the selftest, each (adv type or None,
    llid, cid, protocol, decrypted), and the pcap."""
    data, = selftest_sky("bt-air")
    magic, _v1, _v2, _z, _s, _snap, link = struct.unpack("<IHHiIII",
                                                         data[:24])
    if magic != 0xa1b2c3d4 or link != 256:
        raise Fail("the capture is not a pcap of link 256: %x %d"
                   % (magic, link))
    recs, i = [], 24
    while i + 16 <= len(data):
        _s, _us, caplen, _l = struct.unpack("<IIII", data[i:i + 16])
        r = data[i + 16:i + 16 + caplen]
        if len(r) != caplen or caplen < 19 or caplen != 19 + r[15]:
            raise Fail("record %d of the capture is not whole"
                       % (len(recs) + 1))
        aa = struct.unpack("<I", r[10:14])[0]
        pdu = r[16:16 + r[15]]
        adv = llid = cid = None
        proto = "LE LL"
        if aa == ADV_AA:
            adv = r[14] & 0x0F
        else:
            llid = r[14] & 3
            if llid == 2 and len(pdu) >= 5:
                cid = struct.unpack("<H", pdu[2:4])[0]
                proto = PROTO.get(cid, proto)
        dec = (struct.unpack("<H", r[8:10])[0] >> 3) & 1
        recs.append((adv, llid, cid, proto, dec))
        i += 16 + caplen
    if i != len(data):
        raise Fail("the capture ends inside a record")
    return recs, data


def sub_webshark_bt():
    shark = webshark_bin()
    recs, data = capture()
    print("      the selftest captured %d records, %d bytes"
          % (len(recs), len(data)))
    w = Webshark(shark, "bt", data)
    try:
        ws = w.client()
        msgs = ws.read(6)
        link = [m for m in msgs if m.get("type") == "link"]
        if not link or link[0].get("linktype") != 256:
            raise Fail("no link type 256 for the page: %r" % link)
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != len(recs):
            raise Fail("%d rows listed, %d records written"
                       % (len(got), len(recs)))
        for num, rec in enumerate(recs, 1):
            if got[num][4] != rec[3]:
                raise Fail("row %d: protocol %s, a record of %s: %r"
                           % (num, got[num][4], rec[3], got[num]))
        if shown(ws, "_ws.malformed"):
            raise Fail("malformed rows: %s" % shown(ws, "_ws.malformed"))
        print("      link 256, %d rows: %s" % (len(got), dict(
            collections.Counter(r[3] for r in recs))))

        counts = [("btle.advertising_header.pdu_type == %d" % t,
                   sum(r[0] == t for r in recs))
                  for t in sorted(set(r[0] for r in recs if r[0] is not None))]
        counts += [("btle.data_header.llid == %d" % l,
                    sum(r[1] == l for r in recs)) for l in (1, 2, 3)]
        counts += [("btle.control_opcode", sum(r[1] == 3 for r in recs)),
                   ("btatt.opcode", sum(r[3] == "ATT" for r in recs)),
                   ("btle_rf.flags.decrypted == 1", sum(r[4] for r in recs)),
                   ("btle.crc", len(recs))]
        if not sum(r[4] for r in recs):
            raise Fail("no pdu of the encrypted link marked decrypted")
        for expr, want in counts:
            have = len(shown(ws, expr))
            if have != want:
                raise Fail("filter %s: %d rows, %d records of it"
                           % (expr, have, want))
        print("      %d fields, each as many rows as records: %s"
              % (len(counts), ", ".join("%s %d" % c for c in counts[:3])))

        conn = next((n for n, r in enumerate(recs, 1) if r[0] == 5), None)
        ctrl = next((n for n, r in enumerate(recs, 1) if r[1] == 3), None)
        if not conn or not ctrl:
            raise Fail("the selftest captured no CONNECT_IND or no control "
                       "pdu")
        for num, want in ((conn, ("CONNECT_IND", "Link Layer Data",
                                  "CRC Init", "Initiator Address")),
                          (ctrl, ("Control Opcode", "Data header"))):
            text = tree_of(ws, num)
            for label in want:
                if not any(label in t for t in text):
                    raise Fail("row %d lacks %r:\n%s" % (num, label,
                                                         "\n".join(text)))
        print("      the trees of the CONNECT_IND %d and of the control pdu %d"
              % (conn, ctrl))
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


if __name__ == "__main__":
    run("webshark bt", sub_webshark_bt)
