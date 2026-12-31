#!/usr/bin/env python3
"""sub_a2b_shaping - an a2b cable actually shapes the traffic it carries, not
just accepts the setting. Two hosts on one wire made of two lans joined by an
a2b: a clean baseline ping, then delay added in both directions lifts the
round trip, then loss added in both directions drops a measurable share,
then jitter added in both directions spreads the round trips and is given
back by dump commands, keeping the order of the echoes, reorder=1 lets them
pass each other, and clearing the cable brings the baseline back. Before
that, several settings in one line: both ways, then one way for the last.

The thresholds are deliberately wide and every one is an env var, so a run
that comes out just outside a bound is tuned without touching the code:

    A2B_DELAY_MS     one-way delay set each direction        (default 100)
    A2B_DELAY_MIN    least round-trip rise accepted, ms      (default 120)
    A2B_DELAY_MAX    most round-trip rise accepted, ms       (default 2000)
    A2B_DELAY_PINGS  pings for the delay measure             (default 6)
    A2B_LOSS_VAL     loss set each direction, val=100 is 1%  (default 5000)
    A2B_LOSS_MIN     least loss percent accepted             (default 15)
    A2B_LOSS_MAX     most loss percent accepted              (default 99)
    A2B_LOSS_PINGS   pings for the loss measure              (default 100)
    A2B_JITTER_MS    jitter set each direction, ms           (default 100)
    A2B_JITTER_SPREAD least max-min round trip accepted, ms  (default 30)
    A2B_JITTER_PINGS pings for the jitter measure            (default 20)
    A2B_BASE_PINGS   pings for the baseline and the recovery (default 10)
"""
from sublib import *

A, B = "tisubAa", "tisubAb"
LAN_A, LAN_B = "tisubAla", "tisubAlb"
CABLE = "tisubAc"


DELAY_MS = env_i("A2B_DELAY_MS", 100)
DELAY_MIN = env_i("A2B_DELAY_MIN", 120)
DELAY_MAX = env_i("A2B_DELAY_MAX", 2000)
DELAY_PINGS = env_i("A2B_DELAY_PINGS", 6)
LOSS_VAL = env_i("A2B_LOSS_VAL", 5000)
LOSS_MIN = env_i("A2B_LOSS_MIN", 15)
LOSS_MAX = env_i("A2B_LOSS_MAX", 99)
LOSS_PINGS = env_i("A2B_LOSS_PINGS", 100)
JITTER_MS = env_i("A2B_JITTER_MS", 100)
JITTER_SPREAD = env_i("A2B_JITTER_SPREAD", 30)
JITTER_PINGS = env_i("A2B_JITTER_PINGS", 20)
BASE_PINGS = env_i("A2B_BASE_PINGS", 10)


def impair(cmd, val):
    must(cli("cnf", CABLE, "%s=%d" % (cmd, val)),
         "cnf %s %s=%d" % (CABLE, cmd, val))


def one_line():
    line = ("delay=3", "jitter=1", "B2A", "rate=900", "delay=4")
    must(cli("cnf", CABLE, *line), "cnf %s %s" % (CABLE, " ".join(line)))
    want = {"A2B delay=3", "A2B jitter=1", "B2A delay=4", "B2A jitter=1",
            "B2A rate=900"}
    got = set(re.findall(r"cnf %s ([AB]2[AB] \w+=[1-9]\d*)" % CABLE,
                         cli("dump", "commands", quiet=True).stdout))
    if got != want:
        raise Fail("cnf %s: %s wanted in dump commands, got %s"
                   % (" ".join(line), sorted(want), sorted(got)))


def ping_spread(node, target, count):
    """(loss percent, rtt min ms or None, rtt max ms or None)."""
    out = ssh(node, "ping -c %d -i 0.2 -W 3 %s" % (count, target), check=False)
    loss, lo, hi = None, None, None
    for line in out.splitlines():
        if "packet loss" in line:
            loss = int(round(float(line.split("%")[0].split()[-1])))
        if "rtt min/avg/max" in line:
            f = line.split("=")[1].split("/")
            lo, hi = float(f[0]), float(f[2])
    if loss is None:
        raise Fail("ping %s -> %s printed no statistics:\n%s" % (node, target, out))
    return loss, lo, hi


def inversions(node, target):
    """40 pings 10 ms apart: the echoes come back in the order of their
    icmp_seq or not; how many come after a greater one."""
    out = ssh(node, "ping -c 40 -i 0.01 -W 3 %s" % target, check=False)
    seqs = [int(w.split("=")[1]) for l in out.splitlines()
            for w in l.split() if w.startswith("icmp_seq=")]
    if len(seqs) < 36:
        raise Fail("40 pings 10 ms apart, %d echoes:\n%s" % (len(seqs), out))
    return sum(1 for i in range(1, len(seqs)) if seqs[i] < max(seqs[:i]))


def clean_cable():
    cli("cnf", CABLE, "delay=0", "loss=0", "rate=0", "silentms=0", "jitter=0",
        "reorder=0", quiet=True)


