#!/usr/bin/env python3
"""sub_sat_system - the regeneration, the carriers, the dama, the qos and the
capture of a sat, between containers: a gateway host on the lan of gw1, a
host on the lan of st1 and of st2, one subnet across the satellite. Packet
by packet:

  ip         rtn_mode=ip: st1 to st2 switched on board, four hops, 495 to
             700 ms, counted in obp_frames; st1 to gw1 by the feeder;
             fwd_mode=ip: gw1 to st1 decoded on board; transparent again:
             st1 to st2 through the gateway, 990 to 1200 ms
  stats      the counters of the process, a2b/<sat>.stats: 20 echoes are 40
             frames in and 40 out, none lost; its test points
  vcm        vcm=4:50:ef dscp=on on gw1: echoes of dscp EF on the vcm
             carrier, counted in vcm_bbframes, the others not; dscp=off
             default_pcp=5: every frame of no tag is ef, on it
  groups     two carrier groups of 50%, st2 in group 2: both terminals
             ping; a group with no share refused
  power      power=off on st2: off, its logoff in the events of the dama,
             no echo; power=on: logged on again, echoes
  min_cn     fwd_mc=28 alone, fade_down=8 on st2: under 32APSK-9/10, the
             echoes lost and counted in fwd_lost; min_cn=5: decoded
  inject     rbdc_inject=20000 on st1: a request of the dama for it, in
             the events
  simu       dama_simu=20:..., 20 simulated terminals, st1 at its cra;
             show events: their logons and requests; a trace file
             replayed: its terminals logged on, one logged off; the events
             read back as a trace; off
  qos        fifo, pcp_map, default_pcp, dscp of st1 shown, in dump
             commands, st1 pinging; fifo= its sizes alone, the frames
             waiting in queued=; their defaults again
  sky        cnf sniff=on: capture=on, in dump commands, the sat drawn
             captured; cli sniff of the sat: a pcap of link 147, records
             of the cloonix sat header, BBFrames, bursts and signalling;
             sniff=off
  web        the satellite captured from the page, its webshark started,
             rows of link 147 on its websocket; sniff off closes its
             webshark; show events through the panel
  refusals   values of the new keys out of range, scopes, files
  full       a second sat of 4 gateways and 28 terminals, a helper of 32
             taps: all its parts shown, its 28 terminals logged on, deleted
  kerr       no KERR of the sat code in the syslog but its refusals: a
             bound crossed or a fault fails the sub

A step that fails is told with its last commands, the sat made again for
the steps after it; every failure listed at the end.

    ./sub_sat_system.py [net] [peer]          defaults: nemo mito
"""
import json
import os
import re
import time
import flowprof
from sublib import *

SAT = "tisubOs"
G, T1, T2 = "tisubOg", "tisubO1", "tisubO2"
LG, L1, L2 = "tisubOlg", "tisubOl1", "tisubOl2"
IP = {G: "10.67.0.1", T1: "10.67.0.11", T2: "10.67.0.12"}
ALL = (G, T1, T2, SAT)
FULL = "tisubOf"
SKY = 32
TRACE = "/tmp/tisub_trace_%d" % os.getpid()


def cnf(*words):
    must(cli("cnf", SAT, *words), "cnf %s %s" % (SAT, " ".join(words)))


def line(who):
    return item_line(SAT, who)


def num(who, key, idx=0):
    v = field(line(who), key)
    if v is None:
        raise Fail("%s of %s shows no %s: %s" % (who, SAT, key, line(who)))
    return int(v.split(",")[idx])


def rtts(src, dst, count, interval=0.2, tos=None):
    return rtt_list(src, IP[dst], count, interval, tos)


def t_logon():
    sat_logged(SAT, "st1")
    sat_logged(SAT, "st2")
    print("      %s" % line("st1"))


