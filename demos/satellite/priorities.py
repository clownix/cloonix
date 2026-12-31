#!/usr/bin/env python3
r"""priorities - a call beside a download over a sat: its DSCP, then its own modcod.

    ./priorities.py [net]          the net defaults to nemo

One sat, a gateway and one terminal, as in internet.py; a web server
behind the gateway, a home behind the terminal; one subnet::

     web 10.0.0.1 --- lan_gw --- G1 [ sat sat1 ] T1 --- lan_st1 --- home 10.0.0.11

The gateway has five fifos, NM, EF, SIG, AF and BE, served in that
order; a frame goes in one by the pcp of its tag, or with dscp=on by
the DSCP of its IP header. ping -Q 0xb8 marks its echo requests EF,
DSCP 46, the mark of the voice; a plain ping is best effort:

  ACT 1  the forward carrier cut to 2 MHz, about 6 Mbit/s, and a
         download of the home filling it: the fifo of the gateway grows,
         and the pings of the web server, plain and EF, wait behind it,
         seconds.
  ACT 2  dscp=on on gw1: the EF pings go in the EF fifo, served first,
         and cross in 530 ms; the plain ones still wait their turn.
  ACT 3  the carrier back to 54 MHz, the download stopped, vcm=4:10:ef:
         a tenth of the symbols in QPSK-1/2 for the EF fifo; a fade of
         14 dB on the home, 3 s in every 6: the plain pings lost each
         time until the SAC of the home brings its modcod down, the EF
         ones never.

Image: proxy_trixie (nginx and curl)
Size:  2 containers, 2 lans, 1 sat

THE PACKET TO CATCH
-------------------
  The DSCP of the two pings, on the wire of the web server:

    cloonix cli nemo cnf web eth0 sniff=on
    cloonix cli nemo sniff web eth0 --dump icmp

  The plain echo requests with a tos of 0x0, the marked ones 0xb8: the
  same packets but for that byte, one served seconds before the other.
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the sat part in
# demos/lib/satlib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, item_show, median,
    need_image, needs_subuid, put, run, ssh, step, story, wait_answer)
from satlib import logged_on

HISTORY = """\
IP had a byte for the type of service in 1981. The Differentiated Services of
1998 gave it six bits, and Expedited Forwarding, EF, a queue served before the
others, for the voice. DVB-S2 added VCM: a part of the carrier at a fixed
modcod, beside the one that follows each terminal.

