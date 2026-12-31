#!/usr/bin/env python3
"""sub_webshark_lte - webshark on the capture of an lte, with no lte
running: the capture the lte helper writes in its selftest, two cells, the
second of 6 prb (two ues attached, a ping of 1400 bytes cut in rlc pieces,
the voice of the dedicated bearer of qci 1, the ipv6 of its pdn, the
paging of an idle ue, eea2, a handover), served on the capture socket
webshark subscribes to as an lte serves it. Read first
here, record by record, then checked on the websocket of webshark:

  link       the link type 148 sent to the page, which shows its lte bar
  rows       one row per record, each named by its kind and its rnti kind:
             DL-SCH, RAR, PCH, BCCH, UL-SCH, PRACH, PUCCH, S1AP, X2AP,
             X2-U, GTP-U; nothing malformed, no header that does not hold
  fields     lte.kind, lte.verdict, lte.rnti_kind, ltes1.kind, lte.ntx,
             lte.ciphered, lte.dup: as many rows as records of each value
  rrc        the connection requests and setups of the ccch, the paging,
             the system information, the random access responses: as many
             rows as the records hold
  nas        an attach request in each InitialUEMessage that holds one, an
             attach accept in each context setup that holds one, the imsi
             of ue1
  frames     the ip packets put back: each icmp checksum good, none from
             what was lost, none from what was ciphered, the echoes of
             1400 bytes put back from rlc pieces on the air of 6 prb, the
             echoes in gtp-u
  bar        the filters of the buttons No SI, Core, HARQ and Losses keep
             their rows, Signalling every s1 and x2 row
  tree       an attach request in its InitialUEMessage, a random access
             response, an echo put back whole
  voice      the e-rab setups and their activate dedicated bearer request,
             qci 1 and its tft, the accepts, the reconfigurations of the
             dedicated drb, as many rows of lcid 4 as the mac pdus hold,
             the voice of 1200 bytes put back from um pieces
  ipv6       the interface identifier in the attach accepts, the router
             solicitations and advertisements on the air, a ping6 of the
             guest of ue1 to the server, each checksum good
  tdd        none of these cells of fdd with a configuration; the second
             capture of the selftest, a cell of band 40 under the
             configurations 2, 5 and 0: nothing malformed, each sib1 of its
             configuration by lterrc.tdd.sa and ssp, its tree
  endc       the third capture, en-dc: an enb and an en-gnb, the records
             of the gnb nr ones in a capture of link 148, their rows NR
             DL-SCH and so on, nothing malformed; event B1, the secondary
             cell group in a reconfiguration, its failure, the SgNB
             messages of X2AP and the E-RAB modification of S1AP, as many
             rows as records; the echoes put back from the air of the gnb,
             no sdap on its drb

    ./sub_webshark_lte.py [net] [peer]          defaults: nemo mito
"""
import collections
import struct
import time
from sublib import *

SK_DL, SK_UL, SK_PRACH, SK_PUCCH, SK_S1, SK_GTPU = 1, 2, 3, 4, 5, 6
RK_C, RK_RA, RK_P, RK_SI, RK_TC = 0, 1, 2, 3, 4
X2_HO_REQ, X2_FWD, S1_ERAB, S1_ERAB_RESP = 12, 16, 18, 19
# en-dc: X2AP of the secondary node 22 to 26, S1AP of the e-rab 27, 28
X2_SGNB_ADD, X2_SGNB_REL_REQ, S1_ERAB_MOD, S1_ERAB_MOD_CFM = 22, 26, 27, 28
RR_MEAS_NR, RR_SCG_FAIL = 55, 56
CE_UL = {26: 1, 27: 2, 28: 1, 29: 1, 30: 3}
CE_DL = {28: 6, 29: 1, 30: 0}


def capture():
    """The three captures of the selftest, the records of each a dict each,
    and the pcap: the cells of fdd, the cell of tdd, <path>.tdd, the enb
    and the en-gnb of en-dc, <path>.endc."""
    data, tdd, endc = selftest_sky("lte", tails=("", ".tdd", ".endc"))
    return records(data) + records(tdd) + records(endc, (0x4C, 0x4E))


