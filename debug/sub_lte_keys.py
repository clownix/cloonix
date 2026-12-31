#!/usr/bin/env python3
"""sub_lte_keys - the keys of an lte no other test sets, on an lte of 2
cells, 2 pdns and 2 ues and no guest:

  lte        sched=rr pf=1.5 seed=12345 s1_ms=7.5 hyst=2.5 mcc=208 mnc=93
             tac=4242 pathloss=uma in one line: each in the line of the lte
             and in dump commands
  enb        enb2 az=120 tilt=6: both in the line of enb2 and in dump
             commands; tilt=off: gone from both; enb1 tdd=0
             earfcn=38950, the configuration first: band 40, tdd=0 in its
             line and both in dump commands; earfcn=3350: tdd=off; ue1
             indoor=high in its line and in dump commands, indoor=off gone
  pdn        pdn2 pool=10.45.0.7/16 gw=172.18.1.254 dns=9.9.9.9
             bearer=5:tcp:8000-8100 ipv6=on gw6=fd17:0:1::fe: the pool cut
             to its length, the gw, the dns, the bearer and the ipv6 each
             its own; ue2 on apn=2, switched off and on: registered with
             10.45.0.3, its dedicated bearer of qci 5, its /64
             fd16:0:1:2::
  usim       ue1 k= and opc= of its own, its usim following: switched off
             and on, registered again; usim_k= another key: no attach, the
             KERR of a failed authentication, the reject of the mme
             with its reason; usim_k=same: registered
  refusals   each value out of range refused with what it takes, a pool of
             no length too; a line of a good key and a bad one refused
             whole, the good one not taken, not in dump commands
  endc       the lte made again of 1 cell and 1 en-gnb, gnbs=1: its add in
             dump commands with gnbs=1, gnbs=1 endc=on b1=-110 in its line,
             a line of gnb1 on n78; ue1 endc=up at gnb1; endc=off: off;
             endc=on b1=-60: still off 5 s on; b1=-110: up again, the
             scg_add of ue1 counted; gnb1 bw=25 tx=40 in its line and in
             dump commands; b1=, endc=, gnb1 band=n258 and gnb2 refused
"""
import time
from sublib import *

LTE = "tisubJl"
K = "000102030405060708090a0b0c0d0e0f"
OPC = "f0e0d0c0b0a090807060504030201000"
OTHER = "ffeeddccbbaa99887766554433221100"
LTE_KEYS = (("sched", "rr"), ("pf", "1.5"), ("seed", "12345"),
            ("s1_ms", "7.5"), ("hyst", "2.5"), ("mcc", "208"),
            ("mnc", "93"), ("tac", "4242"), ("pathloss", "uma"))
