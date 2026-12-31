#!/usr/bin/env python3
"""sub_sat_link - a sat between containers: a gateway host on the lan of
gw1, a host on the lan of each terminal st1 and st2, one subnet across the
satellite. The round trips are read packet by packet:

  logon      both terminals logged on, cnf show says so
  rtt        four hops of 125 ms, the return superframe and the forward
             frame: 495 to 600 ms
  star       st1 to st2 through the gateway, eight hops: 990 to 1200 ms
  mesh       topology=mesh, st1 to st2 straight, four hops: 495 to 620 ms,
             counted in mesh_ok of st2; topology=star again
  modcod     clear sky, 20 dB each link, 16.99 dB end to end: 32APSK-9/10
             forward, waveform 12 return
  fade       fade_down=8 on st2: 11.36 dB, 16APSK-4/5 once its SAC is in,
             no loss after
  outage     fade_down=25 on st2: below QPSK-1/4, every reply lost and
             counted in fwd_lost; fade_down=0 brings it back
  delay      delay=250 on every station: 995 to 1110 ms
  regen      rtn_wf=3, fwd_mode=bbframe rtn_mode=bbframe, fade_up=30 on
             st1: its bursts lost at the satellite and counted in rtn_lost;
             back to transparent, the first alpdu cut in fragments thrown
             away by its sequence number (TS 103 179 7.2) and counted in
             reassembly_lost, none with rle_crc=on; no loss after
  aloha      st1 on a Slotted Aloha carrier of 4 MHz: pings go, acked
  scpc       st1 on an scpc carrier of its own: pings go, its modcod set
             by the c/n the gateway measures
  refusals   keys of the wrong scope, values out of range, sides it has
             not: each refused with its reason, by the client or the sat
  dump       dump commands rebuilds it: add, plug and cnf lines
  web        the panel: a setting and a show through /ctl/cnf-sat, the
             answers on the websocket of the page
  isl        a second sat, two gateways, its terminal in the spot of gw2
             reached over the inter satellite link: 20 ms each way more
  kerr       no KERR of the sat code in the syslog but its refusals: a
             bound crossed or a fault fails the sub

A step that fails is told with its last commands, the sat made again for
the steps after it; every failure listed at the end.

    ./sub_sat_link.py [net] [peer]          defaults: nemo mito
"""
import json
import time
from sublib import *

SAT, SAT2 = "tisubSs", "tisubSi"
G, T1, T2 = "tisubSg", "tisubS1", "tisubS2"
H, T3 = "tisubSh", "tisubS3"
LG, L1, L2, LH, L3 = "tisubSlg", "tisubSl1", "tisubSl2", "tisubSlh", "tisubSl3"
IP = {G: "10.65.0.1", T1: "10.65.0.11", T2: "10.65.0.12",
      H: "10.66.0.1", T3: "10.66.0.13"}
ALL = (G, T1, T2, H, T3, SAT, SAT2)


def cnf(sat, *words):
    must(cli("cnf", sat, *words), "cnf %s %s" % (sat, " ".join(words)))


def st_line(st, sat=SAT):
    return item_line(sat, st)


def logged(st, sat=SAT, secs=10):
    sat_logged(sat, st, secs)


def rtts(src, dst, count, interval=0.2):
    return rtt_list(src, IP[dst], count, interval)


def pair(a, b):
    static_arp(a, IP[a], b, IP[b])


def t_logon():
    logged("st1")
    logged("st2")
    print("      %s" % st_line("st1"))


def t_rtt():
    vals = rtts(T1, G, 20)
    print("      st1 to gw1: %d replies, median %.0f ms, %.0f to %.0f"
          % (len(vals), median(vals) if vals else 0, min(vals or [0]),
             max(vals or [0])))
    if len(vals) < 19 or not 495 <= median(vals) <= 600 or max(vals) > 700:
        raise Fail("round trips not of four hops of 125 ms: %s" % vals)


def t_star():
    vals = rtts(T1, T2, 10)
    print("      star, st1 to st2 through gw1: median %.0f ms"
          % (median(vals) if vals else 0))
    if len(vals) < 9 or not 990 <= median(vals) <= 1200 or max(vals) > 1300:
        raise Fail("star round trips not of eight hops of 125 ms: %s" % vals)


