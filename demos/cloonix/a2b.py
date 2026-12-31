#!/usr/bin/env python3
r"""a2b - a cable that can be told to be bad, each direction apart.

    ./a2b.py [net]                 the net defaults to nemo

Two machines and one cable::

  hostA -- lanA -- [ a2b ] -- lanB -- hostB
 10.0.0.1                            10.0.0.2

An a2b is a piece of wire told to misbehave, each direction apart; both
sides are one broadcast domain, a cable and not a router, so the two
machines share a subnet::

  cnf cable A2B delay=100      100 ms one way
  cnf cable A2B loss=100       1% of packets dropped
  cnf cable A2B rate=100       100 kilo-octets per second
  cnf cable A2B silentms=200   bursty, 200 ms at a time

  ACT 1  a clean cable: a slow ping, the same packet timed leaving one wire
         and arriving on the other, the method before the finding.
  ACT 2  100 ms each way: the round trip doubles, and the two halves are
         measured separately on the same packets.
  ACT 3  1% loss, with ping -f: five hundred numbered packets go in, and the
         demo names the sequence numbers that never came out.
  ACT 4  a rate cap, with udp sent 30% faster than it allows: the excess is
         the datagrams that entered the cable and never left it.

icmp for the first three acts: one packet out, one back, a sequence number
on each and no window, so what the cable does is not mixed with what a
protocol decides. udp for the rate: tcp finds the ceiling and sits under
it, so a measure over tcp comes out at the cap and shows only tcp.

Image: proxy_trixie
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
  Both ends sniffed, the same packets on the two wires:

    cloonix cli nemo cnf hostA eth0 sniff=on
    cloonix cli nemo cnf hostB eth0 sniff=on

    cloonix cli nemo sniff hostA eth0 --dump icmp
    cloonix cli nemo sniff hostB eth0 --dump icmp

  The packet to catch is the one on the first wire and never on the
  second. A tool at one end gives a round trip and a percentage; the two
  captures give the direction of the loss, the packets lost, and with a
  delay the one-way time, which ping cannot separate.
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
    put, run, show, step, story, wait_answer, words_of)


UDP_PORT = 9999


# the instruments: everything is measured on the wire, at BOTH ends,
# because that is the only place a cable can be judged

def decode(pkt):
    """icmp echo with its sequence number, or a udp datagram with its size."""
    d = pkt["data"]
    if len(d) < 34 or d[12:14] != b"\x08\x00":
        return None
    proto = d[23]
    ihl = (d[14] & 0x0f) * 4
    base = 14 + ihl
    src = ".".join(str(b) for b in d[26:30])
    dst = ".".join(str(b) for b in d[30:34])
    if proto == 1:
        p = d[base:]
        if len(p) < 8:
            return None
        kind = {8: "request", 0: "reply"}.get(p[0])
        if not kind:
            return None
        return {"kind": "ICMP", "what": kind, "src": src, "dst": dst,
                "seq": int.from_bytes(p[6:8], "big"),
                "bytes": int.from_bytes(d[16:18], "big")}
    if proto == 17:
        if len(d) < base + 8:
            return None
        dport = int.from_bytes(d[base + 2:base + 4], "big")
        if dport != UDP_PORT:
            return None
        return {"kind": "UDP", "what": "datagram", "src": src, "dst": dst,
                "seq": None,
                "bytes": int.from_bytes(d[base + 4:base + 6], "big") - 8}
    return None

class Wire:
    """One sniff, --bytes, remembering what crossed the wire and when."""

    def __init__(self, line):
        self.line = line
        self.live = False
        self.lock = threading.Lock()
        self.icmp = []          # (when, what, seq)
        self.udp_bytes = 0
        self.udp_count = 0
        self.udp_first = None
        self.udp_last = None
        show(line)
        self.proc = subprocess.Popen(
            CLOONIX + words_of(line)[1:],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, bufsize=1)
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
            m = decode(pkt)
            if not m:
                continue
            with self.lock:
                if m["kind"] == "ICMP":
                    self.icmp.append((pkt["when"], m["what"], m["seq"]))
                else:
                    self.udp_bytes += m["bytes"]
                    self.udp_count += 1
                    if self.udp_first is None:
                        self.udp_first = pkt["when"]
                    self.udp_last = pkt["when"]
        self.ready_evt.set()

    def ready(self, timeout=15):
        self.ready_evt.wait(timeout)
        if not self.live:
            err = self.proc.stderr.read() if self.proc.stderr else ""
            story("  could not sniff: %s: %s"
                  % (self.line, err.strip() or "no answer"))
        return self.live

    def reset(self):
        with self.lock:
            self.icmp = []
            self.udp_bytes = 0
            self.udp_count = 0
            self.udp_first = None
            self.udp_last = None

    def seqs(self, what):
        with self.lock:
            return sorted(s for _w, k, s in self.icmp if k == what)

    def first(self, what, seq):
        with self.lock:
            for w, k, s in sorted(self.icmp):
                if k == what and s == seq:
                    return w
        return None

    def udp(self):
        """count, bytes, and the rate over the span this wire saw.

        Dividing by the six seconds the sender was told to run for is wrong
        in both directions: the sender takes a moment to start, and a shaped
        wire goes on emitting after the sender has stopped, because what it
        is emitting is a queue. Timing the traffic by its own first and last
        packet is the only figure that means anything.
        """
        with self.lock:
            span = None
            if self.udp_first is not None and self.udp_last is not None:
                span = self.udp_last - self.udp_first
            rate = (self.udp_bytes / span) if span and span > 0.5 else None
            return self.udp_count, self.udp_bytes, span, rate

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()

def one_way(wires, what, seq):
    """How long a single packet took to cross the cable.

    The same packet, seen leaving one wire and arriving on the other. Two
    sniffers with their own clocks are a few milliseconds apart, so this is
    only meaningful when the answer is tens of milliseconds -- which is
    exactly when it is interesting.
    """
    a = wires[0].first(what, seq)
    b = wires[1].first(what, seq)
    if a is None or b is None:
        return None
    return (b - a) * 1000.0 if what == "request" else (a - b) * 1000.0

def rtt_avg(out):
    """The average round trip of the summary of a ping, None if none."""
    for line in out.split("\n"):
        if "rtt min/avg/max" in line or "round-trip" in line:
            try:
                return float(line.split("=")[1].split("/")[1])
            except (IndexError, ValueError):
                pass
    return None

def loss_pct(out):
    """The packet loss of the summary of a ping, None if none."""
    for line in out.split("\n"):
        if "packet loss" in line:
            for word in line.replace(",", " ").split():
                if word.endswith("%"):
                    try:
                        return float(word[:-1])
                    except ValueError:
                        pass
    return None

UDP_SENDER = '''import socket, sys, time
target, port, rate, secs, size = sys.argv[1], int(sys.argv[2]), \\
    int(sys.argv[3]), float(sys.argv[4]), int(sys.argv[5])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
payload = b"u" * size
per_sec = max(rate // size, 1)
gap = 1.0 / per_sec
sent = 0
end = time.time() + secs
nxt = time.time()
while time.time() < end:
    s.sendto(payload, (target, port))
    sent += size
    nxt += gap
    d = nxt - time.time()
    if d > 0:
        time.sleep(d)
print(sent)
'''

UDP_RECEIVER = '''import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
s.bind(("", int(sys.argv[1])))
got = 0
s.settimeout(30)
try:
    while True:
        d, _ = s.recvfrom(4096)
        got += len(d)
        # the end: 2 s with nothing more
        s.settimeout(2)
except Exception:
    pass
open("/tmp/udp_got", "w").write(str(got))
'''

def main():
    step("checking the net and the image")
    # any image with python3 and ping in it: proxy_trixie, which the sat
    # toy carries
    need_image("proxy_trixie")
    story("""
    hostA -- lanA -- [ a2b ] -- lanB -- hostB
   10.0.0.1                            10.0.0.2

    An a2b is a piece of wire cloonix can be told to spoil, in each
    direction separately:

      cnf cable A2B delay=100   100 ms one way
      cnf cable A2B loss=100    1% of packets dropped
      cnf cable A2B rate=100    100 kilo-octets a second

    Both ends are sniffed throughout. A tool at one end can tell you a
    round trip and a loss percentage; two sniffers tell you which
    DIRECTION the time went in, and which particular packets never
    arrived.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf hostA x=-380 y=0