Today: the operators serve the voice first by its mark; VCM carries what must
be read in all weathers.
"""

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


def side_by_side(count, interval):
    """count pings of web to home, plain and marked EF at once: for each,
    the round trips in ms and the number lost."""
    out = ssh("web", f"ping -c {count} -i {interval} -W 15 10.0.0.11 "
                     f">/tmp/be.txt & ping -Q 0xb8 -c {count} -i {interval} "
                     f"-W 15 10.0.0.11 >/tmp/ef.txt & wait; cat /tmp/be.txt; "
                     f"echo =====; cat /tmp/ef.txt", check=False)
    parts = out.split("=====")
    if len(parts) != 2:
        sys.exit("the pings of web gave no two reports: %s" % out.strip())
    got = []
    for text in parts:
        m = re.search(r"(\d+) packets transmitted, (\d+) received", text)
        rtts = [float(x) for x in re.findall(r"time=([\d.]+) ms", text)]
        got.append((rtts, int(m.group(1)) - int(m.group(2)) if m else count))
    return got


def said(what, rtts, lost):
    story("      %-5s %s ms, %d lost" % (
        what, " ".join("%.0f" % v for v in rtts[:10]) or "none", lost))


def main():
    step("checking the net and the image")
    need_image("proxy_trixie")
    needs_subuid()
    story(HISTORY)
    story("""
     web 10.0.0.1 --- [ sat1 ] --- home 10.0.0.11

    A voice beside a download on one forward carrier: marked EF, then
    served first, then on a modcod that rides out a storm.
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

    step("act 1: a carrier of 2 MHz filled by a download")
    run(f"""
cloonix cli {NET} cnf sat1 gw1 fwd_bw=2000
cloonix cli {NET} ssh home "nohup curl -s -o /dev/null --max-time 80 http://10.0.0.1/big.bin </dev/null >/dev/null 2>&1 &"
""")
    time.sleep(25)
    (be, be_lost), (ef, ef_lost) = side_by_side(10, 1)
    queued = field(item_show("sat1")["gw1"], "queued")
    said("plain", be, be_lost)
    said("EF", ef, ef_lost)
    story("      gw1 queued=%s frames" % queued)
    story()
    story("    TCP fills what the receiver lets it: megabytes waiting in the")
    story("    BE fifo of the gateway, at 6 Mbit/s seconds of them. With")
    story("    dscp=off the mark of the voice is not read: both pings wait.")
    if not be or not ef or median(be) < 1200 or median(ef) < 1200:
        sys.exit("behind the download: plain %s ms, EF %s ms; more than "
                 "1200 ms both wanted" % (be, ef))
    hold()

    step("act 2: dscp=on on the gateway")
    run(f"cloonix cli {NET} cnf sat1 gw1 dscp=on")
    (be, be_lost), (ef, ef_lost) = side_by_side(10, 1)
    said("plain", be, be_lost)
    said("EF", ef, ef_lost)
    story()
    story("    EF goes in the EF fifo, served before BE at each tick of the")
    story("    forward link: the four crossings of the satellite and a frame")
    story("    or two. The plain ping still waits behind the download.")
    if not be or not ef or median(ef) > 900 or median(be) < 2 * median(ef):
        sys.exit("dscp=on: plain %s ms, EF %s ms; EF under 900 ms and plain "
                 "twice as long wanted" % (be, ef))
    hold()

    step("act 3: vcm=4:10:ef, a storm on the home")
    run(f"""
cloonix cli {NET} ssh home "pkill -x curl"
cloonix cli {NET} cnf sat1 gw1 fwd_bw=54000 vcm=4:10:ef
cloonix cli {NET} cnf sat1 st1 fade_down=onoff:3000:3000:14
""")
    time.sleep(4)
    (be, be_lost), (ef, ef_lost) = side_by_side(120, 0.2)
    story("      plain %d of 120 lost, EF %d of 120 lost" % (be_lost, ef_lost))
    st1 = item_show("sat1")["st1"]
    story("      st1 fwd_cn=%s modcod=%s fwd_lost=%s"
          % (field(st1, "fwd_cn"), field(st1, "modcod"),
             field(st1, "fwd_lost")))
    story()
    story("    At each fade the c/n of the home falls from 17 to 6 dB under")
    story("    the threshold of its modcod: its frames are lost until its")
    story("    next SAC, up to a second later, gets it a lower one. The EF")
    story("    frames go in QPSK-1/2 whatever the c/n, a threshold of 1 dB:")
    story("    none lost, at the price of a tenth of the carrier.")
    if ef_lost > 2 or be_lost < 4:
        failed("under the storm: plain %d lost, EF %d lost; 4 and more "
               "plain, 2 EF at most wanted" % (be_lost, ef_lost))
    run(f"cloonix cli {NET} cnf sat1 st1 fade_down=0")

    story(f"""
The sat is left in place, dscp=on, vcm=4:10:ef. Things to try:

  the parts of the forward carrier and their bbframes:
cloonix cli {NET} cnf sat1 show

  the same storm with a margin, no plain ping lost, the rate lower:
cloonix cli {NET} cnf sat1 fwd_margin=3
cloonix cli {NET} cnf sat1 st1 fade_down=onoff:3000:3000:14

  the voice by its tag rather than its DSCP, a pcp of 5:
cloonix cli {NET} cnf sat1 gw1 dscp=off
""")

if __name__ == "__main__":
    guarded(main, ["web", "home", "sat1"])