def t_ip():
    cnf("rtn_mode=ip")
    before = num("gw1", "obp_frames")
    vals = rtts(T1, T2, 10)
    after = num("gw1", "obp_frames")
    print("      rtn_mode=ip, st1 to st2 on board: median %.0f ms, "
          "obp_frames %d to %d" % (median(vals), before, after))
    if len(vals) < 9 or not 495 <= median(vals) <= 700 or \
       max(vals) > 800 or after - before < 2 * len(vals):
        raise Fail("on-board switch: %s, obp_frames %d to %d"
                   % (vals, before, after))
    vals = no_loss(T1, IP[G], 10, "rtn_mode=ip, st1 to gw1 by the feeder", SAT)
    print("      st1 to gw1 by the feeder: median %.0f ms" % median(vals))
    cnf("fwd_mode=ip")
    vals = no_loss(G, IP[T1], 10, "fwd_mode=ip, gw1 to st1", SAT)
    print("      fwd_mode=ip, gw1 to st1: median %.0f ms" % median(vals))
    if not 495 <= median(vals) <= 700:
        raise Fail("fwd_mode=ip rtn_mode=ip, gw1 to st1: %s" % vals)
    cnf("fwd_mode=transparent", "rtn_mode=transparent")
    vals = rtts(T1, T2, 10)
    print("      transparent, st1 to st2 through gw1: median %.0f ms"
          % median(vals))
    if len(vals) < 9 or not 990 <= median(vals) <= 1200:
        raise Fail("transparent again, star: %s" % vals)


def t_stats():
    item = "a2b %s of %s" % (SAT, NET)
    time.sleep(1.5)
    before = flowprof.counts()[item]["sat"]
    no_loss(G, IP[T1], 20, "counted", SAT)
    time.sleep(1.5)
    after = flowprof.counts()[item]
    moved = [after["sat"][k] - before[k] for k in ("in", "out")]
    print("      20 echoes: %d frames in, %d out; %s"
          % (*moved, after["all"]))
    if min(moved) < 40 or after["all"]["lost"]:
        raise Fail("40 frames at least, none lost: %s, %s" % (moved, after))
    radio_points(SAT, "forward", "return", "terminals", "hops")


def t_vcm():
    cnf("gw1", "vcm=4:50:ef", "dscp=on")
    v0 = num("gw1", "vcm_bbframes")
    vals = rtts(G, T1, 10, tos="0xb8")
    v1 = num("gw1", "vcm_bbframes")
    no_loss(G, IP[T1], 10, "vcm, dscp 0", SAT)
    v2 = num("gw1", "vcm_bbframes")
    print("      vcm=4:50:ef dscp=on: %d echoes of EF, vcm_bbframes %d to %d, "
          "then %d after 10 of dscp 0" % (len(vals), v0, v1, v2))
    if len(vals) != 10 or v1 - v0 < 10 or v2 != v1:
        raise Fail("vcm: %d echoes, vcm_bbframes %d %d %d"
                   % (len(vals), v0, v1, v2))
    cnf("gw1", "dscp=off", "default_pcp=5")
    no_loss(G, IP[T1], 10, "default_pcp=5", SAT)
    v3 = num("gw1", "vcm_bbframes")
    print("      default_pcp=5: vcm_bbframes %d to %d" % (v2, v3))
    if v3 - v2 < 10:
        raise Fail("default_pcp=5: vcm_bbframes %d to %d" % (v2, v3))
    cnf("gw1", "vcm=off", "default_pcp=0")
    if field(line("gw1"), "vcm") is not None:
        raise Fail("vcm=off and show still gives vcm: %s" % line("gw1"))


