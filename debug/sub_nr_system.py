#!/usr/bin/env python3
"""sub_nr_system - the radio, the 5G core and the capture of an nr, between
containers: a server on the lan of dn1, a host on the lan of ue1 and one
on the lan of ue2, the ues 100 m from cells 1 and 2, 500 m apart. Packet
by packet:

  register   both ues registered, their pdu session up, their addresses
             those of the pool of dn1, the registration, the session and
             the connection in the events
  suci       ue2 registered again with the null scheme, then profile b,
             shown in its line; back to profile a
  ping       each ue to the server through the nat of the dn, ue1 to ue2
             and to the upf, 5 to 150 ms; the gateway of the modem on the
             lan of ue1, 5 ms at most; 1400 bytes
  stats      the counters of the process, a2b/<nr>.stats: 20 echoes are 40
             frames in and 40 out at least
  idle       inactivity=2000: both idle, then a ping of ue1 from idle, its
             service request in the events; nat=off and a route on the
             server: a ping of the idle ue2 from the server, its paging in
             the events and in its line
  handover   ue1 driven at 150 km/h toward cell 2: on cell 2, a handover in
             its line, in the events, in ho_in of gnb2, 2 echoes of 40 lost
             at most; then back toward cell 1: on cell 1, its second
             handover, 2 echoes of 50 lost at most
  scs        scs=15 then scs=30: shown, both ues registered again, the
             ping of ue1 at 30 kHz shorter than at 15 kHz
  tdd        both gnbs band=n78: tdd=DDDSU by default, arfcn=636666, the
             ues registered again, echoes; the air captured: downlink in
             the D and S slots only, pusch and prach in the U, pucch in S
             and U; tdd=DDDDDDDSUU: the ping longer; tdd=DSUUU captured the
             same way; a pattern of 3 ms and n78 at 5 MHz refused, a
             pattern of 10 ms refuses scs=15; band=n7: tdd=off, its pattern
             kept, back with band=n78; on n7 again, echoes
  fr2        pathloss=umi, ue1 100 m from gnb1; scs=120: both gnbs to n258,
             100 MHz, 66 prbs, 64 beams, DDDSU, arfcn 2043749; the ues
             registered again, the ping shorter than
             on n78 at 30 kHz, a beam in the line of ue1; the air captured:
             every record of numerology 3, the downlink of ue1 with its
             beam; n78 and 40 MHz refused in FR2; scs=30: back on n7 of one
             beam, echoes; pathloss=urban
  inactive   ng_ms=20: the first ping of 3 rounds from idle, inactivity=
             2000, then from RRC_INACTIVE, inactive=2000: shorter, a resume
             each in the events, no service request; nat=off: the server
             to the inactive ue2, the paging of the ran, its resume, no
             paging of the core; inactive=0 and ng_ms=2 back
  at         ue1 at=<the container of its lan> placed on the map: the
             place of the container, its 72 km/h, its stop; the container
             at alt=120: alt=120 in the line of ue1, an rsrp of each cell
             in rsrp_cells=; climb=5: its height growing, climb=5; back to
             the ground: none of them; in dump map and dump commands; a
             place or a height by hand ends it, at=off too
  power      ue2 off: off and deregistered, its deregistration, no echo;
             on: registered again, echoes
  cell       gnb2 off: its ues on gnb1, echoes; on again
  radio      loss=100 on ue2: no echo; loss=0 fading=eva70: echoes;
             fading=off
  cipher     cipher=nea1, nea2, nea3, ue2 registered again under each:
             echoes, shown
  sky        cnf sniff=on: capture=on, in dump commands, the nr drawn
             captured; cli sniff of the nr: a pcap of link 149, records
             of the cloonix nr header, transport blocks both ways, the
             uplink control, gtp-u; sniff=off
  web        the air captured from the page, its webshark started, rows of
             link 149 on its websocket, the core rows of gtp-u while
             pinging; sniff off closes its webshark; show events through
             the panel
  gateway    another item plugged in the place of this one, then this one
             again: the server on the lan of the core is told the mac of the
             gateway each time, in 3 s, and asks nothing
  refusals   values out of range, each with what it takes, keys of an lte
             an nr has not, parts the nr has not, a path of no file, at=
             of no machine or not alone
  full       a second nr of 8 cells, 4 dns and 28 ues, a helper of 32
             taps: all its parts shown, its 28 ues registered, ue28 at a
             machine, deleted: gone from dump map
  kerr       no KERR of the nr code in the syslog but its refusals, none
             of map.c: a bound crossed or a fault fails the sub

A step that fails is told with its last commands, the nr made again for
the steps after it; every failure listed at the end.

    ./sub_nr_system.py [net] [peer]          defaults: nemo mito
"""
import time
from cellsub import SKY, Cells
from sublib import *