def t_mesh():
    cnf(SAT, "topology=mesh")
    try:
        before = int(field(st_line("st2"), "mesh_ok"))
        vals = rtts(T1, T2, 10)
        after = int(field(st_line("st2"), "mesh_ok"))
        print("      mesh, st1 to st2 straight: median %.0f ms, mesh_ok %d to "
              "%d" % (median(vals) if vals else 0, before, after))
        if len(vals) < 9 or not 495 <= median(vals) <= 620 or \
           max(vals) > 720 or after <= before:
            raise Fail("mesh round trips not of four hops of 125 ms: %s, "
                       "mesh_ok %d to %d" % (vals, before, after))
        loss, avg = ping_stats(T1, IP[G], 5)
        if loss:
            raise Fail("mesh, st1 to gw1: %d%% loss" % loss)
    finally:
        cnf(SAT, "topology=star")
    if field(st_line("st2"), "mesh_ok") is not None:
        raise Fail("star again and show still gives mesh_ok")


def t_modcod():
    line = st_line("st1")
    if field(line, "modcod") != "32APSK-9/10" or \
       field(line, "wf") != "12:16QAM-5/6":
        raise Fail("clear sky st1 is not 32APSK-9/10 and waveform 12: %s"
                   % line)
    print("      clear sky: modcod %s, waveform %s" % (field(line, "modcod"),
                                                       field(line, "wf")))


def t_fade():
    cnf(SAT, "st2", "fade_down=8")
    time.sleep(3)
    line = st_line("st2")
    if field(line, "modcod") != "16APSK-4/5":
        raise Fail("fade_down=8: modcod %s, 16APSK-4/5 wanted: %s"
                   % (field(line, "modcod"), line))
    loss, avg = ping_stats(T2, IP[G], 10)
    print("      fade_down=8: %s, %d%% loss" % (field(line, "modcod"), loss))
    if loss:
        raise Fail("fade_down=8 at its modcod: %d%% loss" % loss)


def t_outage():
    cnf(SAT, "st2", "fade_down=25")
    time.sleep(2)
    before = int(field(st_line("st2"), "fwd_lost"))
    vals = rtts(T2, G, 10)
    after = int(field(st_line("st2"), "fwd_lost"))
    print("      fade_down=25: %d replies of 10, fwd_lost %d to %d"
          % (len(vals), before, after))
    if vals or after <= before:
        raise Fail("below QPSK-1/4: %d replies, fwd_lost %d to %d"
                   % (len(vals), before, after))
    cnf(SAT, "st2", "fade_down=0")
    time.sleep(3)
    loss, avg = ping_stats(T2, IP[G], 10)
    if loss:
        raise Fail("fade_down=0: %d%% loss" % loss)


def t_delay():
    cnf(SAT, "delay=250")
    vals = rtts(T1, G, 10)
    print("      delay=250: median %.0f ms" % (median(vals) if vals else 0))
    cnf(SAT, "delay=125")
    if len(vals) < 9 or not 995 <= median(vals) <= 1110:
        raise Fail("delay=250: round trips %s" % vals)


def reassembly_lost():
    return int(field(item_line(SAT, "sat"), "reassembly_lost"))


def regen_gap(crc):
    cnf(SAT, "rle_crc=%s" % crc, "fwd_mode=bbframe", "rtn_mode=bbframe")
    cnf(SAT, "st1", "fade_up=30")
    before = int(field(st_line("st1"), "rtn_lost"))
    vals = rtts(T1, G, 5)
    after = int(field(st_line("st1"), "rtn_lost"))
    r0 = reassembly_lost()
    cnf(SAT, "st1", "fade_up=0")
    cnf(SAT, "fwd_mode=transparent", "rtn_mode=transparent")
    if vals or after <= before:
        raise Fail("rle_crc=%s, bursts under the uplink threshold went "
                   "through: %d replies, rtn_lost %d to %d"
                   % (crc, len(vals), before, after))
    time.sleep(2)
    wf = field(st_line("st1"), "wf")
    first = rtts(T1, G, 1)
    r1 = reassembly_lost()
    loss, avg = ping_stats(T1, IP[G], 5)
    print("      rle_crc=%s, bbframe, fade_up=30: %d replies, rtn_lost %d to "
          "%d; transparent at wf %s: the first ping %s, reassembly_lost %d to "
          "%d, then %d%% loss" % (crc, len(vals), before, after, wf,
                                  "back" if first else "lost", r0, r1, loss))
    if crc == "off" and r1 != r0 + 1:
        raise Fail("rle_crc=off: not one alpdu thrown away by its sequence "
                   "number after the gap, reassembly_lost %d to %d" % (r0, r1))
    if crc == "on" and (r1 != r0 or not first):
        raise Fail("rle_crc=on: reassembly_lost %d to %d, the first ping %s"
                   % (r0, r1, "back" if first else "lost"))
    if loss:
        raise Fail("rle_crc=%s, transparent again: %d%% loss" % (crc, loss))