def t_groups():
    cnf("gw1", "fwd_groups=50,50", "rtn_groups=50,50")
    cnf("st2", "group=2")
    sat_logged(SAT, "st2")
    if field(line("st2"), "group") != "2" or \
       field(line("gw1"), "fwd_groups") != "50,50,0,0":
        raise Fail("groups: %s\n%s" % (line("gw1"), line("st2")))
    no_loss(T2, IP[G], 10, "st2 in group 2", SAT)
    no_loss(T1, IP[G], 10, "st1 in group 1", SAT)
    r = cli("cnf", SAT, "st1", "group=3")
    said = (r.stdout + r.stderr).strip()
    if r.returncode != 1 or "gives group 3 no forward share" not in said:
        raise Fail("group=3 with no share: exit %d %s" % (r.returncode, said))
    cnf("st2", "group=1")
    cnf("gw1", "fwd_groups=100", "rtn_groups=100")
    print("      st2 in group 2 of 50%, both ping; group 3 refused")


def events():
    out = must(cli("cnf", SAT, "show", "events", quiet=True),
               "cnf %s show events" % SAT)
    if not out.startswith("# events of the dama of sat %s" % SAT):
        raise Fail("show events: %s" % out[:200])
    return out


def t_power():
    cnf("st2", "power=off")
    time.sleep(2)
    if " off " not in line("st2"):
        raise Fail("power=off: %s" % line("st2"))
    vals = rtts(G, T2, 5)
    if vals:
        raise Fail("power=off and %d echoes" % len(vals))
    if not re.search(r"^SF\d+ LOGOFF st2$", events(), re.M):
        raise Fail("power=off: no LOGOFF st2 in the events")
    cnf("st2", "power=on")
    sat_logged(SAT, "st2", 15)
    time.sleep(2)
    no_loss(G, IP[T2], 5, "power=on", SAT)
    print("      power=off: off, LOGOFF st2, no echo; power=on: logged, "
          "echoes")


def t_mincn():
    cnf("gw1", "fwd_mc=28")
    cnf("st2", "fade_down=8")
    time.sleep(3)
    before = num("st2", "fwd_lost")
    vals = rtts(G, T2, 5)
    after = num("st2", "fwd_lost")
    print("      fwd_mc=28, fade_down=8: %d echoes, fwd_lost %d to %d"
          % (len(vals), before, after))
    if vals or after <= before:
        raise Fail("under the threshold of 32APSK-9/10: %d echoes, fwd_lost "
                   "%d to %d" % (len(vals), before, after))
    cnf("st2", "min_cn=5")
    time.sleep(2)
    no_loss(G, IP[T2], 10, "min_cn=5", SAT)
    if field(line("st2"), "min_cn") != "5":
        raise Fail("min_cn=5 not shown: %s" % line("st2"))
    cnf("st2", "min_cn=acm", "fade_down=0")
    cnf("gw1", "fwd_mc=1-28")
    time.sleep(3)
    no_loss(G, IP[T2], 5, "acm again", SAT)
    print("      min_cn=5: decoded at 11.4 dB, acm again")


def t_inject():
    cnf("st1", "rbdc=100000", "rbdc_inject=20000")
    ev = events()
    cnf("st1", "rbdc=0", "rbdc_inject=0")
    if not re.search(r"^SF\d+ CR st1 cr=20000 type=1$", ev, re.M):
        raise Fail("rbdc_inject=20000: no request of st1 in the events\n%s"
                   % ev[-600:])
    print("      rbdc_inject=20000: a request of 20000 kb/s for st1 in the "
          "events of the dama")


