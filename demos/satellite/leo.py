#!/usr/bin/env python3
r"""leo - the pass of a low orbit satellite, then the gap of the handover.

    ./leo.py [net]                 the net defaults to nemo

One sat, a gateway and one terminal, as in internet.py; a web server
behind the gateway, a home behind the terminal; one subnet::

     web 10.0.0.1 --- lan_gw --- G1 [ sat sat1 ] T1 --- lan_st1 --- home 10.0.0.11

A satellite 1200 km up crosses the sky of the home in a quarter of an
hour, from 10 degrees above the horizon to the zenith and down again:
3131 km away, then 1200 km, then 3131 km, the delay of each crossing
10.4 ms, then 4 ms, then 10.4 ms. When it sets, the antenna of the home
turns to the next satellite of its plane, rising behind it: for half a
second the home hears nothing and sends nothing. The demo plays the pass
twenty times faster than the sky, 45 s, over and over, a delay file on
both stations and a fade of 30 dB for 500 ms at the end of each pass:

  ACT 1  ten pings a second for 50 s: the round trip of the horizon,
         some 60 ms, down to 40 ms at the zenith and back up; the pings
         of the handover lost.
  ACT 2  a download at 8 Mbit/s across a handover: its rate every half
         second, nothing for more than half a second, then more than
         its rate while it catches up; the server retransmits, its
         retransmission timer of 200 ms at least shorter than the gap.

Image: proxy_trixie (nginx and curl)
Size:  2 containers, 2 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The segments of the server around the gap, on its wire:

    cloonix cli nemo cnf web eth0 sniff=on
    cloonix cli nemo sniff web eth0 --dump tcp port 80

  Nothing acknowledged for half a second, then one segment sent again,
  alone, when its timer expires; then two, four, the slow start.
"""
import os
import re
import sys
import tempfile

# What every demo shares is in demos/lib/demolib.py, the sat part in
# demos/lib/satlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, median, need_image,
    needs_subuid, put, run, ssh, step, story, wait_answer)
from satlib import logged_on

HISTORY = """\
Iridium opened in 1998 with 66 satellites 780 km up. Starlink launched its
first sixty, at 550 km, in 2019; measurements of 2023 found its terminals
given another satellite every 15 s, each change a step of the delay and a
burst of losses.

Today: a dish follows a satellite for seconds or minutes, then takes the next
one, and TCP pays for the hole between.
"""

# the delay of a station to a satellite 1200 km up passing overhead, from
# 10 degrees of elevation to the zenith and back, 875 s played in 45 s
PASS = """\
# <seconds> <ms from the station to the satellite>
0      10.44
4.5     8.71
9       7.06
13.5    5.58
18      4.45
22.5    4.00
27      4.45
31.5    5.58
36      7.06
40.5    8.71
45     10.44
loop
"""
PERIOD = 45.0
NGINX_CONF = """user root;
worker_processes 1;
error_log /var/log/nginx/error.log;
pid /run/nginx.pid;
events { worker_connections 64; }
http {
    access_log off;
    server {
        listen 80 default_server;
        root /var/www/html;
    }
}
"""
REPLY = re.compile(r"^\[([\d.]+)\] .*icmp_seq=(\d+) .*time=([\d.]+) ms")


def lost_runs(seqs, count):
    """The runs of the sequence numbers missing among 1..count, a gap of
    two received at most inside a run."""
    runs = []
    for s in range(1, count + 1):
        if s in seqs:
            continue
        if runs and s - runs[-1][-1] <= 3:
            runs[-1].append(s)
        else:
            runs.append([s])
    return runs


def the_pass():
    """Ten pings a second for 50 s: the round trip by the time since the
    last handover, by 5 s, and the runs of pings lost."""
    out = ssh("home", "ping -D -n -i 0.1 -c 500 -W 2 10.0.0.1", check=False)
    sent = {}
    for line in out.splitlines():
        m = REPLY.match(line)
        if m:
            sent[int(m.group(2))] = (float(m.group(1)) -
                                     float(m.group(3)) / 1000.0,
                                     float(m.group(3)))
    runs = lost_runs(sent, 500)
    if not sent or not runs:
        sys.exit("%d of 500 pings answered, %d holes: 400 and more, a hole "
                 "for the handover wanted" % (len(sent), len(runs)))
    if len(sent) < 400:
        failed("%d of 500 pings answered, 400 and more wanted" % len(sent))
    first = min(sent)
    t0 = sent[first][0] - (first - 1) * 0.1
    gap_end = t0 + runs[0][-1] * 0.1
    bins = [[] for _ in range(9)]
    for seq, (t, rtt) in sent.items():
        bins[min(8, int(((t - gap_end) % PERIOD) / 5.0))].append(rtt)
    return [median(b) for b in bins], runs