cloonix cli {NET} cnf lanA x=-190 y=0
cloonix cli {NET} cnf cable x=0 y=0
cloonix cli {NET} cnf lanB x=190 y=0
cloonix cli {NET} cnf hostB x=380 y=0
cloonix cli {NET} cnf cable A angle=270
cloonix cli {NET} cnf cable B angle=90
cloonix cli {NET} cnf hostA eth0 angle=90
cloonix cli {NET} cnf hostB eth0 angle=270
""")

    step("the two containers")
    run(f"""
cloonix cli {NET} add cnt hostA eth=1 proxy_trixie
cloonix cli {NET} add cnt hostB eth=1 proxy_trixie
""")
    wait_answer("hostA")
    wait_answer("hostB")

    step("the cable, both ends plugged in")
    # one subnet on both sides: an a2b joins two lans into one wire
    run(f"""
cloonix cli {NET} add a2b cable
cloonix cli {NET} plug hostA eth0 lanA
cloonix cli {NET} plug hostB eth0 lanB
cloonix cli {NET} plug cable A lanA
cloonix cli {NET} plug cable B lanB
cloonix cli {NET} ssh hostA "ip addr add 10.0.0.1/24 dev eth0"
cloonix cli {NET} ssh hostA "ip link set dev eth0 up"
cloonix cli {NET} ssh hostB "ip addr add 10.0.0.2/24 dev eth0"
cloonix cli {NET} ssh hostB "ip link set dev eth0 up"
""")

    step("act 1: a clean cable, and where the time goes")
    story()
    run(f"""