def t_simu():
    cnf("gw1", "dama_simu=20:100:2000:0:1500:500")
    time.sleep(2)
    gw = line("gw1")
    if field(gw, "simulated") != "20" or \
       field(gw, "dama_simu") != "20:100:2000:0:1500:500":
        raise Fail("dama_simu random: %s" % gw)
    no_loss(T1, IP[G], 10, "st1 with 20 simulated terminals", SAT)
    ev = events()
    ids = set(int(m) for m in re.findall(r"^SF\d+ LOGON st(\d+) ", ev, re.M))
    crs = re.findall(r"^SF\d+ CR st(\d+) cr=\d+ type=1$", ev, re.M)
    if not set(range(33, 53)) <= ids or not any(int(c) >= 33 for c in crs):
        raise Fail("events: logons %s, requests %s\n%s"
                   % (sorted(ids), crs[:10], ev[:600]))
    print("      dama_simu=20:...: 20 simulated, st1 at its cra, their "
          "logons and requests in the events")
    with open(TRACE, "w") as f:
        f.write("# two terminals, the second leaves\n"
                "SF0 LOGON st100 rt=100 rbdc=2000 vbdc=0\n"
                "SF0 LOGON st101 rt=100 rbdc=2000 vbdc=0\n"
                "SF1 CR st100 cr=1500 type=1\n"
                "SF1 CR st101 cr=200 type=0\n"
                "SF20 LOGOFF st101\n")
    cnf("gw1", "dama_simu=%s" % TRACE)
    time.sleep(2)
    gw = line("gw1")
    ev = events()
    if field(gw, "simulated") != "1" or field(gw, "dama_simu") != TRACE or \
       not re.search(r"^SF\d+ LOGOFF st101$", ev, re.M):
        raise Fail("dama_simu=%s: %s\n%s" % (TRACE, gw, ev[-600:]))
    if "cnf %s gw1 dama_simu=%s" % (SAT, TRACE) not in \
       must(cli("dump", "commands", quiet=True), "dump commands"):
        raise Fail("dump commands lacks the trace of gw1")
    print("      a trace file: st100 on, st101 on then off")
    with open(TRACE, "w") as f:
        f.write(ev + "\n")
    cnf("gw1", "dama_simu=%s" % TRACE)
    cnf("gw1", "dama_simu=off")
    if field(line("gw1"), "simulated") is not None:
        raise Fail("dama_simu=off: %s" % line("gw1"))
    print("      the events read back as a trace, off")


QOS = ("fifo=50,50,50,50,500", "pcp_map=nm,ef,sig,af,be,be,be,be",
       "default_pcp=2", "dscp=on")
QOS_DEFAULT = ("fifo=1000,3000,1000,2000,6000",
               "pcp_map=be,be,af,af,af,ef,sig,nm", "default_pcp=0", "dscp=off")


def t_qos():
    cnf("st1", *QOS)
    st = line("st1")
    for kv in QOS:
        if " %s" % kv not in st:
            raise Fail("st1 does not show %s: %s" % (kv, st))
    if st.count(" fifo=") != 1 or field(st, "queued") is None or \
       field(line("gw1"), "queued") is None:
        raise Fail("fifo= once, the sizes, and queued= wanted: %s" % st)
    d = must(cli("dump", "commands", quiet=True), "dump commands")
    for kv in QOS:
        if "cnf %s st1 %s" % (SAT, kv) not in d:
            raise Fail("dump commands lacks st1 %s" % kv)
    no_loss(T1, IP[G], 10, "st1 in the class sig", SAT)
    cnf("st1", *QOS_DEFAULT)
    st = line("st1")
    if any(" %s" % kv in st for kv in QOS):
        raise Fail("st1 back to its defaults still shows them: %s" % st)
    print("      fifo, pcp_map, default_pcp, dscp shown and dumped")


def sky_up(on, secs=15):
    end = time.time() + secs
    want = "capture=%s" % ("on" if on else "off")
    while want not in item_state(SAT).splitlines()[0]:
        if time.time() > end:
            raise Fail("not %s in %d s: %s" % (want, secs,
                                               item_state(SAT).splitlines()[0]))
        time.sleep(0.2)


def drawn_captured(want, secs=15):
    end = time.time() + secs
    while True:
        topo = json.loads(Web().websocket("/topo"))
        got = [e.get("sky") for e in topo.get("endp", [])
               if e.get("name") == SAT]
        if got == [want]:
            return
        if time.time() > end:
            raise Fail("the sat of the canvas has sky %s, %d wanted"
                       % (got, want))
        time.sleep(0.2)


