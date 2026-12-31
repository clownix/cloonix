#!/usr/bin/env python3
r"""snf - the same lan, looked at four ways.

    ./snf.py [net]              the net defaults to nemo

Four machines on one lan::

  alice -- lan1 -- bob        noisy1 -- lan1 -- noisy2
 10.0.0.10      10.0.0.20    10.0.0.31        10.0.0.32

noisy1 floods the lan with several hundred broadcast datagrams a second on
ports 10000 to 10100 -- the shape of rtp, and the shape of most of what a
real network carries. Meanwhile alice sends bob one small beacon a second on
port 53 and pings him once a second.

Four packets a second that matter, among five hundred that do not.

The demo then subscribes four times to the SAME interface over the SAME
traffic, changing only the filter, and counts what arrives::

  (no filter)                        everything, and the beacon is lost in it
  not udp portrange 10000-10100      the noise removed, nothing else changed
  udp port 53                        the beacons alone, and readable
  icmp                               the pings alone, with their sequence

The filter runs in the server. What it rejects is never encoded, never sent
and never decoded -- so the numbers below are not a display convenience,
they are work that did not happen.


Image: wg_trixie
Size:  4 containers, 1 lan

THE PACKET TO CATCH
-------------------
  The whole demo is the packet to catch, counted four ways over the same
  traffic:

    cloonix cli nemo cnf alice eth0 sniff=on
    cloonix cli nemo sniff alice eth0 --dump not udp portrange 10000-10100

  Nothing about the lan changes between the acts. noisy1 sends at the same rate
  throughout and alice's interface carries all of it -- the difference is
  that the server throws it away instead of sending it on.

Important
  The noise is broadcast on purpose. A lan learns where machines are
  and stops flooding unicast to everybody, so a flood between noisy1 and noisy2
  would never reach alice's interface and there would be nothing to filter.
"""
import os
import subprocess
import sys
import threading
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    CLOONIX, NET, erase_net, failed, guarded, need_image, parse_bytes_line,
    put, run, show, step, story, wait_answer, wait_said, words_of)

# what classify() tells apart: the noise ports, the port of the beacons
NOISE_LO, NOISE_HI = 10000, 10100
BEACON_PORT = 53

# the noise is BROADCAST on purpose
NOISE = '''import socket, sys, time
target, lo, hi, rate = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), \\
    int(sys.argv[4])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
payload = b"r" * 172
gap = 1.0 / rate
port = lo
nxt = time.time()
while True:
    s.sendto(payload, (target, port))
    port += 1
    if port > hi:
        port = lo
    nxt += gap
    d = nxt - time.time()
    if d > 0:
        time.sleep(d)
'''

BEACON = '''import socket, sys, time
target, port = sys.argv[1], int(sys.argv[2])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
n = 0
while True:
    n += 1
    s.sendto(("BEACON " + str(n) + " from alice").encode(), (target, port))
    time.sleep(1.0)
'''

# what arrives

def classify(pkt):
    """What a packet is, in the terms this demo cares about."""
    d = pkt["data"]
    if len(d) < 14:
        return "runt", None
    et = (d[12] << 8) | d[13]
    if et == 0x0806:
        return "ARP", None
    if et != 0x0800 or len(d) < 34:
        return "other", None
    ihl = (d[14] & 0x0f) * 4
    proto = d[23]
    if proto == 1:
        p = d[14 + ihl:]
        if len(p) < 8:
            return "ICMP", None
        if p[0] in (0, 8):
            return ("ping %s" % ("request" if p[0] == 8 else "reply"),
                    "seq %d" % int.from_bytes(p[6:8], "big"))
        if p[0] == 3:
            what = {0: "network", 1: "host", 3: "port",
                    4: "fragmentation needed"}.get(p[1], "code %d" % p[1])
            return "ICMP %s unreachable" % what, None
        if p[0] == 11:
            return "ICMP time exceeded", None
        return "ICMP type %d" % p[0], None
    if proto != 17:
        return "IP proto %d" % proto, None
    base = 14 + ihl
    if len(d) < base + 8:
        return "UDP", None
    dport = int.from_bytes(d[base + 2:base + 4], "big")
    payload = d[base + 8:]
    if dport == BEACON_PORT:
        try:
            return "BEACON", payload.decode("ascii", "replace").strip()
        except Exception:                               # noqa: BLE001
            return "BEACON", None
    if NOISE_LO <= dport <= NOISE_HI:
        return "noise udp %d" % dport, None
    return "UDP %d" % dport, None