def records(data, magics=(0x4C,)):
    """The records of a capture of the lte, a dict each, and the pcap; those
    of an en-gnb of magic 0x4E."""
    magic, _v1, _v2, _z, _s, _snap, link = struct.unpack("<IHHiIII",
                                                         data[:24])
    if magic != 0xa1b2c3d4 or link != 148:
        raise Fail("the capture is not a pcap of link 148: %x %d"
                   % (magic, link))
    recs, i = [], 24
    while i + 16 <= len(data):
        _s, _us, caplen, _l = struct.unpack("<IIII", data[i:i + 16])
        h = data[i + 16:i + 16 + caplen]
        if len(h) != caplen or caplen < 32 or h[0] not in magics or h[1] != 1:
            raise Fail("record %d of the capture is not whole or not of the "
                       "cloonix lte header" % (len(recs) + 1))
        kind, flags = h[2], h[13]
        pl = h[32:]
        recs.append({"kind": kind, "nr": h[0] == 0x4E, "verdict": h[3],
                     "ntx": h[9],
                     "flags": flags, "cipher": h[19],
                     "extra": struct.unpack(">I", h[24:28])[0],
                     "rk": (flags >> 1) & 7 if kind == SK_DL else None,
                     "s1": pl[0] if kind == SK_S1 and pl else None,
                     "pl": pl})
        i += 16 + caplen
    if i != len(data):
        raise Fail("the capture ends inside a record")
    return recs, data


def proto(r):
    """The protocol column of a record, as the dissector names it."""
    k = r["kind"]
    if k == SK_DL:
        return {RK_RA: "RAR", RK_P: "PCH", RK_SI: "BCCH"}.get(r["rk"],
                                                              "DL-SCH")
    if k == SK_S1:
        return ("X2-U" if r["s1"] == X2_FWD else
                "X2AP" if X2_HO_REQ <= r["s1"] < X2_FWD else "S1AP")
    return {SK_UL: "UL-SCH", SK_PRACH: "PRACH", SK_PUCCH: "PUCCH",
            SK_GTPU: "GTP-U"}[k]


def decoded(r):
    return r["verdict"] == 0 and not (r["kind"] == SK_DL and r["extra"] == 1)


def mac_sdus(pl, ul):
    """The (lcid, bytes) of a mac pdu of DL-SCH or UL-SCH, TS 36.321 6.1.2."""
    p, e, sub = 0, 1, []
    while e and p < len(pl) and len(sub) < 64:
        b = pl[p]
        e, lcid = (b >> 5) & 1, b & 0x1f
        p += 1
        if lcid == 31:
            l = 0 if e else -1
        elif lcid <= 10:
            if not e:
                l = -1
            elif pl[p] & 0x80:
                l = ((pl[p] & 0x7f) << 8) | pl[p + 1]
                p += 2
            else:
                l = pl[p]
                p += 1
        else:
            l = (CE_UL if ul else CE_DL).get(lcid)
            if l is None:
                raise Fail("a mac pdu of lcid %d: %s" % (lcid, pl.hex()))
        sub.append((lcid, l))
    out, tot = [], 0
    for lcid, l in sub:
        if l < 0:
            l = 0 if lcid == 31 else len(pl) - p - tot
        out.append((lcid, pl[p + tot:p + tot + l]))
        tot += l
    return out


def ccch(recs, kind, first):
    """The decoded records of a kind with a ccch sdu of a first byte."""
    return [n for n, r in enumerate(recs, 1)
            if r["kind"] == kind and decoded(r) and
            (kind == SK_UL or r["rk"] in (RK_C, RK_TC)) and
            any(lc == 0 and d[:1] == bytes([first])
                for lc, d in mac_sdus(r["pl"], kind == SK_UL))]


def first_rows(ws, nb):
    """The messages of the first listing, nb rows at least, 60 s at most."""
    msgs, end = [], time.time() + 60
    while time.time() < end and len(rows(msgs)) < nb:
        msgs += ws.read(2)
    return msgs


