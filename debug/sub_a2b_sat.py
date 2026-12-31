#!/usr/bin/env python3
"""sub_a2b_sat - an a2b as a satellite link. Two hosts on one wire made of
two lans joined by an a2b, the round trips of a ping read packet by packet:

  profile    a file of times and delays played in a loop: the round trips
             follow its steps, 0 ms and 200 ms, two loops in the ping
  clock      the same file given to B2A a second later plays in step with
             A2B: the round trips are 0 or 400 ms, seldom 200, and dump
             commands gives both profile= lines; off brings the clean cable
  gain       esno= symrate= and gain= points: below QPSK 1/4 the link
             carries nothing for 2 s of its 8 s loop, the requests of that
             time wait in the queue and come back up to 2 s late
  request    damams=400: a ping a second waits 400 ms each time, a ping
             every 100 ms only for the grant of the first
  frames     framems=100: the round trips spread over a frame, none above
  bursts     loss=2000 burstms=300: the lost requests come in runs of
             several, loss=2000 alone in runs of one or two
  refusals   a profile the a2b cannot play is refused with its line, the one
             in place kept; a missing file is refused by the client
  web        the profile and the new keys from the panel of the canvas: the
             answer of the a2b comes back on the websocket of the page

    ./sub_a2b_sat.py [net] [peer]          defaults: nemo mito
"""
import json
import os
import re
import tempfile
import time
from sublib import *

A, B = "tisubGa", "tisubGb"
LAN_A, LAN_B = "tisubGla", "tisubGlb"
CABLE = "tisubGc"
IP_A, IP_B = "10.64.0.1", "10.64.0.2"
DIR = tempfile.mkdtemp(prefix="sub_a2b_sat_")

STEP = """# 0 ms for 2 s, 200 ms for 2 s, a loop of 4 s
0 delay=0
2 delay=0
2 delay=200
4 delay=200
"""

GAIN = """# a fade under QPSK 1/4 from 3 s to 5 s, a loop of 8 s
esno=10 symrate=1000
0 gain=0
3 gain=0
3 gain=-20
5 gain=-20
5 gain=0
8 gain=0
"""

BAD = (
    ("bad_last.prof", "0 delay=10\n", "cannot be 0"),
    ("bad_loss.prof", "0 delay=1\n1 loss=20000\n", "line 2: loss=20000"),
    ("bad_gain.prof", "0 gain=0\n5 gain=-3\n", "gain= needs esno= and symrate="),
    ("bad_key.prof", "0 delay=1\n\n# empty above\n4 speed=3\n",
     "line 4: speed= is not a key"),
)


def prof(name, text):
    path = os.path.join(DIR, name)
    with open(path, "w") as f:
        f.write(text)
    return path


def cnf(way, setting):
    must(cli("cnf", CABLE, way, setting), "cnf %s %s %s" % (CABLE, way, setting))


def rtts(count, interval, wait=3):
    """{icmp_seq: rtt ms} of a ping A -> B, late replies included."""
    out = ssh(A, "ping -c %d -i %s -W %d %s" % (count, interval, wait, IP_B),
              check=False, timeout=count * float(interval) + 60)
    got = {}
    for m in re.finditer(r"icmp_seq=(\d+) .*?time=([\d.]+) ms", out):
        got[int(m.group(1))] = float(m.group(2))
    if not got:
        raise Fail("ping %s -> %s: no reply at all:\n%s" % (A, IP_B, out[-600:]))
    return got


def share(vals, lo, hi):
    return sum(1 for v in vals if lo <= v < hi) / float(len(vals))


def runs(got, count):
    """lost requests (seq 1..count with no reply) and their runs."""
    lost, nb, prev = 0, 0, False
    for seq in range(1, count + 1):
        miss = seq not in got
        lost += miss
        nb += miss and not prev
        prev = miss
    return lost, nb


def dump():
    return must(cli("dump", "commands", quiet=True), "dump commands")