cloonix cli {NET} cnf hostA eth0 sniff=on
cloonix cli {NET} cnf hostB eth0 sniff=on
""")
    wires = [Wire(f"cloonix cli {NET} sniff hostA eth0 --bytes"),
             Wire(f"cloonix cli {NET} sniff hostB eth0 --bytes")]
    if not all(w.ready() for w in wires):
        for w in wires:
            w.stop()
        sys.exit("could not sniff both ends")
    time.sleep(1.5)
    for w in wires:
        w.reset()
    try:
        out = run(f'cloonix cli {NET} ssh hostA "ping -c 5 -i 0.4 -W 3 10.0.0.2 2>&1"', check=False).stdout
        base_rtt = rtt_avg(out)
        time.sleep(1.5)
        base_one = [one_way(wires, "request", s) for s in range(1, 6)]
        base_one = [x for x in base_one if x is not None]
        if base_rtt is None:
            story(out)
            sys.exit("the two machines cannot reach each other")
        story("      ping says the round trip is %.2f ms" % base_rtt)
        if base_one:
            story("      the wires say one crossing takes %.2f ms"
                  % (sum(base_one) / len(base_one)))
        story()
        story("    Two independent measurements of the same cable: ping's")
        story("    own arithmetic, and the gap between the same packet")
        story("    leaving hostA and arriving at hostB. On a clean cable")
        story("    they agree that there is nothing to see.")
        story()

        step("act 2: 100 ms each way, caught on both wires")
        story()
        # A2B and B2A are the two directions of the wire, set apart: one
        # alone gives a round trip of half what was asked
        run(f"""
cloonix cli {NET} cnf cable A2B delay=100
cloonix cli {NET} cnf cable B2A delay=100
""")
        time.sleep(1)
        for w in wires:
            w.reset()
        ms = rtt_avg(run(f'cloonix cli {NET} ssh hostA "ping -c 5 -i 0.4 -W 3 10.0.0.2 2>&1"', check=False).stdout)
        time.sleep(1.5)
        crossings = [one_way(wires, "request", s) for s in range(1, 6)]
        crossings = [x for x in crossings if x is not None]
        backs = [one_way(wires, "reply", s) for s in range(1, 6)]
        backs = [x for x in backs if x is not None]
        story("      %-34s %s" % ("clean, round trip",
                                  "%.2f ms" % base_rtt))
        story("      %-34s %s" % ("delayed, round trip",
                                  "%.2f ms" % ms if ms else "(no answer)"))
        story()
        if crossings:
            story("      the echo REQUEST, hostA's wire to hostB's : "
                  "%.1f ms" % (sum(crossings) / len(crossings)))
        if backs:
            story("      the echo REPLY, hostB's wire to hostA's   : "
                  "%.1f ms" % (sum(backs) / len(backs)))
        story()
        story("    That is what two sniffers give that one tool cannot. The")
        story("    round trip is one number and it hides where the time")
        story("    went; these are the two halves, measured separately, on")
        story("    the same packets. Set only A2B and the second line")
        story("    stays at nothing while the first goes to 100.")
        story()
        ok_delay = bool(crossings) and (sum(crossings) / len(crossings)) > 50
        run(f"""
