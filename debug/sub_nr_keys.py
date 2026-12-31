#!/usr/bin/env python3
"""sub_nr_keys - the keys of an nr no other test sets, on an nr of 2 cells,
2 dns and 2 ues and no guest:

  nr         ng_ms=7.5 scs=15 hyst=2.5 mcc=208 mnc=93 tac=4242 in one
             line: each in the line of the nr and in dump commands; its
             ues registered again at 15 kHz; scs=30 back
  gnb        gnb2 band=n1 bw=10 coreset=2: its band, its width, its 24 prbs
             at 30 kHz, the arfcn 428000 of n1, its fixed coreset, in its
             line and in dump commands; coreset=auto: no more fixed;
             gnb1 tdd=DSUUU band=n78, the pattern first: both in its line,
             arfcn 636666, in dump commands; band=n7: tdd=off
  slice      dn2 dnn=urllc sst=2 sd=000001 pool=10.45.0.7/16
             qos=5:tcp:8000-8100: each in its line; ue2 dn=2 sst=2,
             switched off and on: registered, its session up on dn2 with
             10.45.0.3, its second flow of 5qi 5, its slice in its line
  usim       ue1 suci=b supi=001010000000009 k= and opc= of its own, its
             usim following: switched off and on, registered again;
             usim_k= another key: no registration, the KERR of a failed
             authentication, the reject of the amf with its reason;
             usim_k=same: registered
  refusals   each value out of range refused with what it takes, a band
             narrower than the width of the same line; a line of a good key
             and a bad one refused whole, the good one not taken, not in
             dump commands
"""
import time
from sublib import *

NR = "tisub5k"
K = "000102030405060708090a0b0c0d0e0f"
OPC = "f0e0d0c0b0a090807060504030201000"
OTHER = "ffeeddccbbaa99887766554433221100"
NR_KEYS = (("ng_ms", "7.5"), ("scs", "15"), ("hyst", "2.5"), ("mcc", "208"),
           ("mnc", "93"), ("tac", "4242"))
REFUSED = (
    (("gnb1", "bw=60"), "bw=60: MHz of TS 38.101-1 and -2 within its "
                        "band"),
    (("gnb1", "band=n28", "bw=40"), "band=n28: a band without the width "
                                    "of the gnb: n28 30 MHz at most"),
    (("dn1", "dnn=%s" % ("x" * 32)), "dnn=%s: 1 to 31 letters, digits, dots "
                                     "and dashes" % ("x" * 32)),
    (("dn1", "sd=00000g"), "sd=00000g: none, or 6 hex digits"),
    (("dn1", "qos=1:sctp:1-2"), "qos=1:sctp:1-2: off, or <5qi 1-9>"),
    (("dn1", "bearer=1:udp:1-2"), "bearer: no such key of dn1"),
    (("ue1", "sst=256"), "sst=256: 1 to 255"),
    (("ue1", "suci=A"), "suci=A: null, a or b"),
    (("hyst=3", "ng_ms=2000"), "ng_ms=2000: ms 0..1000"),
)


def cnf(*words):
    must(cli("cnf", NR, *words), "cnf %s %s" % (NR, " ".join(words)))


def until(who, test, secs, what):
    end = time.time() + secs
    while True:
        l = item_line(NR, who)
        if test(l):
            return l
        if time.time() > end:
            raise Fail("%s: not in %d s: %s" % (what, secs, l))
        time.sleep(0.2)


def registered(who, secs=60):
    return until(who, lambda l: " registered " in l and
                 field(l, "session") == "up", secs,
                 "%s registered, its session up" % who)


def cycle(who):
    cnf(who, "power=off")
    until(who, lambda l: " power=off " in l, 10, "%s off" % who)
    cnf(who, "power=on")


def in_dump(*lines):
    body = dump_list()
    gone = [l for l in lines if "cnf %s %s" % (NR, l) not in body]
    if gone:
        raise Fail("dump commands lacks %s:\n%s"
                   % (", ".join("cnf %s %s" % (NR, l) for l in gone), body))


def t_nr():
    cnf(*["%s=%s" % kv for kv in NR_KEYS])
    l = item_line(NR, "nr")
    bad = [k for k, v in NR_KEYS if field(l, k) != v]
    if bad:
        raise Fail("the line of the nr, %s not as set: %s" % (bad, l))
    in_dump(*["%s=%s" % kv for kv in NR_KEYS])
    for who in ("ue1", "ue2"):
        registered(who)
    cnf("scs=30")
    for who in ("ue1", "ue2"):
        registered(who)
    print("      %d keys in the line of the nr and in dump commands, its ues "
          "registered again at 15 kHz, then at 30" % len(NR_KEYS))