REFUSED = (
    (("scs=45",), 1, "scs=45: 15 or 30 kHz of FR1, 60 or 120 of FR2"),
    (("inactive=-1",), 1, "inactive=-1: ms 0..3600000 of no packet"),
    (("gnb1", "beams=3"), 1, "beams=3: 1, 4 below 3 GHz, 8 on n78"),
    (("gnb1", "beams=8"), 1, "beams=8: 1, 4 below 3 GHz, 8 on n78"),
    (("gnb1", "band=n258"), 1, "band=n258: FR2 at 60 or 120 kHz"),
    (("ng_ms=5000",), 1, "ng_ms=5000: ms 0..1000"),
    (("cipher=eea2",), 1, "cipher=eea2: nea0, nea1 of SNOW 3G"),
    (("s1_ms=2",), 1, "s1_ms: no such key of the nr, ng_ms its delay"),
    (("sched=fair",), 1, "sched=fair: pf or rr"),
    (("gnb1", "band=n41"), 1, "band=n41: n1, n3, n7 or n28 of fdd, n78"),
    (("gnb1", "tdd=off"), 1, "tdd=off: D slots, one S or none, U slots"),
    (("gnb1", "bw=7"), 1, "bw=7: MHz of TS 38.101-1 and -2 within its "
                          "band"),
    (("gnb1", "earfcn=3350"), 1, "earfcn: no such key of gnb1"),
    (("gnb1", "coreset=4"), 1, "coreset=4: auto, 1, 2 or 3 symbols"),
    (("dn1", "sst=0"), 1, "sst=0: 1 to 255: 1 eMBB"),
    (("dn1", "sd=12"), 1, "sd=12: none, or 6 hex digits"),
    (("dn1", "qos=10:udp:1-2"), 1, "qos=10:udp:1-2: off, or <5qi 1-9>"),
    (("dn1", "apn=ims"), 1, "apn: no such key of dn1"),
    (("dn1", "nat=maybe"), 1, "nat=maybe: on or off"),
    (("ue1", "suci=c"), 1, "suci=c: null, a or b"),
    (("ue1", "sst=0"), 1, "sst=0: 1 to 255"),
    (("ue1", "dn=2"), 1, "dn=2: a dn 1..1"),
    (("ue1", "supi=0010100"), 1, "supi=0010100: 15 digits"),
    (("ue1", "imsi=001010000000001"), 1, "imsi: no such key of ue1"),
    (("ue1", "fading=eva5"), 1, "fading=eva5: off, epa5, eva70 or etu300"),
    (("gnb3", "power=off"), 1, "gnb3: no such gnb, dn or ue of the nr"),
    (("ue1", "path=/no/such/path"), 2, "No such file"),
    (("ue3", "at=tisub51"), 1, "ue3: no such ue, ue1..ue2"),
    (("ue1", "at=tisub5none"), 1, "tisub5none: no machine of that name"),
    (("ue1", "at=tisub51", "power=on"), 1, "at= goes alone after ue<k>"),
)

NR = Cells("nr", "tisub5", "gnb", "dn", "nea", "deregister", 5, 149, 0x4E,
           {"NGAP", "XnAP", "Xn-U", "GTP-U"}, REFUSED)
U1, U2 = NR.u1, NR.u2
MEDIAN = {}


def t_register():
    for who in ("ue1", "ue2"):
        print("      %s" % NR.registered(who))
    for who in ("ue1", "ue2"):
        if not NR.event("register", who) or not NR.event("session", who) or \
           not NR.event("connected", who):
            raise Fail("%s: no registration, session or connection in the "
                       "events\n%s" % (who, NR.events()))


