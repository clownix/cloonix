#!/usr/bin/env python3
"""sub_webshark_nr - webshark on the capture of an nr, with no nr running:
the capture the nr helper writes in its selftest, two cells of 30 kHz, the
second of 24 prb, three ues, one of each suci (null, profile a, profile b);
under nea0 a ping of 1400 bytes cut in rlc pieces, the voice of the second
flow of 5qi 1, a ping6, the paging of an idle ue; then ue3 under nea2 and
a handover. Served on the capture socket webshark subscribes to as
an nr serves it. Read first here, record by record, then checked
on the websocket of webshark:

  link       the link type 149 sent to the page, which shows its nr bar
  rows       one row per record, each named by its kind and its rnti kind:
             DL-SCH, RAR, PCH, BCCH, UL-SCH, PRACH, PUCCH, NGAP, XnAP,
             Xn-U, GTP-U; nothing malformed, no header that does not hold
  fields     nr.kind, nr.verdict, nr.mu, nr.rnti_kind, nrng.kind, nr.ntx,
             nr.ciphered, nr.dup: as many rows as records of each value
  rrc        the setup requests and setups of the ccch, the paging, the
             system information, the random access responses: as many rows
             as the records hold
  nas        a registration request in each InitialUEMessage that holds
             one, the suci of each scheme, a registration accept in a
             context setup, the service requests, the nas of ue3 ciphered
  frames     the ip packets put back: each icmp checksum good, none from
             what was lost, none from what was ciphered, the echoes of
             1400 bytes put back from rlc pieces, the echoes in gtp-u
  bar        the filters of the buttons No SI, Core, HARQ and Losses keep
             their rows, Signalling every ng and xn row
  tree       a registration request with its suci, a random access
             response, a pdu session accept with its rules and flows
  flows      the pdu session setups and their accept, 5qi 1 and its
             filter, the reconfigurations of the second drb, as many rows
             of lcid 5 as the mac pdus hold, the voice of 1200 bytes put
             back from um pieces, the qfi in sdap and in gtp-u
  ipv6       the interface identifier in the accepts, the router
             solicitations and advertisements on the air, a ping6 of the
             guest of ue1 to the server, each checksum good
  tdd        none of these cells of fdd with a pattern; the second capture
             of the selftest, a cell on n78 under DDDSU, DDDDDDDSUU and
             DSUUU: nothing malformed, each sib1 of its pattern by the
             fields nrrrc.tdd.*, its tree with its D, S and U
  beams      none of these cells of one beam with nr.beam; the capture of
             a cell of 8 ssb beams crossed by ue1: nr.beam on each record
             of a beam, as many rows of each beam as records, two beams at
             least, the beam reports of the pucch by nr.pucch == 4
  inactive   the capture of ue1 suspended and resumed, 3 times: the releases
             of suspend with their I-RNTI, the RRCResumeRequest of the ccch
             with its cause, mo-Data then mt-Access, the RRCResume, the
             RRCResumeComplete, the paging of the cell by I-RNTI, no 5G-TMSI

    ./sub_webshark_nr.py [net] [peer]          defaults: nemo mito
"""
import collections
import struct
from sublib import *
from sub_webshark_lte import first_rows, has

SK_DL, SK_UL, SK_PRACH, SK_PUCCH, SK_NG, SK_GTPU = 1, 2, 3, 4, 5, 6
RK_C, RK_RA, RK_P, RK_SI, RK_TC = 0, 1, 2, 3, 4
NG_INITIAL, NG_CTX = 1, 4
XN_HO_REQ, XN_FWD, NG_PDU, NG_PDU_RESP = 12, 16, 20, 21
# the ces of no length field, TS 38.321 6.1.3
CE_UL = {58: 2, 57: 2, 61: 1, 59: 1}
CE_DL = {62: 6, 61: 1, 60: 0}


TAILS = ("", ".tdd", ".beams", ".inactive")