def sub_a2b_shaping():
    clean(A, B, CABLE)
    try:
        add_cnt(A, "s")
        add_cnt(B, "s")
        must(cli("add", "a2b", CABLE), "add a2b")
        must(cli("plug", A, "eth0", LAN_A), "plug a")
        must(cli("plug", CABLE, "A", LAN_A), "cable side A on lan a")
        must(cli("plug", B, "eth0", LAN_B), "plug b")
        must(cli("plug", CABLE, "B", LAN_B), "cable side B on lan b")
        wait_answer(A)
        wait_answer(B)
        address(A, 0, "10.60.0.1/24")
        address(B, 0, "10.60.0.2/24")
        one_line()
        clean_cable()

        base_loss, base_avg = ping_stats(A, "10.60.0.2", BASE_PINGS)
        if base_loss != 0 or base_avg is None:
            raise Fail("the clean cable does not carry a ping: %d%% loss, "
                       "rtt %s" % (base_loss, base_avg))
        print("      clean cable: %d%% loss, round trip %.1f ms"
              % (base_loss, base_avg))

        print("      delay: %d ms each direction" % DELAY_MS)
        impair("delay", DELAY_MS)
        d_loss, d_avg = ping_stats(A, "10.60.0.2", DELAY_PINGS)
        if d_avg is None:
            raise Fail("with the delay set the ping got no reply (%d%% loss)"
                       % d_loss)
        rise = d_avg - base_avg
        print("      delayed: round trip %.1f ms, a rise of %.1f ms (%d%% loss)"
              % (d_avg, rise, d_loss))
        if rise < DELAY_MIN or rise > DELAY_MAX:
            raise Fail("delay %d ms each way lifted the round trip by %.1f ms, "
                       "wanted %d..%d ms" % (DELAY_MS, rise, DELAY_MIN, DELAY_MAX))
        impair("delay", 0)

        print("      loss: val=%d each direction" % LOSS_VAL)
        impair("loss", LOSS_VAL)
        l_loss, _ = ping_stats(A, "10.60.0.2", LOSS_PINGS)
        print("      lossy: %d%% of %d pings lost" % (l_loss, LOSS_PINGS))
        if l_loss < LOSS_MIN or l_loss > LOSS_MAX:
            raise Fail("loss val=%d each way dropped %d%%, wanted %d..%d%%"
                       % (LOSS_VAL, l_loss, LOSS_MIN, LOSS_MAX))
        impair("loss", 0)

        print("      jitter: up to %d ms each direction" % JITTER_MS)
        impair("jitter", JITTER_MS)
        dump = cli("dump", "commands", quiet=True).stdout
        for way in ("A2B", "B2A"):
            line = "cnf %s %s jitter=%d" % (CABLE, way, JITTER_MS)
            if line not in dump:
                raise Fail("dump commands lacks %r:\n%s" % (line, dump))
        print("      dump commands keeps jitter=%d both ways" % JITTER_MS)
        j_loss, j_lo, j_hi = ping_spread(A, "10.60.0.2", JITTER_PINGS)
        if j_lo is None:
            raise Fail("with the jitter set the ping got no reply (%d%% loss)"
                       % j_loss)
        print("      jittered: round trips from %.1f to %.1f ms, a spread of "
              "%.1f ms (%d%% loss)" % (j_lo, j_hi, j_hi - j_lo, j_loss))
        if j_loss != 0:
            raise Fail("jitter alone lost %d%% of the pings" % j_loss)
        if j_hi - j_lo < JITTER_SPREAD:
            raise Fail("jitter %d ms each way spread the round trips by %.1f ms, "
                       "%d at least wanted" % (JITTER_MS, j_hi - j_lo, JITTER_SPREAD))
        kept = inversions(A, "10.60.0.2")
        impair("reorder", 1)
        if "cnf %s A2B reorder=1" % CABLE not in \
           cli("dump", "commands", quiet=True).stdout:
            raise Fail("dump commands lacks reorder=1")
        passed = inversions(A, "10.60.0.2")
        print("      jitter, 40 echoes 10 ms apart: %d out of order, %d under "
              "reorder=1" % (kept, passed))
        if kept or not passed:
            raise Fail("jitter keeps the order, reorder=1 lets the echoes "
                       "pass: %d and %d out of order" % (kept, passed))
        impair("reorder", 0)
        impair("jitter", 0)
        if "jitter=" in cli("dump", "commands", quiet=True).stdout:
            raise Fail("dump commands still names a jitter once it is 0")

        clean_cable()
        r_loss, r_avg = ping_stats(A, "10.60.0.2", BASE_PINGS)
        print("      cleared cable: %d%% loss, round trip %s ms"
              % (r_loss, "%.1f" % r_avg if r_avg is not None else "none"))
        if r_loss != 0:
            raise Fail("the cable stayed lossy after clearing it: %d%%" % r_loss)

        delete(A)
        delete(B)
        delete(CABLE)
    finally:
        clean(A, B, CABLE)


if __name__ == "__main__":
    run("a2b shaping", sub_a2b_shaping)