def t_suci():
    for scheme in ("null", "b", "a"):
        NR.cnf("ue2", "power=off")
        NR.until("ue2", lambda l: " deregistered " in l, 10, "ue2 off")
        NR.cnf("ue2", "suci=%s" % scheme)
        NR.cnf("ue2", "power=on")
        l = NR.registered("ue2")
        if field(l, "suci") != scheme:
            raise Fail("ue2 of suci=%s: %s" % (scheme, l))
    NR.no_loss(U2, 3, "ue2 registered again")
    print("      ue2 registered with the null scheme, profile b, profile a")


def scs_ping(scs):
    """The median ping of ue1 at a spacing, its cells restarted on it."""
    NR.cnf("scs=%d" % scs)
    first = NR.head()
    if field(first, "scs") != str(scs):
        raise Fail("scs=%d not shown: %s" % (scs, first))
    time.sleep(3)
    for who in ("ue1", "ue2"):
        NR.registered(who)
    vals = rtt_list(U1, NR.server, 20, 0.3)
    if len(vals) < 15:
        raise Fail("at %d kHz: %d echoes of 20" % (scs, len(vals)))
    return median(vals)


def t_scs():
    m15 = scs_ping(15)
    m30 = scs_ping(30)
    print("      ue1 to the server: median %.1f ms at 15 kHz, %.1f ms at 30 "
          "kHz" % (m15, m30))
    if m30 >= m15:
        raise Fail("the ping at 30 kHz, %.1f ms, not shorter than at 15 kHz, "
                   "%.1f ms" % (m30, m15))


def tdd_set(pat):
    for g in ("gnb1", "gnb2"):
        NR.cnf(g, "tdd=%s" % pat)
        if field(NR.line(g), "tdd") != pat:
            raise Fail("%s tdd=%s not shown: %s" % (g, pat, NR.line(g)))
    time.sleep(2)
    for who in ("ue1", "ue2"):
        NR.registered(who)


def tdd_air(pat, want):
    """The records of the air under pat, each in a slot of its kind."""
    NR.cnf("sniff=on")
    NR.sky_up(True)
    pkts = sky_records(NR.item, SKY, 149, 0x4E, want,
                       lambda: rtt_list(U1, NR.server, 5))
    NR.cnf("sniff=off")
    NR.sky_up(False)
    fits = {1: "DS", 2: "U", 3: "U", 4: "SU"}
    bad = [(r[2], int.from_bytes(r[28:32], "big") % len(pat))
           for r in pkts if r[2] in fits and
           pat[int.from_bytes(r[28:32], "big") % len(pat)] not in fits[r[2]]]
    if bad:
        raise Fail("%s: %d records of %d in a slot not theirs, (kind, slot) "
                   "%s" % (pat, len(bad), len(pkts), sorted(set(bad))[:10]))