def capture():
    """The captures of the selftest, each (its records a dict each, its
    pcap): the cells of fdd, then <path>.tdd, <path>.beams and
    <path>.inactive."""
    return [records(d) for d in selftest_sky("lte", "nr", tails=TAILS)]


def records(data):
    """The records of a capture of the nr, a dict each, and the pcap."""
    magic, _v1, _v2, _z, _s, _snap, link = struct.unpack("<IHHiIII",
                                                         data[:24])
    if magic != 0xa1b2c3d4 or link != 149:
        raise Fail("the capture is not a pcap of link 149: %x %d"
                   % (magic, link))
    recs, i = [], 24
    while i + 16 <= len(data):
        _s, _us, caplen, _l = struct.unpack("<IIII", data[i:i + 16])
        h = data[i + 16:i + 16 + caplen]
        if len(h) != caplen or caplen < 32 or h[0] != 0x4E or h[1] != 1:
            raise Fail("record %d of the capture is not whole or not of the "
                       "cloonix nr header" % (len(recs) + 1))
        kind, flags = h[2], h[13]
        pl = h[32:]
        recs.append({"kind": kind, "verdict": h[3] & 0x0f,
                     "mu": (h[3] >> 4) & 7, "ntx": h[9], "flags": flags,
                     "cipher": h[19],
                     "extra": struct.unpack(">I", h[24:28])[0],
                     "rk": (flags >> 1) & 7 if kind == SK_DL else None,
                     "ng": pl[0] if kind == SK_NG and pl else None,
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
    if k == SK_NG:
        return ("Xn-U" if r["ng"] == XN_FWD else
                "XnAP" if XN_HO_REQ <= r["ng"] < XN_FWD else "NGAP")
    return {SK_UL: "UL-SCH", SK_PRACH: "PRACH", SK_PUCCH: "PUCCH",
            SK_GTPU: "GTP-U"}[k]


def decoded(r):
    return r["verdict"] == 0 and not (r["kind"] == SK_DL and r["extra"] == 1)


def mac_sdus(pl, ul):
    """The (lcid, bytes) of a mac pdu of DL-SCH or UL-SCH, TS 38.321 6.1.2:
    R/F/LCID, an L of 8 or 16 bits for the sdus and the long bsrs, up to the
    padding of lcid 63."""
    p, out = 0, []
    while p < len(pl) and len(out) < 64:
        b = pl[p]
        lcid = b & 0x3f
        if lcid == 63:
            break
        if lcid <= 32 or (ul and lcid in (60, 62)):
            if b & 0x40:
                l = (pl[p + 1] << 8) | pl[p + 2]
                p += 3
            else:
                l = pl[p + 1]
                p += 2
        else:
            l = (CE_UL if ul else CE_DL).get(lcid)
            if l is None:
                raise Fail("a mac pdu of lcid %d: %s" % (lcid, pl.hex()))
            p += 1
        out.append((lcid, pl[p:p + l]))
        p += l
    return out


def ccch(recs, kind, first):
    """The decoded records of a kind with a ccch sdu of a first byte."""
    return [n for n, r in enumerate(recs, 1)
            if r["kind"] == kind and decoded(r) and
            (kind == SK_UL or r["rk"] in (RK_C, RK_TC)) and
            any(lc == 0 and d[:1] == bytes([first])
                for lc, d in mac_sdus(r["pl"], kind == SK_UL))]


def lcid5(recs, kind):
    """The records of a kind whose mac pdu holds lcid 5, the drb of the
    second flow, lost ones too: their mac is read."""
    return [n for n, r in enumerate(recs, 1)
            if r["kind"] == kind and r["rk"] in (None, RK_C, RK_TC)
            and any(l == 5 for l, _b in mac_sdus(r["pl"], kind == SK_UL))]


def ng_plain(recs, ng, at, nas):
    """The ng records of a kind whose nas, of a security header at 16, holds
    plain at <at> the bytes <nas>: what nea0 leaves readable."""
    return [n for n, r in enumerate(recs, 1)
            if r["ng"] == ng and r["pl"][at:at + len(nas)] == nas]


def flows(ws, recs):
    """The pdu sessions and the second flow of 5qi 1 in the capture."""
    accept = ng_plain(recs, NG_PDU, 23, b"\x7e\x00\x68")
    for expr, want in (
            ("nrng.kind == %d && nas-5gs.sm.message_type == 0xc2 && "
             "nas-5gs.sm.5qi == 1 && nas-5gs.sm.port_low == 10000 && "
             "nas-5gs.sm.port_high == 20000" % NG_PDU, accept),
            ("nrng.kind == %d" % NG_PDU_RESP,
             [n for n, r in enumerate(recs, 1) if r["ng"] == NG_PDU_RESP]),
            ("mac-nr.dlsch.lcid == 5", lcid5(recs, SK_DL)),
            ("mac-nr.ulsch.lcid == 5", lcid5(recs, SK_UL))):
        n = shown(ws, expr)
        if n != want or not want:
            raise Fail("filter %s: rows %s, wanted %s, one at least"
                       % (expr, n[:20], want[:20]))
    for expr in ("nrrrc.reconf.drb2 && nrrrc.5qi == 1",
                 "pdcp-nr.sdap.qfi == 2 && udp.port == 12000",
                 "gtp.ext_hdr.pdu_ses_cont.qos_flow_id == 2 && "
                 "udp.port == 12000",
                 "gtp.ext_hdr.pdu_ses_cont.qos_flow_id == 1 && icmp"):
        if not shown(ws, expr):
            raise Fail("no row of %s" % expr)
    big = shown(ws, "udp.port == 12000 && ip.len > 1200 && nr.kind <= 2")
    pieces = []
    for n in big:
        text = tree_of(ws, n)
        has(text, ("UM, DRB2 of the second flow", "User Datagram Protocol"),
            n)
        if any("SDU put back whole" in t for t in text):
            pieces.append(n)
    if len(big) < 4 or not pieces:
        raise Fail("the voice of 1200 bytes on the air %s, put back from um "
                   "pieces %s" % (big, pieces))
    n = accept[0]
    has(tree_of(ws, n), ("PDU session establishment accept",
                         "QoS rule 2", "Low port: 10000", "High port: 20000",
                         "QoS flow description, QFI 2", "5QI: 1",
                         "DNN: internet", "SST: 1"), n)
    print("      the flows: %d pdu session accepts of 5qi 1 and its filter, "
          "%d rows of lcid 5, %d voice packets put back from um pieces"
          % (len(accept), len(lcid5(recs, SK_DL)) + len(lcid5(recs, SK_UL)),
             len(pieces)))


def ipv6(ws):
    """The ipv6 of dn1 in the capture."""
    for expr in ("nas-5gs.sm.pdu_addr_inf_ipv6 && "
                 "nas-5gs.sm.pdu_session_type == 3",
                 "icmpv6.type == 133 && nr.kind == 2",
                 "icmpv6.type == 134 && nr.kind == 1",
                 "icmpv6.type == 128 && ipv6.dst == fd17::2",
                 "icmpv6.type == 129 && ipv6.src == fd17::2"):
        if not shown(ws, expr):
            raise Fail("no row of %s" % expr)
    bad = shown(ws, "icmpv6 && icmpv6.checksum.status != 1")
    if bad:
        raise Fail("icmpv6 of a bad checksum: %s" % bad[:20])
    print("      ipv6: the iid of the accept, rs and ra on the air, a ping6 "
          "to fd17::2 and back, %d rows of icmpv6"
          % len(shown(ws, "icmpv6")))


def nas(ws, recs):
    """The registrations, the sucis, the service requests, the ciphered."""
    reg = ng_plain(recs, NG_INITIAL, 16, b"\x7e\x00\x41")
    serv = ng_plain(recs, NG_INITIAL, 23, b"\x7e\x00\x4c")
    for expr, want in (
            ("nrng.kind == %d && nas-5gs.mm.message_type == 0x41"
             % NG_INITIAL, reg),
            ("nrng.kind == %d && nas-5gs.mm.message_type == 0x4c"
             % NG_INITIAL, serv)):
        n = shown(ws, expr)
        if n != want or not want:
            raise Fail("filter %s: rows %s, wanted %s, one at least"
                       % (expr, n[:20], want[:20]))
    for scheme in (0, 1, 2):
        if not set(shown(ws, "nas-5gs.mm.suci.scheme_id == %d" % scheme)) & \
                set(reg):
            raise Fail("no registration request of a suci of scheme %d"
                       % scheme)
    acc = shown(ws, "nas-5gs.mm.message_type == 0x42")
    ctx = set(n for n, r in enumerate(recs, 1) if r["ng"] == NG_CTX)
    if not acc or not set(acc) & ctx:
        raise Fail("no registration accept in a context setup: %s" % acc)
    if not shown(ws, 'nas-5gs.mm.suci.msin == "0000000002"'):
        raise Fail("no msin of ue2 in its suci of the null scheme")
    ciph = shown(ws, "nas-5gs.ciphered_msg")
    if not ciph or not all(recs[n - 1]["kind"] in (SK_NG, SK_DL, SK_UL)
                           for n in ciph):
        raise Fail("the nas of ue3 under nea2: rows %s" % ciph[:20])
    print("      the nas: %d registration requests, a suci of each scheme, "
          "%d accepts, %d service requests, %d rows of nas ciphered"
          % (len(reg), len(acc), len(serv), len(ciph)))


def opened(shark, tag, recs, data):
    """A webshark on a capture: as many rows as records, none malformed."""
    w = Webshark(shark, tag, data)
    ws = w.client()
    got = rows(first_rows(ws, len(recs)))
    bad = shown(ws, "_ws.malformed || mac-nr.bad || rlc-nr.bad")
    if len(got) != len(recs) or bad:
        w.close()
        raise Fail("the capture of %s: %d rows of %d records, malformed %s"
                   % (tag, len(got), len(recs), bad[:20]))
    return w, ws


def tdd(shark, recs, data):
    """The capture of the cell of tdd: each sib1 of its pattern."""
    sib1 = {}
    for n, r in enumerate(recs, 1):
        if r["rk"] == RK_SI and r["pl"][:1] == b"\x01" and len(r["pl"]) >= 23:
            sib1.setdefault(tuple(r["pl"][17:23]), []).append(n)
    if len(sib1) != 3:
        raise Fail("the capture of tdd: sib1 of %d patterns, 3 wanted: %s"
                   % (len(sib1), sorted(sib1)))
    w, ws = opened(shark, "tdd", recs, data)
    try:
        for k, want in sorted(sib1.items()):
            expr = ("nrrrc.tdd.slots == %d && nrrrc.tdd.dl_slots == %d && "
                    "nrrrc.tdd.special == %d && nrrrc.tdd.ul_slots == %d && "
                    "nrrrc.tdd.dl_symbols == %d && nrrrc.tdd.ul_symbols == %d"
                    % k)
            if shown(ws, expr) != want:
                raise Fail("filter %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
            pat = "D" * k[1] + "S" * k[2] + "U" * k[3]
            has(tree_of(ws, want[0]), (
                "TDD %s" % pat, "Slots of the TDD period: %d" % k[0],
                "nrofDownlinkSlots: %d" % k[1], "Special slots: %d" % k[2],
                "nrofUplinkSlots: %d" % k[3], "nrofDownlinkSymbols: 10",
                "nrofUplinkSymbols: 2"), want[0])
        if shown(ws, "nrrrc.tdd.slots") != sorted(sum(sib1.values(), [])):
            raise Fail("nrrrc.tdd.slots on rows not of a sib1 of tdd")
        print("      the cell of tdd: %d records, sib1 of %s" % (
            len(recs), ", ".join("D" * k[1] + "S" * k[2] + "U" * k[3]
                                 for k in sorted(sib1))))
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def beams(shark, recs, data):
    """The capture of a cell of 8 beams: nr.beam on each record of a beam,
    the beam reports of the pucch."""
    of = collections.defaultdict(list)
    for n, r in enumerate(recs, 1):
        if r["kind"] <= SK_PUCCH and r["extra"] >> 24:
            of[(r["extra"] >> 24) - 1].append(n)
    reports = [n for n, r in enumerate(recs, 1)
               if r["kind"] == SK_PUCCH and r["flags"] == 4]
    if len(of) < 2 or not reports:
        raise Fail("the capture of beams: beams %s, %d reports, two beams "
                   "and a report at least" % (sorted(of), len(reports)))
    w, ws = opened(shark, "beams", recs, data)
    try:
        if shown(ws, "nr.beam") != sorted(sum(of.values(), [])):
            raise Fail("nr.beam: %d rows, %d records of a beam"
                       % (len(shown(ws, "nr.beam")),
                          len(sum(of.values(), []))))
        for b, want in sorted(of.items()):
            if shown(ws, "nr.beam == %d" % b) != want:
                raise Fail("nr.beam == %d: rows %s, wanted %s"
                           % (b, shown(ws, "nr.beam == %d" % b)[:20],
                              want[:20]))
        if shown(ws, "nr.pucch == 4") != reports:
            raise Fail("nr.pucch == 4: rows %s, beam reports %s"
                       % (shown(ws, "nr.pucch == 4")[:20], reports[:20]))
        n = reports[0]
        has(tree_of(ws, n), ("Control: Beam report (4)",
                             "SSB beam: %d" % (recs[n - 1]["extra"]
                                               & 0xffffff)), n)
        print("      the cell of 8 beams: %d records, rows of beams %s, "
              "%d beam reports" % (len(recs), ", ".join(
                  "%d: %d" % (b, len(v)) for b, v in sorted(of.items())),
                  len(reports)))
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def inactive(shark, recs, data):
    """The capture of ue1 suspended then resumed: the releases of suspend,
    the resume of the ccch, the paging of the cell by I-RNTI."""
    req, res = ccch(recs, SK_UL, 17), ccch(recs, SK_DL, 2)
    pages = [n for n, r in enumerate(recs, 1) if r["rk"] == RK_P]
    by_irnti = [n for n in pages if recs[n - 1]["pl"][2:3] == b"\x1b"]
    if len(req) != 3 or len(res) != 3 or not by_irnti:
        raise Fail("the capture of inactive: %d resume requests, %d "
                   "resumes, %d pagings by I-RNTI; 3, 3, 1 at least wanted"
                   % (len(req), len(res), len(by_irnti)))
    w, ws = opened(shark, "inactive", recs, data)
    try:
        susp = shown(ws, "nrrrc.suspend")
        for expr, want in (
                ("nrrrc.type == 17", req), ("nrrrc.type == 2", res),
                ("nrrrc.resume_cause == 4", req[:2]),
                ("nrrrc.resume_cause == 2", req[2:]),
                ("nrrrc.type == 64", pages),
                ("nrrrc.type == 64 && nrrrc.irnti", by_irnti),
                ("nrrrc.tmsi", []),
                ("nrrrc.type == 36", susp),
                ("nrrrc.irnti", sorted(susp + req + by_irnti))):
            if shown(ws, expr) != want:
                raise Fail("filter %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
        done = shown(ws, "nrrrc.type == 54")
        if len(susp) != 4 or len(done) != 3:
            raise Fail("%d releases of suspend, %d RRCResumeComplete; 4 "
                       "and 3 wanted" % (len(susp), len(done)))
        has(tree_of(ws, susp[0]), ("RRCRelease, suspend to RRC_INACTIVE",
                                   "Suspend: True", "I-RNTI: 0x8"), susp[0])
        has(tree_of(ws, req[0]), ("Message: RRCResumeRequest (17)",
                                  "Resume cause: mo-Data (4)",
                                  "I-RNTI: 0x8"), req[0])
        has(tree_of(ws, res[0]), ("Message: RRCResume (2)",), res[0])
        print("      ue1 inactive: %d releases of suspend, resumes %s of "
              "mo-Data twice then mt-Access, %d pagings by I-RNTI"
              % (len(susp), req, len(by_irnti)))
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
        if not link or link[0].get("linktype") != 149:
            raise Fail("no link type 149 for the page: %r" % link)
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != len(recs):
            raise Fail("%d rows listed, %d records written"
                       % (len(got), len(recs)))
        for num, rec in enumerate(recs, 1):
            if got[num][4] != proto(rec):
                raise Fail("row %d: protocol %s, a record of %s: %r"
                           % (num, got[num][4], proto(rec), got[num]))
        bad = shown(ws, "_ws.malformed || mac-nr.bad || rlc-nr.bad")
        if bad:
            raise Fail("malformed rows: %s" % bad[:20])
        print("      link 149, %d rows: %s" % (len(got), dict(
            collections.Counter(proto(r) for r in recs))))

        air = [r for r in recs if r["kind"] in (SK_DL, SK_UL)]
        counts = [("nr.kind == %d" % k, sum(r["kind"] == k for r in recs),
                   True) for k in range(1, 7)]
        counts += [("nr.verdict == %d" % v,
                    sum(r["verdict"] == v for r in recs), v < 2)
                   for v in range(0, 4)]
        counts += [("nr.mu == 1", sum(r["mu"] == 1 for r in recs), True)]
        counts += [("nr.rnti_kind == %d" % k,
                    sum(r["rk"] == k for r in recs), True) for k in range(5)]
        counts += [("nrng.kind == %d" % k,
                    sum(r["ng"] == k for r in recs),
                    k in (NG_INITIAL, NG_CTX, XN_HO_REQ, NG_PDU,
                          NG_PDU_RESP)) for k in range(1, 22)]
        counts += [("nr.ntx > 1", sum(r["ntx"] > 1 for r in air), True),
                   ("nr.ciphered != 0", sum(r["cipher"] != 0 for r in air),
                    True),
                   ("nr.dup == 1", sum(r["kind"] == SK_DL and
                                       r["rk"] in (RK_C, RK_TC) and
                                       r["extra"] == 1 for r in recs),
                    False)]
        for expr, want, must_have in counts:
            n = len(shown(ws, expr))
            if n != want or (must_have and not want):
                raise Fail("filter %s: %d rows, %d records of it%s"
                           % (expr, n, want,
                              ", and one at least" if must_have else ""))
        if sum(r["mu"] == 1 for r in recs) != len(recs):
            raise Fail("a record of another numerology than 30 kHz")
        print("      %d fields, each as many rows as records: %s"
              % (len(counts), ", ".join("%s %d" % (e, n) for e, n, _m
                                        in counts if "verdict" in e)))

        for expr, want in (
                ("nrrrc.type == 16", ccch(recs, SK_UL, 16)),
                ("nrrrc.type == 1", ccch(recs, SK_DL, 1)),
                ("nrrrc.type == 64",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_P]),
                ("nrrrc.si",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_SI]),
                ("mac-nr.rar.rapid",
                 [n for n, r in enumerate(recs, 1) if r["rk"] == RK_RA])):
            n = shown(ws, expr)
            if n != want or not want:
                raise Fail("filter %s: rows %s, wanted %s, one at least"
                           % (expr, n[:20], want[:20]))
        print("      the rrc of the ccch, the paging, the system "
              "information, the rars")
        nas(ws, recs)

        echoes = shown(ws, "icmp")
        bad = shown(ws, "icmp && icmp.checksum.status != 1")
        lost = shown(ws, "nr.verdict != 0 && icmp")
        ciph = shown(ws, "pdcp-nr.ciphered && icmp")
        big = shown(ws, "icmp && ip.len > 1400 && nr.kind <= 2")
        gtp = shown(ws, "gtp && icmp")
        print("      ip put back: %d echoes, %d of 1400 bytes on the air, "
              "%d in gtp-u, %d rows ciphered" % (len(echoes), len(big),
                                                 len(gtp),
                                                 len(shown(ws,
                                                     "pdcp-nr.ciphered"))))
        if (not echoes or bad or lost or ciph or len(big) < 2 or not gtp or
                not shown(ws, "pdcp-nr.ciphered")):
            raise Fail("ip put back: echoes %s, bad checksum %s, from "
                       "losses %s, ciphered %s, of 1400 bytes %s, gtp-u %s"
                       % (echoes, bad, lost, ciph, big, gtp))
        pieces = [n for n in big if "SDU put back whole" in
                  "\n".join(tree_of(ws, n))]
        if not pieces:
            raise Fail("no echo of 1400 bytes put back from rlc pieces: %s"
                       % big)
        for n in big:
            has(tree_of(ws, n), ("Internet Control Message Protocol",), n)

        nb = len(recs)
        for expr, want in (
                ("!(nr.rnti_kind == 3)",
                 [n for n, r in enumerate(recs, 1) if r["rk"] != RK_SI]),
                ("nr.kind >= 5",
                 [n for n, r in enumerate(recs, 1) if r["kind"] >= SK_NG]),
                ("nr.ntx > 1",
                 [n for n, r in enumerate(recs, 1)
                  if r["kind"] in (SK_DL, SK_UL) and r["ntx"] > 1]),
                ("nr.verdict != 0",
                 [n for n, r in enumerate(recs, 1) if r["verdict"] != 0])):
            if shown(ws, expr) != want:
                raise Fail("the button of %s: rows %s, wanted %s"
                           % (expr, shown(ws, expr)[:20], want[:20]))
        sig = set(shown(ws, "nrrrc || nas-5gs || nrng"))
        ng = set(n for n, r in enumerate(recs, 1) if r["kind"] == SK_NG)
        if not ng <= sig or len(sig) <= len(ng) or len(sig) >= nb:
            raise Fail("the button Signalling: %d rows, %d ng and xn rows "
                       "not all in them" % (len(sig), len(ng)))
        print("      the filters of the nr bar keep their rows")

        flows(ws, recs)
        ipv6(ws)

        n = next(n for n, r in enumerate(recs, 1) if r["ng"] == NG_INITIAL
                 and r["pl"][16:19] == b"\x7e\x00\x41")
        has(tree_of(ws, n), ("Message: InitialUEMessage (1)",
                             "Registration request (0x41)",
                             "Type of identity: SUCI (1)",
                             "Protection scheme Id: "), n)
        n = next(n for n, r in enumerate(recs, 1) if r["rk"] == RK_RA)
        has(tree_of(ws, n), ("RAPID: %d" % (recs[n - 1]["pl"][0] & 0x3f),
                             "Temporary C-RNTI: 0x", "UL Grant"), n)
        print("      the trees of a registration request, a rar, a pdu "
              "session accept, the echoes put back")
        if shown(ws, "nrrrc.tdd.slots"):
            raise Fail("a pattern of tdd in a cell of fdd: %s"
                       % shown(ws, "nrrrc.tdd.slots")[:20])
        if shown(ws, "nr.beam || nr.pucch == 4"):
            raise Fail("a beam in cells of one beam: %s"
                       % shown(ws, "nr.beam || nr.pucch == 4")[:20])
        if not w.alive():
            raise Fail("webshark died")
    finally:
        w.close()


def sub_webshark_nr():
    shark = webshark_bin()
    caps = capture()
    steps(("air", lambda: air(shark, *caps[0])),
          ("tdd", lambda: tdd(shark, *caps[1])),
          ("beams", lambda: beams(shark, *caps[2])),
          ("inactive", lambda: inactive(shark, *caps[3])))


if __name__ == "__main__":
    run("webshark nr", sub_webshark_nr)