class Watch:
    """One subscription, with one filter, counting what gets through."""

    def __init__(self, line):
        # the filter: what follows --bytes
        self.filt = line.split("--bytes", 1)[1].strip()
        self.live = False
        self.lock = threading.Lock()
        self.kinds = {}
        self.total = 0
        self.samples = []
        self.refused = None
        show(line)
        self.proc = subprocess.Popen(CLOONIX + words_of(line)[1:],
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, text=True,
                                     bufsize=1)
        self.ready_evt = threading.Event()
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live = True
                self.ready_evt.set()
                continue
            if not line.startswith("pkt "):
                continue
            pkt = parse_bytes_line(line)
            if not pkt:
                continue
            kind, extra = classify(pkt)
            with self.lock:
                self.total += 1
                # The noise is counted as one kind, not a hundred: a table
                # with one row per destination port would be as unreadable as
                # the traffic it is describing.
                key = "noise udp %d-%d" % (NOISE_LO, NOISE_HI) \
                    if kind.startswith("noise") else kind
                self.kinds[key] = self.kinds.get(key, 0) + 1
                if extra and len(self.samples) < 6:
                    self.samples.append("%s: %s" % (key, extra))
        self.ready_evt.set()

    def ready(self, timeout=15):
        self.ready_evt.wait(timeout)
        if not self.live:
            err = self.proc.stderr.read() if self.proc.stderr else ""
            self.refused = err.strip() or "no answer"
        return self.live

    def reset(self):
        with self.lock:
            self.kinds = {}
            self.total = 0
            self.samples = []

    def result(self):
        with self.lock:
            return self.total, dict(self.kinds), list(self.samples)

    def watch(self, seconds=4.0):
        """What came through in seconds, the subscription stopped then:
        None when the server refused the filter."""
        if not self.ready():
            story("      the server refused this filter: %s" % self.refused)
            self.stop()
            return None
        try:
            time.sleep(1.5)          # let the subscription start
            self.reset()
            time.sleep(seconds)
            total, kinds, samples = self.result()
        finally:
            self.stop()
        return {"filter": self.filt, "total": total, "kinds": kinds,
                "samples": samples, "rate": total / seconds}

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()

def show_count(r, title):
    story("    %s" % title)
    story("      filter: %s" % (r["filter"] if r["filter"]
                                else "(none, everything is relayed)"))
    story("      %d packets in 4 s, %.0f a second" % (r["total"], r["rate"]))
    if r["kinds"]:
        for k, v in sorted(r["kinds"].items(), key=lambda kv: -kv[1]):
            story("        %-28s %6d" % (k, v))
    else:
        story("        (nothing at all)")
    if r["samples"]:
        story("      what they said:")
        for s in r["samples"]:
            story("        %s" % s)
    story()