def t_regen():
    # waveform 3 alone: a ping of 98 bytes always in fragments; pings at
    # clear sky, once the waveform is at st1, give the gateway the sequence
    # of st1 before the gap
    cnf(SAT, "gw1", "rtn_wf=3")
    try:
        time.sleep(1)
        if len(rtts(T1, G, 3)) != 3:
            raise Fail("rtn_wf=3 at clear sky: st1 to gw1 lost pings")
        regen_gap("off")
        regen_gap("on")
    finally:
        cnf(SAT, "rle_crc=off")
        cnf(SAT, "gw1", "rtn_wf=3-22")


def t_aloha():
    cnf(SAT, "gw1", "aloha_bw=4000")
    cnf(SAT, "st1", "access=aloha")
    logged("st1")
    vals = rtts(T1, G, 10, 0.5)
    line = st_line("st1")
    print("      aloha: %d replies of 10, median %.0f ms, sa_ok %s"
          % (len(vals), median(vals) if vals else 0, field(line, "sa_ok")))
    cnf(SAT, "st1", "access=dama")
    logged("st1")
    if len(vals) < 8 or int(field(line, "sa_ok")) < 10:
        raise Fail("aloha: %d replies, %s" % (len(vals), line))


def t_scpc():
    cnf(SAT, "st1", "access=scpc")
    logged("st1")
    time.sleep(3)
    loss, avg = ping_stats(T1, IP[G], 10)
    line = st_line("st1")
    print("      scpc: %d%% loss, round trip %s ms, %s" %
          (loss, avg, field(line, "scpc_modcod")))
    cnf(SAT, "st1", "access=dama")
    logged("st1")
    if loss or field(line, "scpc_modcod") != "32APSK-9/10":
        raise Fail("scpc: %d%% loss, %s" % (loss, line))


REFUSED = (
    (("st1", "fwd_bw=36000"), 1, "fwd_bw is a setting of a gateway"),
    (("gw1", "cra=100"), 1, "cra is a setting of a terminal"),
    (("st1", "topology=mesh"), 1, "topology is a setting of the whole sat"),
    (("st1", "fwd_mode=ip"), 1, "fwd_mode is a setting of a gateway"),
    (("st3", "cra=100"), 1, "st3: not gw1..gw1 or st1..st2"),
    (("gw1", "fwd_ro=0.5"), 1, "fwd_ro=0.5: a number 0.05..0.35"),
    (("fade_down=tri:0:3",), 1, "a fade is"),
    (("gw1", "rtn_mode=regen"), 1, "one of transparent bbframe ip"),
    (("mode=regenerative",), 2, "not a setting cloonix knows"),
    (("topology=ring",), 1, "one of star mesh"),
    (("st29", "cra=100"), 1, "st29: not gw1..gw1 or st1..st2"),
    (("A2B", "delay=100"), 1, "a sat, A2B and B2A are of an a2b"),
    (("st1", "spot=2"), 1, "spot=2: spots 1..1, one per gateway"),
    (("gw1", "aloha_bw=48000"), 1, "aloha_bw is a part of rtn_bw"),
    (("bogus=1",), 2, "not a setting cloonix knows"),
    (("st1", "fade_down=/no/such/file"), 2, "No such file"),
)


def t_refusals():
    for words, code, said in REFUSED:
        r = cli("cnf", SAT, *words)
        got = (r.stdout + r.stderr).strip()
        if r.returncode != code or said not in got:
            raise Fail("cnf %s %s: exit %d, %r wanted with exit %d:\n%s"
                       % (SAT, " ".join(words), r.returncode, said, code, got))
        line = next((l for l in got.splitlines() if said in l),
                    got.splitlines()[0])
        print("      %s refused: %s" % (" ".join(words),
                                        line.strip().replace("reason: ", "")[:90]))
    r = cli("plug", SAT, "st3", L3)
    got = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or "%s has no st3" % SAT not in got:
        raise Fail("plug %s st3: exit %d:\n%s" % (SAT, r.returncode, got))
    print("      plug st3 refused: %s"
          % [l for l in got.splitlines() if "has no st3" in l][0].strip())


def t_dump():
    d = must(cli("dump", "commands", quiet=True), "dump commands")
    for line in ("add sat %s gateways=1 terminals=2" % SAT,
                 "plug %s gw1 %s" % (SAT, LG), "plug %s st1 %s" % (SAT, L1),
                 "cnf %s gw1 aloha_bw=4000" % SAT, "cnf %s st1 access=dama" % SAT,
                 "cnf %s delay=125" % SAT,
                 "cnf %s fwd_mode=transparent" % SAT,
                 "cnf %s rtn_mode=transparent" % SAT,
                 "cnf %s topology=star" % SAT):
        if line not in d:
            raise Fail("dump commands lacks %r:\n%s" % (line, d))
    if "fade_down=8" in d:
        raise Fail("dump commands kept fade_down=8 after fade_down=0")
    print("      dump commands gives the add, the plugs and the settings")