def rates():
    """A download of the home at 1 MB/s for 50 s, its bytes every half
    second: the rates in Mbit/s, each with the second it ends at."""
    out = ssh("home", "curl -s -o /dev/null --max-time 55 --limit-rate 1M "
                      "http://10.0.0.1/big.bin & for i in $(seq 100); do "
                      "echo $(date +%s.%N) "
                      "$(cat /sys/class/net/eth0/statistics/rx_bytes); "
                      "sleep 0.5; done; wait", check=False)
    pts = [tuple(float(w) for w in l.split()) for l in out.splitlines()
           if re.match(r"^[\d.]+ \d+$", l.strip())]
    if len(pts) < 90:
        sys.exit("the bytes of home read %d times, 90 and more wanted"
                 % len(pts))
    return [((b2 - b1) * 8 / (t2 - t1) / 1e6, t2 - pts[0][0])
            for (t1, b1), (t2, b2) in zip(pts, pts[1:])]


def sent_again():
    """The segments the server sent again and its probes of a closed
    window, since its start."""
    out = ssh("web", "nstat -az TcpRetransSegs TcpExtTCPWinProbe",
              check=False)
    again = re.search(r"TcpRetransSegs\s+(\d+)", out)
    probes = re.search(r"TcpExtTCPWinProbe\s+(\d+)", out)
    if not (again and probes):
        sys.exit("no TcpRetransSegs, no TcpExtTCPWinProbe in nstat of web: %s"
                 % out.strip())
    return int(again.group(1)), int(probes.group(1))