REFUSED = (
    (("pf=3",), "pf=3: a number 0..2"),
    (("seed=1.5",), "seed=1.5: a whole number 0..4294967295"),
    (("s1_ms=2000",), "s1_ms=2000: a number of ms 0..1000"),
    (("hyst=16",), "hyst=16: a number of dB 0..15"),
    (("mcc=20",), "mcc=20: 3 digits"),
    (("tac=70000",), "tac=70000: a whole number 0..65535"),
    (("pdn1", "pool=10.46.0.0"), "pool=10.46.0.0: an address/length"),
    (("pdn1", "pool=10.46.0.0/31"), "pool=10.46.0.0/31: an address/length"),
    (("pdn1", "dns=9.9.9.9/32"), "dns=9.9.9.9/32: an address"),
    (("pdn1", "gw6=fd17::zz"), "gw6=fd17::zz: an ipv6 address or none"),
    (("pdn1", "ipv6=yes"), "ipv6=yes: on or off"),
    (("pdn1", "bearer=0:udp:1-2"),
     "bearer=0:udp:1-2: off, or <qci 1-9>:<udp|tcp|any>:<port>-<port>"),
    (("pdn1", "bearer=1:udp:20-10"),
     "bearer=1:udp:20-10: off, or <qci 1-9>:<udp|tcp|any>:<port>-<port>"),
    (("enb1", "az=360"), "az=360: off, or degrees 0..359, 0 toward x"),
    (("enb1", "tilt=31"), "tilt=31: off, or degrees 0..30 down"),
    (("enb1", "tdd=7"), "tdd=7: a configuration 0 to 6 of TS 36.211"),
    (("ue1", "indoor=deep"), "indoor=deep: off, or low or high"),
    (("enb1", "earfcn=39650"), "earfcn=39650: a downlink earfcn of band 1, "
                               "3, 7, 8, 20 or 28 of fdd, 40 of tdd"),
    (("ue1", "alt=15001"), "alt=15001: a number of m 0..15000 above the "
                           "ground"),
    (("ue1", "climb=101"), "climb=101: a number of m/s -100..100, up or "
                           "down"),
    (("ue1", "opc=0123"), "opc=0123: 32 hex digits"),
    (("ue1", "k=%s" % ("g" * 32)), "k=%s: 32 hex digits" % ("g" * 32)),
    (("hyst=3", "tac=70000"), "tac=70000: a whole number 0..65535"),
)
REFUSED_ENDC = (
    (("b1=-30",), "b1=-30: dBm -140..-44, the rsrp of an en-gnb that event "
                  "B1 reports"),
    (("endc=maybe",), "endc=maybe: on or off"),
    (("gnb1", "band=n258"), "band=n258: a band of FR1: an en-gnb of an lte "
                            "is at 15 kHz"),
    (("gnb2", "tx=40"), "gnb2: no such enb, gnb, pdn or ue of the lte"),
)


def cnf(*words):
    must(cli("cnf", LTE, *words), "cnf %s %s" % (LTE, " ".join(words)))


def until(who, test, secs, what):
    end = time.time() + secs
    while True:
        l = item_line(LTE, who)
        if test(l):
            return l
        if time.time() > end:
            raise Fail("%s: not in %d s: %s" % (what, secs, l))
        time.sleep(0.2)


def registered(who, secs=60):
    return until(who, lambda l: " registered " in l, secs,
                 "%s registered" % who)


def cycle(who):
    cnf(who, "power=off")
    until(who, lambda l: " power=off " in l, 10, "%s off" % who)
    cnf(who, "power=on")


def in_dump(*lines):
    body = dump_list()
    gone = [l for l in lines if "cnf %s %s" % (LTE, l) not in body]
    if gone:
        raise Fail("dump commands lacks %s:\n%s"
                   % (", ".join("cnf %s %s" % (LTE, l) for l in gone), body))


def t_lte():
    cnf(*["%s=%s" % kv for kv in LTE_KEYS])
    l = item_line(LTE, "lte")
    bad = [k for k, v in LTE_KEYS if field(l, k) != v]
    if bad:
        raise Fail("the line of the lte, %s not as set: %s" % (bad, l))
    in_dump(*["%s=%s" % kv for kv in LTE_KEYS])
    print("      %d keys in the line of the lte and in dump commands"
          % len(LTE_KEYS))