cloonix cli {NET} cnf cable A2B delay=0
cloonix cli {NET} cnf cable B2A delay=0
""")

        step("act 3: 1% loss, and exactly which packets went missing")
        story()
        # loss=100: 100 in ten thousand, 1%
        run(f"""
cloonix cli {NET} cnf cable A2B loss=100
cloonix cli {NET} cnf cable B2A loss=100
""")
        time.sleep(0.5)
        for w in wires:
            w.reset()
        # ping -f: as fast as the link takes them, a sequence number on
        # every one: which of 500 do not come out the other side
        lost_pct = loss_pct(run(f'cloonix cli {NET} ssh hostA "ping -f -c 500 -W 3 10.0.0.2 2>&1"', check=False).stdout)
        time.sleep(2.0)
        sent = wires[0].seqs("request")
        arrived = wires[1].seqs("request")
        missing = sorted(set(sent) - set(arrived))
        story("      ping -f sent 500 and reported %s lost"
              % ("%.1f%%" % lost_pct if lost_pct is not None else "?"))
        story()
        story("      echo requests on hostA's wire, as sent    : %d"
              % len(sent))
        story("      echo requests on hostB's wire, as arrived : %d"
              % len(arrived))
        story("      sequence numbers that never made it       : %d"
              % len(missing))
        if missing:
            shown = ", ".join(str(x) for x in missing[:12])
            story("        %s%s" % (shown, " ..." if len(missing) > 12 else ""))
        story()
        story("    A percentage is a summary. These are the packets: number")
        story("    %s went into the cable and did not come out, and the"
              % (missing[0] if missing else "N"))
        story("    sequence on hostB's wire steps straight over it.")
        story()
        story("    Note the two numbers ping gives and the wire gives are")
        story("    not the same thing. ping counts a ping as lost if either")
        story("    direction ate it; the wires count each direction on its")
        story("    own, which is why %s%% and %d are different figures about"
              % ("%.1f" % lost_pct if lost_pct is not None else "?",
                 len(missing)))
        story("    the same cable.")
        story()
        ok_loss = len(missing) > 0
        run(f"""
cloonix cli {NET} cnf cable A2B loss=0
cloonix cli {NET} cnf cable B2A loss=0
""")

        step("act 4: udp sent 30% faster than the cap allows")
        story()
        # rate=100: 100 000 bytes a second; the sender asked for 130 000
        run(f"""
cloonix cli {NET} cnf cable A2B rate=100
cloonix cli {NET} cnf cable B2A rate=100
""")
        time.sleep(0.5)
        for w in wires:
            w.reset()
        put("hostB", "/tmp/udp_recv.py", UDP_RECEIVER)
        put("hostA", "/tmp/udp_send.py", UDP_SENDER)
        run(f"""
cloonix cli {NET} ssh hostB "python3 -m py_compile /tmp/udp_recv.py"
cloonix cli {NET} ssh hostA "python3 -m py_compile /tmp/udp_send.py"
cloonix cli {NET} ssh hostB "rm -f /tmp/udp_got"
cloonix cli {NET} ssh hostB "python3 /tmp/udp_recv.py 9999 </dev/null >/dev/null 2>&1 &"
""")
        time.sleep(1)
        # 130000 bytes a second for 6 s, datagrams of 1000 bytes
        run(f'cloonix cli {NET} ssh hostA "python3 /tmp/udp_send.py 10.0.0.2 9999 130000 6.0 1000 2>&1"', check=False)
        # the receiver writes what it got 2 s after the last datagram
        got = ""
        for _ in range(10):
            time.sleep(1)
            got = run(f'cloonix cli {NET} ssh hostB "cat /tmp/udp_got 2>/dev/null"', check=False).stdout.strip()
            if got:
                break
        got_bytes = int(got) if got.isdigit() else None
        a_count, a_bytes, a_span, a_rate = wires[0].udp()
        b_count, b_bytes, b_span, b_rate = wires[1].udp()
        run(f"""