def answers(ws, secs):
    return [m for m in ws.read(secs) if m.get("type") == "sat_answer"]


def t_web():
    w = Web()
    origin = "https://" + w.host
    ws = w.ws("/topo")
    try:
        ws.read(2)
        st, _ = w.request("POST", "/ctl/cnf-sat",
                          json.dumps({"name": SAT, "cmd": "st1 cra=2000"}),
                          origin)
        got = answers(ws, 10)
        if st != 200 or not any(m.get("ok") == 1 and m.get("txt") == SAT
                                for m in got):
            raise Fail("st1 cra=2000 from the panel: %d %s" % (st, got))
        st, _ = w.request("POST", "/ctl/cnf-sat",
                          json.dumps({"name": SAT, "cmd": "show"}), origin)
        got = answers(ws, 10)
        if st != 200 or not any(m.get("ok") == 1 and
                                m.get("txt", "").startswith("sat %s " % SAT)
                                for m in got):
            raise Fail("show from the panel: %d %s" % (st, got))
        st, _ = w.request("POST", "/ctl/cnf-sat",
                          json.dumps({"name": SAT, "cmd": "st1 fade_down=rain",
                                      "txt": "0 0\n10 3\nloop\n"}), origin)
        got = answers(ws, 10)
        if st != 200 or not any(m.get("ok") == 1 for m in got):
            raise Fail("a fade file from the panel: %d %s" % (st, got))
        cnf(SAT, "st1", "fade_down=0")
        if "cnf %s st1 cra=2000" % SAT not in \
           must(cli("dump", "commands", quiet=True), "dump commands"):
            raise Fail("dump commands lacks the cra of the panel")
        print("      the panel set cra=2000, a fade file, and got the state")
    finally:
        ws.close()


def t_isl():
    must(cli("add", "sat", SAT2, "gateways=2", "terminals=1"), "add sat")
    must(cli("plug", SAT2, "gw2", LH), "plug gw2")
    must(cli("plug", SAT2, "st1", L3), "plug st1")
    cnf(SAT2, "st1", "spot=2")
    cnf(SAT2, "gw2", "isl=on")
    cnf(SAT2, "isl_delay=20")
    logged("st1", SAT2)
    line = st_line("st1", SAT2)
    if field(line, "spot") != "2":
        raise Fail("st1 of %s not in spot 2: %s" % (SAT2, line))
    vals = rtts(T3, H, 10)
    print("      over the inter satellite link: median %.0f ms"
          % (median(vals) if vals else 0))
    if len(vals) < 9 or not 535 <= median(vals) <= 640:
        raise Fail("round trips over the isl: %s" % vals)


def sat_up():
    """The sat made, its sides plugged: at the start, and again after a step
    that fails, for the steps after it."""
    clean(SAT, SAT2)
    must(cli("add", "sat", SAT, "gateways=1", "terminals=2"), "add sat")
    for side, lan in (("gw1", LG), ("st1", L1), ("st2", L2)):
        must(cli("plug", SAT, side, lan), "plug %s %s" % (SAT, side))


def sat_again():
    sat_up()
    for st in ("st1", "st2"):
        logged(st, secs=60)


def t_del():
    for n in ALL:
        delete(n)


def sub_sat_link():
    clean(*ALL)
    mark = ti.syslog_mark()
    try:
        for n in (G, T1, T2, H, T3):
            add_cnt(n, "s")
        for n, lan in ((G, LG), (T1, L1), (T2, L2), (H, LH), (T3, L3)):
            must(cli("plug", n, "eth0", lan), "plug %s" % n)
        sat_up()
        for n in (G, T1, T2, H, T3):
            wait_answer(n)
            address(n, 0, IP[n] + "/24")
        pair(T1, G)
        pair(T2, G)
        pair(T1, T2)
        pair(T3, H)
        steps(t_logon, t_rtt, t_star, t_mesh, t_modcod, t_fade, t_outage,
              t_delay, t_regen, t_aloha, t_scpc, t_refusals, t_dump, t_web,
              t_isl,
              ("kerr", lambda: item_kerr_none(mark, "sub_sat_link", "sat")),
              t_del, mend=sat_again)
    finally:
        clean(*ALL)


if __name__ == "__main__":
    run("sat, a satellite system", sub_sat_link)