def t_sky():
    cnf("sniff=on")
    sky_up(True)
    if "cnf %s sniff=on" % SAT not in \
       must(cli("dump", "commands", quiet=True), "dump commands"):
        raise Fail("dump commands lacks cnf %s sniff=on" % SAT)
    drawn_captured(1)
    sky_records(SAT, SKY, 147, 0xC5, {1, 2, 5},
                lambda: rtts(T1, G, 5))
    cnf("sniff=off")
    sky_up(False)
    drawn_captured(0)


def t_web():
    w = Web()
    origin = "https://" + w.host
    sock = "sock_%s_%d" % (SAT, SKY)

    def post(route, body, want=200):
        st, out = w.request("POST", "/ctl/" + route, json.dumps(body), origin)
        if st != want:
            raise Fail("POST /ctl/%s %s: %d, wanted %d %s"
                       % (route, json.dumps(body), st, want, out.strip()))
        return out

    def get(route):
        st, out = w.request("GET", "/ctl/" + route, None, origin)
        if st != 200:
            raise Fail("GET /ctl/%s: %d %s" % (route, st, out.strip()))
        return out

    post("snf", {"name": SAT, "num": SKY, "on": 1})
    sky_up(True)
    post("wireshark-start", {"name": SAT, "num": SKY})
    if "started" not in get("start?sock=%s&snf_sock=%s_%d" % (sock, SAT,
                                                              SKY)):
        raise Fail("/ctl/start of %s: not started" % sock)
    r = Reader(w.ws("/ws-%s/ws" % sock))
    try:
        r.msg("the link of the sky", 20, "link", linktype=147)
        no_loss(T1, IP[G], 5, "st1 while its satellite is captured", SAT)
        expr = "sat.kind != 5"
        r.ws.send({"cmd": "filter", "expr": expr})
        r.wait("filter %s" % expr, 20, lambda: [
            a for a in r.replays if a.get("filter") == expr])
        with r.lock:
            m = [a for a in r.replays if a.get("filter") == expr][0]
        proto = m["cols"].index("Protocol")
        protos = set(p["cols"][proto] for p in m["packets"])
        if not {"DVB-S2", "DVB-RCS2"} <= protos or "SIG" in protos:
            raise Fail("filter %s on the sky: protocols %s"
                       % (expr, sorted(protos)))
        post("snf", {"name": SAT, "num": SKY, "on": 0})
        print("      from the page: captured, webshark rows %s, sniff off "
              "closed its webshark" % sorted(protos))
    finally:
        r.stop()
    if "none" not in get("stop?sock=%s" % sock):
        raise Fail("sniff off left the webshark %s running" % sock)
    sky_up(False)
    ws = w.ws("/topo")
    try:
        ws.read(2)
        post("cnf-sat", {"name": SAT, "cmd": "show events"})
        got = [m for m in ws.read(10) if m.get("type") == "sat_answer"]
        if not any(m.get("ok") == 1 and m.get("txt", "").startswith(
                "# events of the dama of sat %s" % SAT) for m in got):
            raise Fail("show events from the panel: %s" % got)
    finally:
        ws.close()
    print("      show events from the panel")