cloonix cli {NET} cnf cable A2B rate=0
cloonix cli {NET} cnf cable B2A rate=0
""")

        def rate_of(r):
            return ("%d B/s" % r) if r else "(too short to time)"

        story("      the cap asked for                : 100 000 B/s")
        story("      hostA was told to send at        : 130000 B/s")
        story("      on hostA's wire  : %4d datagrams, %7d B over %.1f s"
              "  = %s" % (a_count, a_bytes, a_span or 0, rate_of(a_rate)))
        story("      on hostB's wire  : %4d datagrams, %7d B over %.1f s"
              "  = %s" % (b_count, b_bytes, b_span or 0, rate_of(b_rate)))
        if got_bytes is not None:
            story("      the receiver counted %d B" % got_bytes)
        story()
        if a_rate and b_rate:
            story("    %d datagrams went in and %d came out: the cable threw"
                  % (a_count, b_count))
            story("    %d of them away, and udp neither noticed nor slowed"
                  % (a_count - b_count))
            story("    down. That is the whole difference from tcp.")
            story()
            story("    The rate that got through was %d B/s against a cap of"
                  % b_rate)
            story("    100000. %s" % ("Within a few per cent, which is a shaper"
                                     " doing its job."
                                     if abs(b_rate - 100000) < 10000
                                     else "Above it, which is the shaper"
                                          " allowing a burst rather than"
                                          " metering every packet."))
        story()
        story("    This is why udp and not tcp. A rate cap and tcp argue")
        story("    with each other: tcp finds the ceiling and sits under")
        story("    it, so the measurement comes out at whatever the cap")
        story("    was and proves only that tcp works. udp does not back")
        story("    off, so the excess is visible as packets that entered")
        story("    the cable and never left it.")
        story()
        ok_rate = bool(b_count) and b_count < a_count
    finally:
        for w in wires:
            w.stop()
        # the cable clean again, whatever happened
        run(f"""
cloonix cli {NET} cnf cable A2B delay=0
cloonix cli {NET} cnf cable B2A delay=0
cloonix cli {NET} cnf cable A2B loss=0
cloonix cli {NET} cnf cable B2A loss=0
cloonix cli {NET} cnf cable A2B rate=0
cloonix cli {NET} cnf cable B2A rate=0
cloonix cli {NET} cnf cable A2B silentms=0
cloonix cli {NET} cnf cable B2A silentms=0
cloonix cli {NET} cnf cable A2B jitter=0
cloonix cli {NET} cnf cable B2A jitter=0
""", check=False)

    if not (ok_delay and ok_loss and ok_rate):
        failed("\nsomething did not show what it should,"
               " see the history"
               "\n  the history says where: on a terminal, CLOONIX_DEMO_STORY=1 prints it")

    story(f"""
the cable is left in place, and clean. Things to try:

  a satellite link, and the same ping caught at both ends -- half a second
  up and down, and every crossing visible on its own:
cloonix cli {NET} cnf cable A2B delay=250
cloonix cli {NET} cnf cable B2A delay=250
cloonix cli {NET} ssh hostA "ping -c 5 10.0.0.2"

  spoil ONE direction only, which is what an asymmetric link is,
  and watch the two halves of the round trip stop matching:
cloonix cli {NET} cnf cable A2B delay=200

  make it bursty rather than slow, which breaks things a rate cap does
  not:
cloonix cli {NET} cnf cable A2B silentms=300

  and run another demo across it. Every one of them has two sides that
  could have this cable in the middle, and a protocol that has never been
  asked what it does about a bad one.
""")

guarded(main, ["hostA", "hostB"])