def t_enb():
    cnf("enb2", "az=120", "tilt=6")
    l = item_line(LTE, "enb2")
    if field(l, "az") != "120" or field(l, "tilt") != "6":
        raise Fail("enb2 az=120 tilt=6, not in its line: %s" % l)
    in_dump("enb2 az=120", "enb2 tilt=6")
    cnf("enb2", "tilt=off")
    l = item_line(LTE, "enb2")
    if field(l, "tilt") is not None or "enb2 tilt=6" in dump_list():
        raise Fail("enb2 tilt=off, its tilt still there: %s" % l)
    print("      enb2 az=120 tilt=6 in its line and in dump commands, "
          "tilt=off gone")
    cnf("enb1", "tdd=0", "earfcn=38950")
    l = item_line(LTE, "enb1")
    if field(l, "earfcn") != "38950" or field(l, "tdd") != "0":
        raise Fail("enb1 tdd=0 earfcn=38950, not in its line: %s" % l)
    in_dump("enb1 tdd=0", "enb1 earfcn=38950")
    cnf("enb1", "earfcn=3350")
    if field(item_line(LTE, "enb1"), "tdd") != "off":
        raise Fail("enb1 earfcn=3350: tdd=off wanted: %s"
                   % item_line(LTE, "enb1"))
    print("      enb1 tdd=0 earfcn=38950: band 40 in its configuration 0; "
          "earfcn=3350: fdd")
    cnf("ue1", "indoor=high")
    if field(item_line(LTE, "ue1"), "indoor") != "high":
        raise Fail("ue1 indoor=high, not in its line: %s"
                   % item_line(LTE, "ue1"))
    in_dump("ue1 indoor=high")
    cnf("ue1", "indoor=off")
    if field(item_line(LTE, "ue1"), "indoor") is not None:
        raise Fail("ue1 indoor=off, still in its line: %s"
                   % item_line(LTE, "ue1"))
    print("      ue1 indoor=high in its line and in dump commands, off gone")


def t_pdn():
    cnf("pdn2", "pool=10.45.0.7/16", "gw=172.18.1.254", "dns=9.9.9.9",
        "bearer=5:tcp:8000-8100", "ipv6=on", "gw6=fd17:0:1::fe")
    l = item_line(LTE, "pdn2")
    want = {"pool": "10.45.0.0/16", "gw": "172.18.1.254", "dns": "9.9.9.9",
            "bearer": "5:tcp:8000-8100", "ipv6": "on",
            "ip6": "fd17:0:1::1/64", "pool6": "fd16:0:1::/48",
            "gw6": "fd17:0:1::fe"}
    bad = [k for k, v in want.items() if field(l, k) != v]
    if bad:
        raise Fail("pdn2, %s not as set: %s" % (bad, l))
    in_dump("pdn2 pool=10.45.0.7/16", "pdn2 gw=172.18.1.254",
            "pdn2 dns=9.9.9.9", "pdn2 bearer=5:tcp:8000-8100",
            "pdn2 ipv6=on", "pdn2 gw6=fd17:0:1::fe")
    cnf("ue2", "apn=2")
    cycle("ue2")
    until("ue2", lambda l: " registered " in l and
          field(l, "ip") == "10.45.0.3" and field(l, "bearer") == "qci5" and
          field(l, "ip6") == "fd16:0:1:2::/64", 60,
          "ue2 registered on pdn2, its dedicated bearer of qci 5, its /64")
    print("      pdn2: its pool cut to /16, its gw, dns, bearer and ipv6; ue2 "
          "on it at 10.45.0.3 and fd16:0:1:2::/64 with its dedicated bearer "
          "of qci 5")


def t_usim():
    mark = ti.syslog_mark()
    cnf("ue1", "k=%s" % K, "opc=%s" % OPC)
    cycle("ue1")
    registered("ue1")
    in_dump("ue1 k=%s" % K, "ue1 opc=%s" % OPC)
    cnf("ue1", "usim_k=%s" % OTHER)
    cycle("ue1")
    end = time.time() + 30
    said = (b"ue1: authentication failed, the mac of the network is not that "
            b"of its usim", b"ue1: the mme refuses it, an authentication "
            b"reject: the ue failed the authentication")
    while not all(w in ti.syslog_after(mark) for w in said):
        if time.time() > end:
            raise Fail("ue1 of a usim of another key: no KERR of its failed "
                       "authentication and of the reject of the mme in 30 s: "
                       "%s" % item_line(LTE, "ue1"))
        time.sleep(0.2)
    l = item_line(LTE, "ue1")
    if " registered " in l or " usim_k=set" not in l:
        raise Fail("ue1 of a usim of another key: %s" % l)
    cnf("ue1", "usim_k=same")
    cycle("ue1")
    l = registered("ue1")
    if " usim_k=set" in l:
        raise Fail("ue1 usim_k=same, still usim_k=set: %s" % l)
    print("      ue1: its own k and opc, registered; a usim of another key "
          "refused; usim_k=same, registered")