def main():
    step("checking the net and the image")
    # any image with python3 in it
    need_image("wg_trixie")
    story("""
    alice -- lan1 -- bob        noisy1 -- lan1 -- noisy2
   10.0.0.10      10.0.0.20    10.0.0.31        10.0.0.32

    noisy1 broadcasts about 500 datagrams a second on ports 10000-10100,
    which is the shape of rtp and the shape of most of what a real
    network carries.

    Meanwhile alice sends bob one beacon a second on port 53, and
    pings him once a second. Three packets a second that matter,
    inside several hundred that do not.

    The demo then watches the SAME interface four times over the SAME
    traffic, changing only the filter.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf alice x=-190 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf bob x=190 y=-150
cloonix cli {NET} cnf noisy1 x=190 y=0
cloonix cli {NET} cnf noisy2 x=190 y=150
cloonix cli {NET} cnf alice eth0 angle=90
cloonix cli {NET} cnf bob eth0 angle=232
cloonix cli {NET} cnf noisy1 eth0 angle=270
cloonix cli {NET} cnf noisy2 eth0 angle=308
""")

    step("the four containers, cabled, addressed")
    run(f"""
cloonix cli {NET} add cnt alice eth=1 wg_trixie
cloonix cli {NET} add cnt bob eth=1 wg_trixie
cloonix cli {NET} add cnt noisy1 eth=1 wg_trixie
cloonix cli {NET} add cnt noisy2 eth=1 wg_trixie
cloonix cli {NET} plug alice eth0 lan1
cloonix cli {NET} plug bob eth0 lan1
cloonix cli {NET} plug noisy1 eth0 lan1
cloonix cli {NET} plug noisy2 eth0 lan1
""")
    wait_answer("alice")
    wait_answer("bob")
    wait_answer("noisy1")
    wait_answer("noisy2")
    run(f"""
cloonix cli {NET} ssh alice "ip addr add 10.0.0.10/24 dev eth0"
cloonix cli {NET} ssh alice "ip link set dev eth0 up"
cloonix cli {NET} ssh bob "ip addr add 10.0.0.20/24 dev eth0"
cloonix cli {NET} ssh bob "ip link set dev eth0 up"
cloonix cli {NET} ssh noisy1 "ip addr add 10.0.0.31/24 dev eth0"
cloonix cli {NET} ssh noisy1 "ip link set dev eth0 up"
cloonix cli {NET} ssh noisy2 "ip addr add 10.0.0.32/24 dev eth0"
cloonix cli {NET} ssh noisy2 "ip link set dev eth0 up"
""")

    step("starting the noise and the traffic that matters")
    # noisy1 floods 10.0.0.255 on ports 10000-10100, about 500 a second;
    # alice sends bob one beacon a second on port 53, and pings him
    put("noisy1", "/tmp/noise.py", NOISE)
    put("alice", "/tmp/beacon.py", BEACON)
    # each started in the background, its pid kept to stop it: a pkill -f
    # of its name would match the shell of that pkill too
    run(f"""
cloonix cli {NET} ssh noisy1 "python3 -m py_compile /tmp/noise.py"
cloonix cli {NET} ssh alice "python3 -m py_compile /tmp/beacon.py"
cloonix cli {NET} ssh noisy1 'python3 /tmp/noise.py 10.0.0.255 10000 10100 500 </dev/null >/tmp/noise.py.log 2>&1 & echo $! >/tmp/noise.pid'
cloonix cli {NET} ssh alice 'python3 /tmp/beacon.py 10.0.0.20 53 </dev/null >/tmp/beacon.py.log 2>&1 & echo $! >/tmp/beacon.pid'
cloonix cli {NET} ssh alice 'ping -i 1 10.0.0.20 </dev/null >/tmp/ping.log 2>&1 & echo $! >/tmp/ping.pid'
""")
    time.sleep(1)
    found, _ = wait_said(f"cloonix cli {NET} ssh noisy1 'kill -0 $(cat /tmp/noise.pid) && echo up'", "up", 10, every=0.5)
    if not found:
        sys.exit("noise.py did not start on noisy1:\n%s" % run(
            f'cloonix cli {NET} ssh noisy1 "cat /tmp/noise.py.log"', check=False).stdout)
    found, _ = wait_said(f"cloonix cli {NET} ssh alice 'kill -0 $(cat /tmp/beacon.pid) && echo up'", "up", 10, every=0.5)
    if not found:
        sys.exit("beacon.py did not start on alice:\n%s" % run(
            f'cloonix cli {NET} ssh alice "cat /tmp/beacon.py.log"', check=False).stdout)
    time.sleep(2)
    run(f"cloonix cli {NET} cnf alice eth0 sniff=on")

    results = []
    try:
        step("act 1: no filter, which is what there was before")
        story()
        r = Watch(f"cloonix cli {NET} sniff alice eth0 --bytes").watch()
        if r is None:
            sys.exit("could not sniff the interface")
        results.append(r)
        show_count(r, "everything on the wire:")
        story("    Somewhere in that is one beacon a second. Finding it")
        story("    means decoding every packet at this end to discover")
        story("    that almost none of them is the one wanted -- and each")
        story("    of them was base64'd and sent across the doorways")
        story("    connection to get here.")
        story()

        step("act 2: the same traffic, with the noise refused")
        story()
        r = Watch(f"cloonix cli {NET} sniff alice eth0 --bytes not udp portrange 10000-10100").watch()
        results.append(r)
        if r:
            show_count(r, "everything except the flood:")
        story("    Nothing about the lan changed. noisy1 is still sending")
        story("    at the same rate and alice's interface still carries it")
        story("    all -- the difference is that the switch now throws it")
        story("    away instead of sending it here.")
        story()
        story("    Note this is a NEGATIVE filter and it still works the")
        story("    allow way round: 'not udp portrange' is a description of")
        story("    what to keep, not a list of what to block. Everything")
        story("    that does not match is still dropped.")
        story()

        step("act 3: only the beacons, and now they can be read")
        story()
        r = Watch(f"cloonix cli {NET} sniff alice eth0 --bytes udp port 53").watch()
        results.append(r)
        if r:
            show_count(r, "the beacons alone:")
        story("    This is the filter a scenario would use. It waits for")
        story("    one thing, it says so, and the four packets a second it")
        story("    reads are four it wanted.")
        story()

        step("act 4: only the pings, with their sequence numbers")
        story()
        r = Watch(f"cloonix cli {NET} sniff alice eth0 --bytes icmp").watch()
        results.append(r)
        if r:
            show_count(r, "the pings alone:")
        story("    A different question, a different filter, the same")
        story("    interface and the same second. Nothing was restarted.")
        story()
        story("    Look at the unreachables in that list. Nothing")
        story("    on bob listens on port 53, so every beacon is answered")
        story("    by bob's kernel saying so -- and \"icmp\" catches that")
        story("    reply as readily as it catches the pings, because it is")
        story("    the same protocol. A filter says what to keep, not what")
        story("    you meant.")
        story()
    finally:
        run(f"""
cloonix cli {NET} ssh noisy1 'kill $(cat /tmp/noise.pid)'
cloonix cli {NET} ssh alice 'kill $(cat /tmp/beacon.pid) $(cat /tmp/ping.pid)'
""", check=False)

    if None in results:
        failed("the server refused a filter, see above")

    step("what the four filters cost")
    story()
    base = results[0]["total"] if results and results[0]["total"] else 1
    story("      %-34s %8s %9s %9s" % ("filter", "packets", "a second",
                                       "of the whole"))
    story("      " + "-" * 64)
    for r in results:
        story("      %-34s %8d %9.0f %8.1f%%"
              % (r["filter"] if r["filter"] else "(none)",
                 r["total"], r["rate"], 100.0 * r["total"] / base))
    story()
    story("    The last column is the result. Everything")
    story("    not counted was rejected inside the switch: not encoded,")
    story("    not sent, not decoded. On a busy lan that is most of the")
    story("    work a subscriber was previously doing to find out that a")
    story("    packet was not the one it wanted.")
    story()

    ok = (len(results) == 4 and results[0]["total"] > 0
          and results[2]["total"] > 0
          and results[2]["total"] < results[0]["total"]
          and results[3]["total"] > 0)
    if not ok:
        failed("\nthe filters did not behave as they should,"
               " see the history"
               "\n  the history says where: on a terminal, CLOONIX_DEMO_STORY=1 prints it")

    story(f"""
the network is left up, and quiet: the noise and the beacons were stopped.
Things to try:

  start the noise again and watch it live, unfiltered, to see why anyone
  would want a filter:
cloonix cli {NET} ssh noisy1 "python3 /tmp/noise.py 10.0.0.255 10000 10100 500 &"
cloonix cli {NET} sniff alice eth0 --dump

  then the same thing with a filter, in another terminal:
cloonix cli {NET} sniff alice eth0 --dump udp port 53

  narrow it down by machine rather than by protocol:
cloonix cli {NET} sniff alice eth0 --dump host 10.0.0.20 and not icmp

  and ask for something the filter does not understand, to see it refused
  rather than quietly matching nothing:
cloonix cli {NET} sniff alice eth0 "sip.method == INVITE"
""")

guarded(main, ["alice", "bob", "noisy1", "noisy2"])
