#!/usr/bin/env python3
"""sub_webshark_sat - webshark on the capture of a satellite, with no sat
running: the capture the sat helper writes in its selftest, every kind of
transmission of a sky (BBFrames, a vcm carrier, DVB-RCS2 bursts, Slotted
Aloha replicas, scpc, the signalling, the on-board switch and its feeder,
what was lost and why), served on the capture socket webshark subscribes
to as a sat serves it. Read first here, record by record,
then checked on the websocket of webshark:

  link       the link type 147 sent to the page, which shows its sat bar
  rows       one row per record, each named by its kind: SIG, SA,
             DVB-RCS2, DVB-S2, SCPC, nothing malformed
  fields     sat.kind, sat.link, sat.verdict, sat.vcm, sat.obp and
             satsig.type: as many rows as records of each value here
  frames     the frames inside put back whole, from RLE fragments of
             bursts and GSE fragments of BBFrames: each an icmp echo whose
             checksum is good, none from what was lost
  vcm        three frames on a vcm carrier of QPSK-1/4 cut in GSE
             fragments across two BBFrames: three echoes put back
  bar        the filters of the buttons Signalling, No TTP, Data, Losses
  tree       a logon request and a burst, by their labels

    ./sub_webshark_sat.py [net] [peer]          defaults: nemo mito
"""
import collections
import struct
from sublib import *

KINDS = {1: "DVB-S2", 2: "DVB-RCS2", 3: "SA", 4: "SCPC", 5: "SIG"}
CTL_TTP = 3


def capture():
    """The records of the sky of the selftest: (kind, link, verdict, ctl,
    flags) each, and the pcap."""
    data, = selftest_sky("sat")
    magic, _v1, _v2, _z, _s, _snap, link = struct.unpack("<IHHiIII",
                                                         data[:24])
    if magic != 0xa1b2c3d4 or link != 147:
        raise Fail("the capture is not a pcap of link 147: %x %d"
                   % (magic, link))
    recs, i = [], 24
    while i + 16 <= len(data):
        _s, _us, caplen, _l = struct.unpack("<IIII", data[i:i + 16])
        h = data[i + 16:i + 16 + caplen]
        if len(h) != caplen or caplen < 32 or h[0] != 0xC5 or h[1] != 1:
            raise Fail("record %d of the capture is not whole or not of the "
                       "cloonix sat header" % (len(recs) + 1))
        recs.append((h[2], h[3], h[4], h[32] if h[2] == 5 else None, h[31]))
        i += 16 + caplen
    if i != len(data):
        raise Fail("the capture ends inside a record")
    return recs, data


def sub_webshark_sat():
    shark = webshark_bin()
    recs, data = capture()
    print("      the selftest captured %d records, %d bytes"
          % (len(recs), len(data)))
    w = Webshark(shark, "sky", data)
    try:
        ws = w.client()
        msgs = ws.read(6)
        link = [m for m in msgs if m.get("type") == "link"]
        if not link or link[0].get("linktype") != 147:
            raise Fail("no link type 147 for the page: %r" % link)
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != len(recs):
            raise Fail("%d rows listed, %d records written"
                       % (len(got), len(recs)))
        for num, rec in enumerate(recs, 1):
            if got[num][4] != KINDS[rec[0]]:
                raise Fail("row %d: protocol %s, a record of kind %d: %r"
                           % (num, got[num][4], rec[0], got[num]))
        if shown(ws, "_ws.malformed"):
            raise Fail("malformed rows: %s" % shown(ws, "_ws.malformed"))
        print("      link 147, %d rows: %s" % (len(got), dict(
            collections.Counter(KINDS[r[0]] for r in recs))))

        counts = [("sat.kind == %d" % k, sum(r[0] == k for r in recs))
                  for k in range(1, 6)]
        counts += [("sat.link == %d" % k, sum(r[1] == k for r in recs))
                   for k in range(1, 7)]
        counts += [("sat.verdict == %d" % k, sum(r[2] == k for r in recs))
                   for k in range(0, 4)]
        counts += [("sat.vcm", sum(r[4] & 1 for r in recs)),
                   ("sat.obp", sum((r[4] >> 1) & 1 for r in recs)),
                   ("satsig.type == %d" % CTL_TTP,
                    sum(r[3] == CTL_TTP for r in recs))]
        for expr, want in counts:
            n = len(shown(ws, expr))
            if n != want or not want:
                raise Fail("filter %s: %d rows, %d records of it, and one "
                           "at least" % (expr, n, want))
        print("      %d fields, each as many rows as records: %s"
              % (len(counts), ", ".join("%s %d" % (e, n) for e, n in counts
                                        if e.startswith("sat.verdict"))))

        echoes = shown(ws, "icmp")
        bad = shown(ws, "icmp && icmp.checksum.status != 1")
        lost = shown(ws, "sat.verdict != 0 && icmp")
        rle = shown(ws, "rle.ppdu.fragid && icmp")
        gse = shown(ws, "dvb-s2_gse.fragid && icmp")
        print("      frames put back: %d echoes, %d of them from RLE "
              "fragments, %d from GSE fragments" % (len(echoes), len(rle),
                                                    len(gse)))
        if not echoes or bad or lost or not rle or not gse:
            raise Fail("frames put back: echoes %s, bad checksum %s, from "
                       "losses %s, rle %s, gse %s"
                       % (echoes, bad, lost, rle, gse))

        vcm = shown(ws, "sat.vcm")
        inside = sum(tree_of(ws, n).count("Internet Control Message Protocol")
                     for n in vcm)
        if len(vcm) != 2 or inside != 3:
            raise Fail("vcm: %d BBFrames %s carry %d echoes, 2 and 3 wanted"
                       % (len(vcm), vcm, inside))
        print("      vcm: 3 echoes put back from 2 BBFrames of QPSK-1/4")

        for expr, want in (
                ("satsig", [n for n, r in enumerate(recs, 1) if r[0] == 5]),
                ("!(satsig.type == 3)",
                 [n for n, r in enumerate(recs, 1) if r[3] != CTL_TTP]),
                ("sat.kind != 5",
                 [n for n, r in enumerate(recs, 1) if r[0] != 5]),
                ("sat.verdict != 0",
                 [n for n, r in enumerate(recs, 1) if r[2] != 0])):
            if shown(ws, expr) != want:
                raise Fail("the button of %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
        print("      the filters of the sat bar keep their rows")

        text = tree_of(ws, 1)
        for want_label in ("Kind: Signalling (5)", "Type: Logon request (1)",
                           "CRA: 3000"):
            if want_label not in text:
                raise Fail("row 1 lacks %r:\n%s" % (want_label,
                                                    "\n".join(text)))
        burst = rle[0]
        text = tree_of(ws, burst)
        for want_label in ("Kind: DVB-RCS2 burst (2)",
                           "Link: return, terminal to gateway (2)",
                           "Verdict: decoded (0)", "Checksum Status: Good"):
            if want_label not in text:
                raise Fail("row %d lacks %r:\n%s" % (burst, want_label,
                                                     "\n".join(text)))
        print("      the trees of a logon request and of the burst %d"
              % burst)
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


if __name__ == "__main__":
    run("webshark sat", sub_webshark_sat)