def clean_cable():
    for way in ("A2B", "B2A"):
        cli("cnf", CABLE, way, "profile=off", quiet=True)
        for k in ("delay", "loss", "burstms", "framems", "damams"):
            cli("cnf", CABLE, way, "%s=0" % k, quiet=True)


def t_profile():
    step = prof("step.prof", STEP)
    cnf("A2B", "profile=%s" % step)
    got = rtts(160, 0.05)
    vals = [got[k] for k in sorted(got)]
    low, high = share(vals, 0, 60), share(vals, 170, 300)
    ups = sum(1 for a, b in zip(vals, vals[1:]) if a < 60 and b >= 170)
    print("      step profile on A2B: %d replies, %.0f%% near 0 ms, %.0f%% near "
          "200 ms, %d rises" % (len(vals), 100 * low, 100 * high, ups))
    if low < 0.3 or high < 0.3:
        raise Fail("the round trips do not follow the profile: %.0f%% near 0, "
                   "%.0f%% near 200 ms, 30%% at least each" % (100 * low,
                                                               100 * high))
    if ups < 1:
        raise Fail("the profile did not loop: no rise from 0 to 200 ms in 8 s")


def t_clock():
    step = os.path.join(DIR, "step.prof")
    time.sleep(1)
    cnf("B2A", "profile=%s" % step)
    got = rtts(160, 0.05)
    vals = list(got.values())
    low, mid, high = (share(vals, 0, 60), share(vals, 100, 300),
                      share(vals, 350, 520))
    print("      the same profile on B2A: %.0f%% near 0 ms, %.0f%% near 200, "
          "%.0f%% near 400" % (100 * low, 100 * mid, 100 * high))
    if low < 0.2 or high < 0.2 or mid > 0.3:
        raise Fail("the two profiles do not play in step: %.0f%% near 0, %.0f%% "
                   "near 200, %.0f%% near 400 ms" % (100 * low, 100 * mid,
                                                     100 * high))
    d = dump()
    for way in ("A2B", "B2A"):
        line = "cnf %s %s profile=%s" % (CABLE, way, step)
        if line not in d:
            raise Fail("dump commands lacks %r:\n%s" % (line, d))
    print("      dump commands gives both profiles")
    cnf("A2B", "profile=off")
    cnf("B2A", "profile=off")
    if "profile=" in dump():
        raise Fail("dump commands names a profile after profile=off")
    loss, avg = ping_stats(A, IP_B, 10)
    if loss or avg is None or avg > 60:
        raise Fail("after profile=off: %d%% loss, round trip %s ms" % (loss, avg))
    print("      profiles off: round trip %.1f ms" % avg)


def t_gain():
    cnf("A2B", "profile=%s" % prof("gain.prof", GAIN))
    got = rtts(100, 0.1, wait=5)
    vals = list(got.values())
    late = [v for v in vals if v > 1000]
    print("      fade profile: %d replies, %d under 100 ms, %d late, the latest "
          "%.0f ms" % (len(vals), sum(1 for v in vals if v < 100), len(late),
                       max(vals)))
    if share(vals, 0, 100) < 0.5:
        raise Fail("outside the fade the round trips are not short: %s"
                   % sorted(vals)[:10])
    if len(late) < 3 or max(vals) > 2600:
        raise Fail("the fade did not hold the requests up to 2 s: %d late, the "
                   "latest %.0f ms" % (len(late), max(vals)))
    cnf("A2B", "profile=off")