def t_tdd():
    for g in ("gnb1", "gnb2"):
        NR.cnf(g, "band=n78")
        l = NR.line(g)
        if field(l, "band") != "n78" or field(l, "tdd") != "DDDSU" or \
           field(l, "arfcn") != "636666":
            raise Fail("%s band=n78: band=n78 tdd=DDDSU arfcn=636666 "
                       "wanted: %s" % (g, l))
    time.sleep(2)
    for who in ("ue1", "ue2"):
        NR.registered(who)
    m5 = median(NR.no_loss(U1, 20, "ue1 on n78 DDDSU"))
    MEDIAN["n78"] = m5
    tdd_air("DDDSU", {1, 2, 4})
    tdd_set("DDDDDDDSUU")
    m10 = median(NR.no_loss(U1, 20, "ue1 on n78 DDDDDDDSUU"))
    print("      ue1 to the server: median %.1f ms on DDDSU, %.1f ms on "
          "DDDDDDDSUU" % (m5, m10))
    if m10 <= m5:
        raise Fail("the ping of a period of 5 ms, %.1f ms, not longer than "
                   "of 2.5 ms, %.1f ms" % (m10, m5))
    tdd_set("DSUUU")
    tdd_air("DSUUU", {1, 2, 4})
    for words, said in ((("gnb1", "tdd=DDDSUU"),
                         "tdd=DDDSUU: D slots, one S or none"),
                        (("gnb1", "band=n78", "bw=5"),
                         "band=n78: a band without the width of the gnb")):
        r = cli("cnf", NR.item, *words)
        if r.returncode != 1 or said not in r.stdout + r.stderr:
            raise Fail("cnf %s %s: %r wanted: %s" % (NR.item, " ".join(words),
                                                     said,
                                                     r.stdout + r.stderr))
    NR.cnf("gnb1", "tdd=DDDDDDDDDDDDDDDDDSUU")
    r = cli("cnf", NR.item, "scs=15")
    if r.returncode != 1 or "scs=15: a spacing at which the tdd" not in \
       r.stdout + r.stderr:
        raise Fail("scs=15 under a pattern of 10 ms at 30 kHz: %s"
                   % (r.stdout + r.stderr))
    for g in ("gnb1", "gnb2"):
        NR.cnf(g, "band=n7")
        if field(NR.line(g), "tdd") != "off":
            raise Fail("%s band=n7: tdd=off wanted: %s" % (g, NR.line(g)))
    NR.cnf("gnb1", "band=n78")
    if field(NR.line("gnb1"), "tdd") != "DDDDDDDDDDDDDDDDDSUU":
        raise Fail("gnb1 back on n78, its pattern of 20 slots wanted: %s"
                   % NR.line("gnb1"))
    NR.cnf("gnb1", "band=n7")
    time.sleep(2)
    for who in ("ue1", "ue2"):
        NR.registered(who)
    NR.no_loss(U1, 5, "ue1 back on n7")
    print("      n78: DDDSU, DDDDDDDSUU and DSUUU, each record in its slot; "
          "on n7 its pattern kept")


def t_fr2():
    g1 = NR.line("gnb1")
    NR.cnf("pathloss=umi")
    NR.cnf("ue1", "x=%s" % field(g1, "x"),
           "y=%g" % (float(field(g1, "y")) + 100))
    for g in ("gnb1", "gnb2"):
        NR.cnf(g, "tdd=DDDSU")
    NR.cnf("scs=120")
    if field(NR.head(), "scs") != "120":
        raise Fail("scs=120 not shown: %s" % NR.head())
    want = {"band": "n258", "bw": "100", "prb": "66", "arfcn": "2043749",
            "tdd": "DDDSU", "beams": "64"}
    for g in ("gnb1", "gnb2"):
        l = NR.line(g)
        bad = [k for k, v in want.items() if field(l, k) != v]
        if bad:
            raise Fail("%s at 120 kHz, %s not %s: %s"
                       % (g, bad, [want[k] for k in bad], l))
    time.sleep(2)
    for who in ("ue1", "ue2"):
        NR.registered(who)
    m = median(NR.no_loss(U1, 20, "ue1 on n258 at 120 kHz"))
    l = NR.line("ue1")
    print("      ue1 to the server: median %.1f ms on n258 at 120 kHz, %.1f "
          "ms on n78 at 30 kHz; beam=%s rsrp=%s" % (m, MEDIAN["n78"],
                                                   field(l, "beam"),
                                                   field(l, "rsrp")))
    if m >= MEDIAN["n78"]:
        raise Fail("the ping at 120 kHz, %.1f ms, not shorter than at 30 "
                   "kHz, %.1f ms" % (m, MEDIAN["n78"]))
    if field(l, "beam") is None:
        raise Fail("ue1 on a cell of 64 beams, no beam in its line: %s" % l)
    NR.cnf("sniff=on")
    NR.sky_up(True)
    pkts = sky_records(NR.item, SKY, 149, 0x4E, {1, 2, 4},
                       lambda: rtt_list(U1, NR.server, 5))
    NR.cnf("sniff=off")
    NR.sky_up(False)
    other = [r[3] >> 4 & 7 for r in pkts if r[3] >> 4 & 7 != 3]
    beamed = [r for r in pkts if r[2] == 1 and r[5] == 1 and r[24]]
    if other or not beamed:
        raise Fail("the air at 120 kHz: %d records of another numerology "
                   "%s, %d downlink records of ue1 with its beam"
                   % (len(other), sorted(set(other)), len(beamed)))
    for words, said in ((("gnb1", "band=n78"),
                         "band=n78: a band of FR1 while the nr is in FR2"),
                        (("gnb1", "bw=40"), "bw=40: MHz of TS 38.101-1 "
                                            "and -2 within its band")):
        r = cli("cnf", NR.item, *words)
        if r.returncode != 1 or said not in r.stdout + r.stderr:
            raise Fail("cnf %s %s: %r wanted: %s" % (NR.item, " ".join(words),
                                                     said,
                                                     r.stdout + r.stderr))
    NR.cnf("scs=30")
    for g in ("gnb1", "gnb2"):
        l = NR.line(g)
        if field(l, "band") != "n7" or field(l, "beams") is not None:
            raise Fail("%s back at 30 kHz: band=n7 of one beam wanted: %s"
                       % (g, l))
    time.sleep(2)
    for who in ("ue1", "ue2"):
        NR.registered(who)
    NR.no_loss(U1, 5, "ue1 back on n7")
    NR.cnf("pathloss=urban")
    print("      the air at 120 kHz: %d records of numerology 3, %d of the "
          "downlink of ue1 with its beam; back on n7" % (len(pkts),
                                                        len(beamed)))