def t_gnb():
    cnf("gnb2", "band=n1", "bw=10", "coreset=2")
    l = item_line(NR, "gnb2")
    want = {"band": "n1", "bw": "10", "prb": "24", "arfcn": "428000",
            "coreset_fix": "2"}
    bad = [k for k, v in want.items() if field(l, k) != v]
    if bad:
        raise Fail("gnb2, %s not as set: %s" % (bad, l))
    in_dump("gnb2 band=n1", "gnb2 bw=10", "gnb2 coreset=2")
    cnf("gnb2", "coreset=auto")
    l = item_line(NR, "gnb2")
    if field(l, "coreset_fix") is not None:
        raise Fail("gnb2 coreset=auto, still fixed: %s" % l)
    print("      gnb2 in n1 of 10 MHz: 24 prbs, arfcn 428000, its coreset "
          "fixed then auto")
    cnf("gnb1", "tdd=DSUUU", "band=n78")
    l = item_line(NR, "gnb1")
    want = {"band": "n78", "tdd": "DSUUU", "arfcn": "636666"}
    bad = [k for k, v in want.items() if field(l, k) != v]
    if bad:
        raise Fail("gnb1 tdd=DSUUU band=n78, %s not as set: %s" % (bad, l))
    in_dump("gnb1 tdd=DSUUU", "gnb1 band=n78")
    cnf("gnb1", "band=n7")
    if field(item_line(NR, "gnb1"), "tdd") != "off":
        raise Fail("gnb1 band=n7: tdd=off wanted: %s" % item_line(NR, "gnb1"))
    print("      gnb1 tdd=DSUUU band=n78: tdd in n78, arfcn 636666; band=n7: "
          "fdd")


def t_slice():
    cnf("dn2", "dnn=urllc", "sst=2", "sd=000001", "pool=10.45.0.7/16",
        "qos=5:tcp:8000-8100")
    l = item_line(NR, "dn2")
    want = {"dnn": "urllc", "sst": "2", "sd": "000001",
            "pool": "10.45.0.0/16", "qos": "5:tcp:8000-8100"}
    bad = [k for k, v in want.items() if field(l, k) != v]
    if bad:
        raise Fail("dn2, %s not as set: %s" % (bad, l))
    in_dump("dn2 dnn=urllc", "dn2 sst=2", "dn2 sd=000001",
            "dn2 pool=10.45.0.7/16", "dn2 qos=5:tcp:8000-8100")
    cnf("ue2", "dn=2", "sst=2")
    cycle("ue2")
    until("ue2", lambda l: " registered " in l and
          field(l, "session") == "up" and field(l, "dn") == "2" and
          field(l, "sst") == "2" and field(l, "ip") == "10.45.0.3" and
          field(l, "qos") == "5qi5", 60,
          "ue2 registered on dn2 of slice 2, its second flow of 5qi 5")
    print("      dn2 of slice 2: urllc, sd 000001, its pool cut to /16, its "
          "second flow; ue2 on it at 10.45.0.3 with its flow of 5qi 5")


def t_usim():
    mark = ti.syslog_mark()
    cnf("ue1", "suci=b", "supi=001010000000009", "k=%s" % K, "opc=%s" % OPC)
    cycle("ue1")
    l = registered("ue1")
    if field(l, "suci") != "b" or field(l, "supi") != "001010000000009":
        raise Fail("ue1 of suci b and its own supi: %s" % l)
    in_dump("ue1 suci=b", "ue1 supi=001010000000009", "ue1 k=%s" % K,
            "ue1 opc=%s" % OPC)
    cnf("ue1", "usim_k=%s" % OTHER)
    cycle("ue1")
    end = time.time() + 30
    said = (b"ue1: authentication failed, the mac of the network is not that "
            b"of its usim", b"ue1: the amf refuses it, an authentication "
            b"reject: the ue failed the authentication")
    while not all(w in ti.syslog_after(mark) for w in said):
        if time.time() > end:
            raise Fail("ue1 of a usim of another key: no KERR of its failed "
                       "authentication and of the reject of the amf in 30 s: "
                       "%s" % item_line(NR, "ue1"))
        time.sleep(0.2)
    l = item_line(NR, "ue1")
    if " registered " in l or " usim_k=set" not in l:
        raise Fail("ue1 of a usim of another key: %s" % l)
    cnf("ue1", "usim_k=same")
    cycle("ue1")
    l = registered("ue1")
    if " usim_k=set" in l:
        raise Fail("ue1 usim_k=same, still usim_k=set: %s" % l)
    print("      ue1: suci b, its own supi, k and opc, registered; a usim of "
          "another key refused; usim_k=same, registered")


def refused_with_exit_1(case):
    words, said = case
    r = cli("cnf", NR, *words)
    got = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or said not in got:
        raise Fail("cnf %s %s: exit %d, %r wanted with exit 1:\n%s"
                   % (NR, " ".join(words), r.returncode, said, got))


def t_refusals():
    hyst = field(item_line(NR, "nr"), "hyst")
    each("refusals", REFUSED, refused_with_exit_1)
    now = field(item_line(NR, "nr"), "hyst")
    if now != hyst:
        raise Fail("hyst=3 of a line refused taken: hyst=%s, %s before"
                   % (now, hyst))
    if "cnf %s hyst=3" % NR in dump_list():
        raise Fail("hyst=3 of a line refused in dump commands")
    print("      %d settings refused, each with its reason, a line whole"
          % len(REFUSED))


def nr_again():
    """The nr made, its ues registered: at the start, and again after a step
    that fails, for the steps after it."""
    clean(NR)
    must(cli("add", "nr", NR, "gnbs=2", "dns=2", "ues=2"), "add nr")
    registered("ue1")
    registered("ue2")


def sub_nr_keys():
    try:
        nr_again()
        steps(t_nr, t_gnb, t_slice, t_usim, t_refusals,
              ("del", lambda: delete(NR)), mend=nr_again)
    finally:
        clean(NR)


if __name__ == "__main__":
    run("nr, the keys no other test sets", sub_nr_keys)