def t_request():
    cnf("A2B", "damams=400")
    idle = sorted(rtts(5, 1).values())
    print("      damams=400, a ping a second: %s ms"
          % " ".join("%.0f" % v for v in idle))
    # an arp or an ipv6 frame just before a ping has asked for its grant
    if idle[1] < 380 or idle[-1] > 700:
        raise Fail("an idle direction did not wait 400 ms for its grant: %s"
                   % idle)
    for _ in range(2):
        time.sleep(1)
        got = rtts(30, 0.1)
        busy = [got[k] for k in sorted(got)]
        if busy[0] >= 380:
            break
    med = sorted(busy)[len(busy) // 2]
    print("      a ping every 100 ms: the first %.0f ms, the median %.0f ms"
          % (busy[0], med))
    if busy[0] < 380:
        raise Fail("the first ping after 1 s idle did not wait for its grant: "
                   "%.0f ms" % busy[0])
    if med > 100:
        raise Fail("a busy direction kept waiting: median %.0f ms" % med)
    cnf("A2B", "damams=0")


def t_frames():
    cnf("A2B", "framems=100")
    vals = list(rtts(100, 0.023).values())
    print("      framems=100: round trips from %.1f to %.1f ms"
          % (min(vals), max(vals)))
    if min(vals) > 40 or max(vals) < 60 or max(vals) > 160:
        raise Fail("the round trips do not spread over a frame of 100 ms: "
                   "%.1f to %.1f ms" % (min(vals), max(vals)))
    cnf("A2B", "framems=0")


def t_bursts():
    cnf("A2B", "loss=2000")
    cnf("A2B", "burstms=300")
    if "cnf %s A2B burstms=300" % CABLE not in dump():
        raise Fail("dump commands lacks burstms=300")
    got = rtts(1000, 0.02, wait=2)
    lost, nb = runs(got, 1000)
    print("      loss=2000 burstms=300: %d of 1000 lost in %d runs, %.1f a run"
          % (lost, nb, lost / float(max(nb, 1))))
    if lost < 50 or lost > 400 or lost < 4 * nb:
        raise Fail("losses not in bursts: %d lost in %d runs" % (lost, nb))
    cnf("A2B", "burstms=0")
    got = rtts(1000, 0.02, wait=2)
    lost, nb = runs(got, 1000)
    print("      loss=2000 alone: %d of 1000 lost in %d runs, %.1f a run"
          % (lost, nb, lost / float(max(nb, 1))))
    if lost < 120 or lost > 280 or lost > 2.5 * nb:
        raise Fail("independent losses: %d lost in %d runs" % (lost, nb))
    cnf("A2B", "loss=0")
    if "burstms=" in dump():
        raise Fail("dump commands names a burstms once it is 0")


def t_refusals():
    keep = prof("keep.prof", "0 delay=10\n1 delay=10\n")
    cnf("A2B", "profile=%s" % keep)
    def refused(case):
        name, text, words = case
        r = cli("cnf", CABLE, "A2B", "profile=%s" % prof(name, text))
        said = (r.stdout + r.stderr).strip()
        if r.returncode != 1 or words not in said:
            raise Fail("profile %s: exit %d, %r wanted with exit 1:\n%s"
                       % (name, r.returncode, words, said))
        line = next((l for l in said.splitlines() if words in l),
                    said.splitlines()[0])
        print("      %s refused: %s"
              % (name, line.strip().replace("reason: ", "")[:110]))
    each("profiles refused", BAD, refused)
    if "profile=%s" % keep not in dump():
        raise Fail("a refused profile took the place of the one in force")
    r = cli("cnf", CABLE, "A2B", "profile=%s" % os.path.join(DIR, "none.prof"))
    if r.returncode != 2 or "No such file" not in r.stdout + r.stderr:
        raise Fail("a missing profile file: exit %d\n%s"
                   % (r.returncode, r.stdout + r.stderr))
    cnf("A2B", "profile=off")


def answers(ws, secs):
    return [m for m in ws.read(secs) if m.get("type") == "a2b_answer"]


def t_web():
    w = Web()
    origin = "https://" + w.host
    ws = w.ws("/topo")
    try:
        ws.read(2)
        body = json.dumps({"name": CABLE, "dir": 0, "file": "web.prof",
                           "txt": STEP})
        st, _ = w.request("POST", "/ctl/cnf-a2b-profile", body, origin)
        if st != 200:
            raise Fail("POST /ctl/cnf-a2b-profile: %d" % st)
        got = answers(ws, 10)
        if not any(m.get("ok") == 1 and m.get("txt") == CABLE for m in got):
            raise Fail("no ok of the a2b on the websocket: %s" % got)
        if "cnf %s A2B profile=web.prof" % CABLE not in dump():
            raise Fail("dump commands lacks the profile of the panel")
        print("      the panel sent web.prof, the a2b took it")
        body = json.dumps({"name": CABLE, "dir": 0, "file": "bad.prof",
                           "txt": "0 delay=1\n2 delay=x\n"})
        st, _ = w.request("POST", "/ctl/cnf-a2b-profile", body, origin)
        got = answers(ws, 10)
        if st != 200 or not any(m.get("ok") == 0 and "line 2" in m.get("txt", "")
                                for m in got):
            raise Fail("no refusal naming line 2 on the websocket: %d %s"
                       % (st, got))
        print("      the panel sent bad.prof: %s" % got[-1]["txt"][:100])
        st, _ = w.request("POST", "/ctl/cnf-a2b-profile",
                          json.dumps({"name": CABLE, "dir": 0, "off": 1}), origin)
        st2, _ = w.request("POST", "/ctl/cnf-a2b",
                           json.dumps({"name": CABLE, "dir": 0,
                                       "cmd": "damams", "val": 200}), origin)
        answers(ws, 5)
        d = dump()
        if st != 200 or st2 != 200 or "profile=" in d or \
           "cnf %s A2B damams=200" % CABLE not in d:
            raise Fail("off and damams=200 from the panel: %d %d\n%s"
                       % (st, st2, d))
        print("      the panel took the profile off and set damams=200")
        cnf("A2B", "damams=0")
    finally:
        ws.close()


def cable_up():
    """The cable made between the lans: at the start, and again after a step
    that fails, for the steps after it."""
    clean(CABLE)
    must(cli("add", "a2b", CABLE), "add a2b")
    must(cli("plug", CABLE, "A", LAN_A), "cable side A on lan a")
    must(cli("plug", CABLE, "B", LAN_B), "cable side B on lan b")


def t_del():
    for n in (A, B, CABLE):
        delete(n)


def sub_a2b_sat():
    clean(A, B, CABLE)
    try:
        add_cnt(A, "s")
        add_cnt(B, "s")
        must(cli("plug", A, "eth0", LAN_A), "plug a")
        must(cli("plug", B, "eth0", LAN_B), "plug b")
        cable_up()
        wait_answer(A)
        wait_answer(B)
        address(A, 0, IP_A + "/24")
        address(B, 0, IP_B + "/24")
        # no arp across the cable: a probe would open a grant or be lost
        mac = dict((n, ssh(n, "cat /sys/class/net/eth0/address").strip())
                   for n in (A, B))
        ssh(A, "ip neigh replace %s lladdr %s dev eth0 nud permanent"
            % (IP_B, mac[B]))
        ssh(B, "ip neigh replace %s lladdr %s dev eth0 nud permanent"
            % (IP_A, mac[A]))
        clean_cable()
        loss, avg = ping_stats(A, IP_B, 10)
        if loss or avg is None:
            raise Fail("the clean cable does not carry a ping: %d%% loss" % loss)
        print("      clean cable: round trip %.1f ms" % avg)
        steps(t_profile, t_clock, t_gain, t_request, t_frames, t_bursts,
              t_refusals, t_web, t_del, mend=cable_up)
    finally:
        clean(A, B, CABLE)
        for f in os.listdir(DIR):
            os.unlink(os.path.join(DIR, f))
        os.rmdir(DIR)


if __name__ == "__main__":
    run("a2b as a satellite link", sub_a2b_sat)