def first_pings(state, rounds=3):
    """The first echo of ue1 from a state, each round once ue1 is in it."""
    vals = []
    for _k in range(rounds):
        NR.until("ue1", lambda l: " %s " % state in l, 15, "ue1 %s" % state)
        vals += NR.no_loss(U1, 1, "a ping of ue1 from %s" % state)
    return vals


def t_inactive():
    NR.cnf("ng_ms=20", "inactivity=2000")
    idle = first_pings("idle")
    NR.cnf("inactivity=30000", "inactive=2000")
    NR.no_loss(U1, 1, "ue1 out of idle")
    NR.no_loss(U2, 1, "ue2 out of idle")
    t0 = NR.last_t()
    inact = first_pings("inactive")
    resumed = NR.event("resume", "ue1", t0)
    served = NR.event("service", "ue1", t0)
    print("      ng_ms=20, ue1 to the server, its first echo from idle %s "
          "ms, from inactive %s ms; %d resumes" % (idle, inact, len(resumed)))
    if median(inact) + 20 >= median(idle):
        raise Fail("the first echo from inactive, %s ms, not shorter than "
                   "from idle, %s ms, by the 2 crossings of ng_ms=20"
                   % (inact, idle))
    if len(resumed) < 3 or served:
        raise Fail("from inactive: %d resumes, %d service requests; 3 and "
                   "0 wanted\n%s" % (len(resumed), len(served), NR.events()))
    NR.cnf("dn1", "nat=off")
    ssh(NR.s, "ip route replace 172.16.0.0/24 via %s" % NR.gw)
    NR.until("ue2", lambda l: " inactive " in l, 15, "ue2 inactive")
    t0 = NR.last_t()
    no_loss(NR.s, NR.ip[U2], 5, "the server to the inactive ue2", NR.item)
    if not NR.event("ran_paging", "ue2", t0) or \
       not NR.event("resume", "ue2", t0) or NR.event("paging", "ue2", t0):
        raise Fail("the server to the inactive ue2: the paging of the ran "
                   "and a resume wanted, no paging of the core\n%s\n%s"
                   % (NR.line("ue2"), NR.events()))
    print("      nat=off: the server to the inactive ue2, the paging of the "
          "ran, its resume")
    NR.cnf("dn1", "nat=on")
    NR.cnf("inactive=0", "ng_ms=2")
    for who in ("ue1", "ue2"):
        NR.no_loss({"ue1": U1, "ue2": U2}[who], 2, "%s woken" % who)
        NR.until(who, lambda l: " connected " in l, 10, "%s connected" % who)


def sub_nr_system():
    NR.play(t_register, t_suci, NR.t_ping, NR.t_stats, NR.t_idle,
            NR.t_handover, t_scs, t_tdd, t_fr2, t_inactive, NR.t_at,
            NR.t_power, NR.t_cell, NR.t_radio, NR.t_cipher, NR.t_sky,
            NR.t_web, NR.t_gateway)


if __name__ == "__main__":
    run("nr, the system between containers", sub_nr_system)