def main():
    step("checking the net and the image")
    need_image("proxy_trixie")
    needs_subuid()
    story(HISTORY)
    story("""
     web 10.0.0.1 --- [ sat1 ] --- home 10.0.0.11

    A satellite 1200 km up crossing the sky of the home, then the next
    one: the delay of each crossing follows the distance, and the
    handover leaves a hole.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf web x=-320 y=0
cloonix cli {NET} cnf lan_gw x=-160 y=0
cloonix cli {NET} cnf sat1 x=0 y=0
cloonix cli {NET} cnf lan_st1 x=160 y=0
cloonix cli {NET} cnf home x=320 y=0
cloonix cli {NET} cnf web eth0 angle=90
cloonix cli {NET} cnf sat1 gw1 angle=270
cloonix cli {NET} cnf sat1 st1 angle=90
cloonix cli {NET} cnf home eth0 angle=270
""")

    step("two containers, the sat, their lans, a web server")
    run(f"""
cloonix cli {NET} add cnt web eth=1 proxy_trixie
cloonix cli {NET} add cnt home eth=1 proxy_trixie
cloonix cli {NET} plug web eth0 lan_gw
cloonix cli {NET} plug home eth0 lan_st1
""")
    wait_answer("web")
    wait_answer("home")
    run(f"""
cloonix cli {NET} ssh web "ip addr add 10.0.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh home "ip addr add 10.0.0.11/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh web "mkdir -p /etc/nginx /var/log/nginx /var/lib/nginx /var/www/html"
cloonix cli {NET} ssh web "dd if=/dev/urandom of=/var/www/html/big.bin bs=1M count=64 2>/dev/null"
""")
    put("web", "/etc/nginx/nginx.conf", NGINX_CONF)
    run(f"""
cloonix cli {NET} ssh web "nginx </dev/null >/dev/null 2>&1"
cloonix cli {NET} add sat sat1 gateways=1 terminals=1
cloonix cli {NET} plug sat1 gw1 lan_gw
cloonix cli {NET} plug sat1 st1 lan_st1
""")
    logged_on("sat1", ("st1",))
    run(f'cloonix cli {NET} ssh home "ping -c 1 -W 4 10.0.0.1"', check=False)

    step("the pass on both stations, the handover at its end")
    path = os.path.join(tempfile.gettempdir(), "cloonix_%s_pass.txt" % NET)
    with open(path, "w") as f:
        f.write(PASS)
    story("""
    The file %s, a point every 4.5 s, a straight line between
    two, played again from its start at its last point:

%s""" % (path, "\n".join("      " + l for l in PASS.splitlines())))
    run(f"""
cloonix cli {NET} cnf sat1 gw1 delay={path}
cloonix cli {NET} cnf sat1 st1 delay={path}
cloonix cli {NET} cnf sat1 st1 fade_up=onoff:500:44500:30 fade_down=onoff:500:44500:30
""")
    story()
    story("    onoff:500:44500:30: 44.5 s clear, then 500 ms 30 dB under,")
    story("    nothing decoded either way: the antenna of the home turning")
    story("    to the next satellite.")
    hold()

    step("act 1: ten pings a second over a pass")
    bins, runs = the_pass()
    story("      since the handover   round trip")
    for k, rtt in enumerate(bins):
        story("      %2d to %2d s          %s" % (
            5 * k, 5 * k + 5 if k < 8 else 45,
            "%3.0f ms" % rtt if rtt is not None else "  none"))
    story("      lost: %s" % ", ".join("%d pings from icmp_seq %d"
                                        % (len(r), r[0]) for r in runs))
    story()
    story("    Four crossings a ping, the home and the gateway each up and")
    story("    down: four times 10.4 ms at the horizon, four times 4 ms at")
    story("    the zenith, the frames of the sat on top. Then half a second")
    story("    of nothing: five pings and their replies lost.")
    if any(b is None for b in bins) or \
       max(bins[0], bins[8]) - bins[4] < 10:
        failed("the round trips by 5 s since the handover %s: 10 ms more "
               "at the horizon than at the zenith wanted" % bins)
    if any(not 3 <= len(r) <= 12 for r in runs) or len(runs) > 2:
        failed("the pings lost by run %s: 3 to 12 a handover wanted"
               % [len(r) for r in runs])
    hold()

    step("act 2: a download at 8 Mbit/s across a handover")
    again0, probes0 = sent_again()
    got = rates()
    again, probes = sent_again()
    again, probes = again - again0, probes - probes0
    mid = got[4:-2]
    usual = median([r for r, _ in mid])
    k = min(range(len(mid)), key=lambda i: mid[i][0])
    for rate, t in mid[max(0, k - 4):k + 6]:
        story("      %5.1f s  %-24s %5.1f Mbit/s"
              % (t, "#" * int(round(12 * rate / usual)), rate))
    story("      %d segments sent again by the server, %d probes of its window"
          % (again, probes))
    story()
    story("    The rate of curl, 1 MB/s, then the hole: the segments in")
    story("    flight and their acknowledgements lost. The timer of the")
    story("    server, 200 ms at least, expires inside the gap, its")
    story("    retransmission is lost too and the timer doubles; when the")
    story("    first one passes, TCP starts again from one segment and the")
    story("    data held behind come in a burst. When the hole takes only the")
    story("    word of curl that its window is open again, nothing is sent")
    story("    again: the server asks, a probe a timer.")
    if mid[k][0] > 0.5 * usual or again + probes < 1:
        failed("the lowest half second at %.1f Mbit/s against %.1f, %d "
               "segments sent again and %d probes of the window: under half "
               "and one of either wanted" % (mid[k][0], usual, again, probes))
    run(f"cloonix cli {NET} cnf sat1 st1 fade_up=0 fade_down=0")

    story(f"""
The sat is left in place, the pass going on, the handover gap removed.
Things to try:

  a terminal of two antennas, the next satellite taken before the last
  one is left: the pass alone, no hole; the gap back:
cloonix cli {NET} ssh home "ping -i 0.2 -c 300 10.0.0.1"
cloonix cli {NET} cnf sat1 st1 fade_up=onoff:500:44500:30 fade_down=onoff:500:44500:30

  the pass of a satellite 550 km up, from 25 degrees, a file of your own,
  printf then the cnf:
printf '0 3.75\\n7 1.83\\n14 3.75\\nloop\\n' > /tmp/pass550.txt
cloonix cli {NET} cnf sat1 delay=/tmp/pass550.txt

  the delay now of each station, delay= of show:
cloonix cli {NET} cnf sat1 show
""")

if __name__ == "__main__":
    guarded(main, ["web", "home", "sat1"])