def has(text, want, num):
    for w in want:
        if not any(w in t for t in text):
            raise Fail("row %d lacks %r:\n%s" % (num, w, "\n".join(text)))


def lcid4(recs, kind):
    """The records of a kind whose mac pdu holds lcid 4, lost ones too:
    their mac is read."""
    return [n for n, r in enumerate(recs, 1)
            if r["kind"] == kind and r["rk"] in (None, RK_C, RK_TC)
            and any(l == 4 for l, _b in mac_sdus(r["pl"], kind == SK_UL))]


def voice(ws, recs):
    """The dedicated bearer of qci 1 in the capture."""
    erab = [n for n, r in enumerate(recs, 1) if r["s1"] == S1_ERAB]
    for expr, want in (
            ("ltes1.kind == %d && nas-eps.nas_msg_esm_type == 0xc5 && "
             "nas-eps.esm.qci == 1 && nas-eps.tft.port_low == 10000 && "
             "nas-eps.tft.port_high == 20000" % S1_ERAB, erab),
            ("ltes1.kind == %d" % S1_ERAB_RESP,
             [n for n, r in enumerate(recs, 1) if r["s1"] == S1_ERAB_RESP]),
            ("mac-lte.dlsch.lcid == 4", lcid4(recs, SK_DL)),
            ("mac-lte.ulsch.lcid == 4", lcid4(recs, SK_UL))):
        n = shown(ws, expr)
        if n != want or not want:
            raise Fail("filter %s: rows %s, wanted %s, one at least"
                       % (expr, n[:20], want[:20]))
    for expr in ("nas-eps.nas_msg_esm_type == 0xc6",
                 "lterrc.reconf.drb2 && lterrc.qci == 1"):
        if not shown(ws, expr):
            raise Fail("no row of %s" % expr)
    big = shown(ws, "udp.port == 12000 && ip.len > 1200 && lte.kind <= 2")
    if len(big) < 2:
        raise Fail("the voice of 1200 bytes put back from um pieces: %s"
                   % big)
    for n in big:
        has(tree_of(ws, n), ("UM, DRB of the dedicated bearer",
                             "SDU put back whole", "User Datagram Protocol"),
            n)
    print("      the dedicated bearer: %d e-rab setups of qci 1 and its tft, "
          "%d rows of lcid 4, %d voice packets put back from um pieces"
          % (len(erab), len(lcid4(recs, SK_DL)) + len(lcid4(recs, SK_UL)),
             len(big)))


def ipv6(ws):
    """The ipv6 of pdn1 in the capture."""
    for expr in ("nas-eps.esm.pdn_ipv6_if_id && nas-eps.esm.pdn_type == 3",
                 "icmpv6.type == 133 && lte.kind == 2",
                 "icmpv6.type == 134 && lte.kind == 1",
                 "icmpv6.type == 128 && ipv6.dst == fd17::2",
                 "icmpv6.type == 129 && ipv6.src == fd17::2"):
        if not shown(ws, expr):
            raise Fail("no row of %s" % expr)
    bad = shown(ws, "icmpv6 && icmpv6.checksum.status != 1")
    if bad:
        raise Fail("icmpv6 of a bad checksum: %s" % bad[:20])
    print("      ipv6: the iid of the attach, rs and ra on the air, a ping6 "
          "to fd17::2 and back, %d rows of icmpv6"
          % len(shown(ws, "icmpv6")))