def refused_with_exit_1(case):
    words, said = case
    r = cli("cnf", LTE, *words)
    got = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or said not in got:
        raise Fail("cnf %s %s: exit %d, %r wanted with exit 1:\n%s"
                   % (LTE, " ".join(words), r.returncode, said, got))


def t_refusals():
    hyst = field(item_line(LTE, "lte"), "hyst")
    each("refusals", REFUSED, refused_with_exit_1)
    now = field(item_line(LTE, "lte"), "hyst")
    if now != hyst:
        raise Fail("hyst=3 of a line refused taken: hyst=%s, %s before"
                   % (now, hyst))
    if "cnf %s hyst=3" % LTE in dump_list():
        raise Fail("hyst=3 of a line refused in dump commands")
    print("      %d settings refused, each with its reason, a line whole"
          % len(REFUSED))


def endc_of(secs, want):
    return until("ue1", lambda l: field(l, "endc") == want, secs,
                 "ue1 endc=%s" % want)


def t_endc():
    clean(LTE)
    must(cli("add", "lte", LTE, "enbs=1", "gnbs=1", "pdns=1", "ues=1"),
         "add lte of an en-gnb")
    if "add lte %s enbs=1 gnbs=1 pdns=1 ues=1" % LTE not in dump_list():
        raise Fail("dump commands lacks its add of gnbs=1:\n%s" % dump_list())
    l = item_line(LTE, "lte")
    if field(l, "gnbs") != "1" or field(l, "endc") != "on" or \
       field(l, "b1") != "-110":
        raise Fail("the line of the lte, gnbs=1 endc=on b1=-110 wanted: %s"
                   % l)
    if field(item_line(LTE, "gnb1"), "band") != "n78":
        raise Fail("gnb1 not on n78: %s" % item_line(LTE, "gnb1"))
    registered("ue1")
    l = endc_of(30, "up")
    if field(l, "gnb") != "1" or field(l, "scg_add") != "1":
        raise Fail("ue1 up at gnb1, its first addition wanted: %s" % l)
    cnf("endc=off")
    endc_of(10, "off")
    cnf("endc=on", "b1=-60")
    time.sleep(5)
    l = item_line(LTE, "ue1")
    if field(l, "endc") != "off":
        raise Fail("ue1 at about -66 dBm added under b1=-60: %s" % l)
    cnf("b1=-110")
    l = endc_of(10, "up")
    if field(l, "scg_add") != "2" or field(l, "scg_lost") != "0":
        raise Fail("ue1 added again, scg_add=2 scg_lost=0 wanted: %s" % l)
    in_dump("endc=on", "b1=-110")
    cnf("gnb1", "bw=25", "tx=40")
    l = item_line(LTE, "gnb1")
    if field(l, "bw") != "25" or field(l, "tx") != "40":
        raise Fail("gnb1 bw=25 tx=40, not in its line: %s" % l)
    in_dump("gnb1 bw=25", "gnb1 tx=40")
    each("refusals of gnbs=1", REFUSED_ENDC, refused_with_exit_1)
    print("      gnbs=1: ue1 up at gnb1, off and on by endc= and b1=, gnb1 "
          "set, %d refusals" % len(REFUSED_ENDC))


def lte_again():
    """The lte made, its ues registered: at the start, and again after a step
    that fails, for the steps after it."""
    clean(LTE)
    must(cli("add", "lte", LTE, "enbs=2", "pdns=2", "ues=2"), "add lte")
    registered("ue1")
    registered("ue2")


def sub_lte_keys():
    try:
        lte_again()
        steps(t_lte, t_enb, t_pdn, t_usim, t_refusals, t_endc,
              ("del", lambda: delete(LTE)), mend=lte_again)
    finally:
        clean(LTE)


if __name__ == "__main__":
    run("lte, the keys no other test sets", sub_lte_keys)