REFUSED = (
    (("st1", "vcm=4:50:ef"), 1, "vcm is a setting of a gateway"),
    (("gw1", "group=2"), 1, "group is a setting of a terminal"),
    (("gw1", "vcm=4:60:ef,7:50:be"), 1, "110% of the carrier, 100 at most"),
    (("gw1", "vcm=4:10:ef,5:10:ef"), 1, "the class ef twice"),
    (("gw1", "fwd_groups=80,40"), 1, "100 at most in all"),
    (("gw1", "dama_simu=2000:1:1:1:1:1"), 1, "off, <terminals 1..1000>"),
    (("gw1", "fwd_mc=0"), 1, "fwd_mc=0: ids 1..66"),
    (("gw1", "rtn_wf=1"), 1, "rtn_wf=1: ids 3..22"),
    (("st1", "min_cn=50"), 1, "acm or a number -10..40"),
    (("st1", "fifo=1,2"), 1, "5 sizes 1..100000"),
    (("st1", "pcp_map=be,be"), 1, "8 classes for pcp 0 to 7"),
    (("st1", "fifo_access=rbdc,rbdc"), 1, "5 of rbdc vbdc cra aloha"),
    (("st1", "power=maybe"), 1, "one of off on"),
    (("rle_crc=yes",), 1, "one of off on"),
    (("modcods=/no/such/table",), 2, "No such file"),
    (("gw1", "dama_simu=/no/such/trace"), 2, "No such file"),
)


def t_refusals():
    for words, code, said in REFUSED:
        r = cli("cnf", SAT, *words)
        got = (r.stdout + r.stderr).strip()
        if r.returncode != code or said not in got:
            raise Fail("cnf %s %s: exit %d, %r wanted with exit %d:\n%s"
                       % (SAT, " ".join(words), r.returncode, said, code, got))
    print("      %d settings refused, each with its reason" % len(REFUSED))


def t_full():
    must(cli("add", "sat", FULL, "gateways=4", "terminals=28"),
         "add sat %s gateways=4 terminals=28" % FULL)
    want = ["gw%d" % k for k in range(1, 5)] + \
           ["st%d" % k for k in range(1, 29)]
    end = time.time() + 30
    while True:
        parts = [l for l in item_state(FULL).splitlines()
                 if re.match(r"(gw|st)\d+ ", l)]
        logged = [l for l in parts if l.startswith("st") and " logged " in l]
        if len(logged) == 28:
            break
        if time.time() > end:
            raise Fail("%s: %d terminals of 28 logged on in 30 s:\n%s"
                       % (FULL, len(logged), "\n".join(parts)))
        time.sleep(0.2)
    if [l.split()[0] for l in parts] != want:
        raise Fail("%s shows %s" % (FULL, [l.split()[0] for l in parts]))
    delete(FULL)
    print("      %s: 4 gateways, 28 terminals logged on, deleted" % FULL)


def sat_up():
    """The sat made, its sides plugged: at the start, and again after a step
    that fails, for the steps after it."""
    clean(SAT, FULL)
    must(cli("add", "sat", SAT, "gateways=1", "terminals=2"), "add sat")
    for side, lan in (("gw1", LG), ("st1", L1), ("st2", L2)):
        must(cli("plug", SAT, side, lan), "plug %s %s" % (SAT, side))


def sat_again():
    sat_up()
    for st in ("st1", "st2"):
        sat_logged(SAT, st, 60)


def t_del():
    for n in ALL:
        delete(n)


def sub_sat_system():
    clean(*ALL, FULL)
    mark = ti.syslog_mark()
    try:
        for n in (G, T1, T2):
            add_cnt(n, "s")
        for n, lan in ((G, LG), (T1, L1), (T2, L2)):
            must(cli("plug", n, "eth0", lan), "plug %s" % n)
        sat_up()
        for n in (G, T1, T2):
            wait_answer(n)
            address(n, 0, IP[n] + "/24")
        for a, b in ((T1, G), (T2, G), (T1, T2)):
            static_arp(a, IP[a], b, IP[b])
        steps(t_logon, t_stats, t_ip, t_vcm, t_groups, t_power, t_mincn,
              t_inject, t_simu, t_qos, t_sky, t_web, t_refusals, t_full,
              ("kerr", lambda: item_kerr_none(mark, "sub_sat_system", "sat")),
              t_del, mend=sat_again)
    finally:
        clean(*ALL, FULL)
        if os.path.exists(TRACE):
            os.unlink(TRACE)


if __name__ == "__main__":
    run("sat, the system between containers", sub_sat_system)