def tdd(shark, recs, data):
    """The capture of the cell of band 40: each sib1 of its configuration."""
    sib1 = {}
    for n, r in enumerate(recs, 1):
        if r["rk"] == RK_SI and r["pl"][:1] == b"\x01" and len(r["pl"]) >= 16:
            sib1.setdefault(tuple(r["pl"][14:16]), []).append(n)
    if sorted(sib1) != [(0, 7), (2, 7), (5, 7)]:
        raise Fail("the capture of tdd: sib1 of %s, the configurations 0, 2 "
                   "and 5 of ssp 7 wanted" % sorted(sib1))
    w = Webshark(shark, "tdd", data)
    try:
        ws = w.client()
        got = rows(first_rows(ws, len(recs)))
        bad = shown(ws, "_ws.malformed || mac-lte.bad || rlc-lte.bad")
        if len(got) != len(recs) or bad:
            raise Fail("the capture of tdd: %d rows of %d records, malformed "
                       "%s" % (len(got), len(recs), bad[:20]))
        for k, want in sorted(sib1.items()):
            expr = "lterrc.tdd.sa == %d && lterrc.tdd.ssp == %d" % k
            if shown(ws, expr) != want:
                raise Fail("filter %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
            has(tree_of(ws, want[0]), ("TDD sa%d" % k[0],
                                       "subframeAssignment: %d" % k[0],
                                       "specialSubframePatterns: 7"),
                want[0])
        print("      the cell of band 40: %d records, sib1 of the "
              "configurations %s" % (len(recs), ", ".join(
                  str(k[0]) for k in sorted(sib1))))
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def air(shark, recs, data):
    print("      the selftest captured %d records, %d bytes"
          % (len(recs), len(data)))
    w = Webshark(shark, "air", data)
    try:
        ws = w.client()
        msgs = first_rows(ws, len(recs))
        link = [m for m in msgs if m.get("type") == "link"]
        if not link or link[0].get("linktype") != 148:
            raise Fail("no link type 148 for the page: %r" % link)
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != len(recs):
            raise Fail("%d rows listed, %d records written"
                       % (len(got), len(recs)))
        for num, rec in enumerate(recs, 1):
            if got[num][4] != proto(rec):
                raise Fail("row %d: protocol %s, a record of %s: %r"
                           % (num, got[num][4], proto(rec), got[num]))
        bad = shown(ws, "_ws.malformed || mac-lte.bad || rlc-lte.bad")
        if bad:
            raise Fail("malformed rows: %s" % bad[:20])
        print("      link 148, %d rows: %s" % (len(got), dict(
            collections.Counter(proto(r) for r in recs))))

        air = [r for r in recs if r["kind"] in (SK_DL, SK_UL)]
        counts = [("lte.kind == %d" % k, sum(r["kind"] == k for r in recs),
                   True) for k in range(1, 7)]
        counts += [("lte.verdict == %d" % v,
                    sum(r["verdict"] == v for r in recs), v < 2)
                   for v in range(0, 4)]
        counts += [("lte.rnti_kind == %d" % k,
                    sum(r["rk"] == k for r in recs), True) for k in range(5)]
        counts += [("ltes1.kind == %d" % k,
                    sum(r["s1"] == k for r in recs), False)
                   for k in range(1, 20)]
        counts += [("lte.ntx > 1", sum(r["ntx"] > 1 for r in air), True),
                   ("lte.ciphered != 0", sum(r["cipher"] != 0 for r in air),
                    True),
                   ("lte.dup == 1", sum(r["kind"] == SK_DL and
                                        r["rk"] in (RK_C, RK_TC) and
                                        r["extra"] == 1 for r in recs),
                    False)]
        for expr, want, must_have in counts:
            n = len(shown(ws, expr))
            if n != want or (must_have and not want):
                raise Fail("filter %s: %d rows, %d records of it%s"
                           % (expr, n, want,
                              ", and one at least" if must_have else ""))
        print("      %d fields, each as many rows as records: %s"
              % (len(counts), ", ".join("%s %d" % (e, n) for e, n, _m
                                        in counts if "verdict" in e)))

        for expr, want in (
                ("lterrc.type == 16", ccch(recs, SK_UL, 16)),
                ("lterrc.type == 1", ccch(recs, SK_DL, 1)),
                ("lterrc.type == 64",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_P]),
                ("lterrc.si",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_SI]),
                ("mac-lte.rar.rapid",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_RA]),
                ("ltes1.kind == 1 && nas-eps.nas_msg_emm_type == 0x41",
                 [n for n, r in enumerate(recs, 1) if r["s1"] == 1 and
                  r["pl"][16:18] == b"\x07\x41"]),
                ("ltes1.kind == 4 && nas-eps.nas_msg_emm_type == 0x42",
                 [n for n, r in enumerate(recs, 1) if r["s1"] == 4 and
                  len(r["pl"]) > (52 if any(r["pl"][8:12]) else 48)])):
            n = shown(ws, expr)
            if n != want or not want:
                raise Fail("filter %s: rows %s, wanted %s, one at least"
                           % (expr, n[:20], want[:20]))
        if not shown(ws, 'nas-eps.emm.imsi == "001010000000001"'):
            raise Fail("no row of the imsi of ue1")
        print("      the rrc of the ccch, the paging, the system "
              "information, the rars, the attach request and accept")

        echoes = shown(ws, "icmp")
        bad = shown(ws, "icmp && icmp.checksum.status != 1")
        lost = shown(ws, "lte.verdict != 0 && icmp")
        ciph = shown(ws, "pdcp-lte.ciphered && icmp")
        big = shown(ws, "icmp && ip.len > 1400 && lte.kind <= 2")
        gtp = shown(ws, "gtp && icmp")
        print("      ip put back: %d echoes, %d of 1400 bytes on the air, "
              "%d in gtp-u, %d rows ciphered" % (len(echoes), len(big),
                                                 len(gtp),
                                                 len(shown(ws,
                                                     "pdcp-lte.ciphered"))))
        if (not echoes or bad or lost or ciph or len(big) < 2 or not gtp or
                not shown(ws, "pdcp-lte.ciphered")):
            raise Fail("ip put back: echoes %s, bad checksum %s, from "
                       "losses %s, ciphered %s, of 1400 bytes %s, gtp-u %s"
                       % (echoes, bad, lost, ciph, big, gtp))
        for n in big:
            text = tree_of(ws, n)
            has(text, ("SDU put back whole", "Internet Control Message "
                       "Protocol"), n)

        nb = len(recs)
        for expr, want in (
                ("!(lte.rnti_kind == 3)",
                 [n for n, r in enumerate(recs, 1) if r["rk"] != RK_SI]),
                ("lte.kind >= 5",
                 [n for n, r in enumerate(recs, 1) if r["kind"] >= SK_S1]),
                ("lte.ntx > 1",
                 [n for n, r in enumerate(recs, 1)
                  if r["kind"] in (SK_DL, SK_UL) and r["ntx"] > 1]),
                ("lte.verdict != 0",
                 [n for n, r in enumerate(recs, 1) if r["verdict"] != 0])):
            if shown(ws, expr) != want:
                raise Fail("the button of %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
        sig = set(shown(ws, "lterrc || nas-eps || ltes1"))
        s1 = set(n for n, r in enumerate(recs, 1) if r["kind"] == SK_S1)
        if not s1 <= sig or len(sig) <= len(s1) or len(sig) >= nb:
            raise Fail("the button Signalling: %d rows, %d s1 and x2 rows "
                       "not all in them" % (len(sig), len(s1)))
        print("      the filters of the lte bar keep their rows")

        voice(ws, recs)
        ipv6(ws)

        n = next(n for n, r in enumerate(recs, 1) if r["s1"] == 1 and
                 r["pl"][16:18] == b"\x07\x41")
        has(tree_of(ws, n), ("Message: InitialUEMessage (1)",
                             "Attach request (0x41), PDN connectivity "
                             "request", "IMSI: 0010100000000", "APN: "),
            n)
        n = next(n for n, r in enumerate(recs, 1) if r["rk"] == RK_RA)
        has(tree_of(ws, n), ("RAPID: %d" % (recs[n - 1]["pl"][0] & 0x3f),
                             "Temporary C-RNTI: 0x", "UL Grant"), n)
        print("      the trees of an attach request, a rar, the echoes put "
              "back")
        if shown(ws, "lterrc.tdd.sa"):
            raise Fail("a configuration of tdd in a cell of fdd: %s"
                       % shown(ws, "lterrc.tdd.sa")[:20])
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def endc(shark, recs, data):
    """The capture of en-dc: the rows of the gnb NR, the procedures of the
    secondary node, the echoes put back from its air."""
    nr = [n for n, r in enumerate(recs, 1) if r["nr"]]
    w = Webshark(shark, "endc", data)
    try:
        ws = w.client()
        msgs = first_rows(ws, len(recs))
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != len(recs):
            raise Fail("%d rows listed, %d records written"
                       % (len(got), len(recs)))
        for num, rec in enumerate(recs, 1):
            want = ("NR " if rec["nr"] else "") + proto(rec)
            if rec["kind"] == SK_S1 and X2_SGNB_ADD <= rec["s1"] <= \
                    X2_SGNB_REL_REQ:
                want = "X2AP"
            if got[num][4] != want:
                raise Fail("row %d: protocol %s, a record of %s: %r"
                           % (num, got[num][4], want, got[num]))
        bad = shown(ws, "_ws.malformed || mac-lte.bad || rlc-lte.bad || "
                        "mac-nr.bad || rlc-nr.bad")
        if bad:
            raise Fail("malformed rows: %s" % bad[:20])
        if shown(ws, "nr") != nr or not nr:
            raise Fail("filter nr: rows %s, wanted the %d records of gnb1"
                       % (shown(ws, "nr")[:20], len(nr)))
        for k in range(X2_SGNB_ADD, S1_ERAB_MOD_CFM + 1):
            want = [n for n, r in enumerate(recs, 1) if r["s1"] == k]
            if shown(ws, "ltes1.kind == %d" % k) != want or not want:
                raise Fail("filter ltes1.kind == %d: rows %s, wanted %s, one "
                           "at least" % (k, shown(ws, "ltes1.kind == %d"
                                                 % k)[:20], want[:20]))
        for expr in ("lterrc.type == %d && lterrc.gnb == 1" % RR_MEAS_NR,
                     "lterrc.type == %d && lterrc.scg_failure == 1"
                     % RR_SCG_FAIL,
                     "lterrc.reconf.scg == 1 && lterrc.gnb == 1 && "
                     "lterrc.preamble >= 52",
                     "lterrc.reconf.b1 == 1 && lterrc.b1_threshold == -110",
                     'ltes1.peer == "gnb1" && ltes1.skgnb',
                     'ltes1.down_at == "gnb1"',
                     'ltes1.down_at == "the enb itself"',
                     "nr.kind == 3 && nr.preamble >= 52"):
            if not shown(ws, expr):
                raise Fail("no row of %s" % expr)
        echoes = shown(ws, "icmp && nr.kind <= 2 && nr.verdict == 0")
        bad = shown(ws, "icmp && icmp.checksum.status != 1")
        sdap = shown(ws, "pdcp-nr.sdap.qfi")
        if not echoes or bad or sdap:
            raise Fail("echoes on the air of gnb1 %s, bad checksum %s, an "
                       "sdap header %s" % (echoes[:20], bad[:20], sdap[:20]))
        n = shown(ws, "lterrc.reconf.scg == 1")[0]
        has(tree_of(ws, n), ("nr-SecondaryCellGroupConfig: True",
                             "gNB: 1", "SCG counter"), n)
        n = next(n for n, r in enumerate(recs, 1) if r["s1"] == X2_SGNB_ADD)
        has(tree_of(ws, n), ("SgNBAdditionRequest", "Peer cell: gnb1",
                             "S-KgNB"), n)
        print("      en-dc: %d records, %d of gnb1 as NR rows, the SgNB "
              "messages and the e-rab modification, %d echoes on the air of "
              "gnb1, no sdap" % (len(recs), len(nr), len(echoes)))
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def sub_webshark_lte():
    shark = webshark_bin()
    recs, data, trecs, tdata, erecs, edata = capture()
    steps(("air", lambda: air(shark, recs, data)),
          ("tdd", lambda: tdd(shark, trecs, tdata)),
          ("endc", lambda: endc(shark, erecs, edata)))


if __name__ == "__main__":
    run("webshark lte", sub_webshark_lte)
