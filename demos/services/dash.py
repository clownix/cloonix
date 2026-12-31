#!/usr/bin/env python3
r"""dash - DASH, its manifest in XML; then a video started across a satellite

    ./dash.py [net]          the net defaults to nemo

A video server and a television behind one line, an a2b of 10 Mbit/s,
then told the delay of a geostationary satellite::

     srv 10.0.0.1 --- lan_srv --- [ a2b line ] --- lan_tv --- tv 10.0.0.2

The segments of hls.py, 2 s of fragmented MP4 at three rates, under
their other manifest, manifest.mpd of MPEG-DASH: an AdaptationSet of
video, a Representation per rate, the names of the segments given by a
SegmentTemplate. The television, abrplay, plays it with the dashdemux2
of GStreamer:

  ACT 1  the manifest read: its three Representations; then 20 s of
         playback on the line of 10 Mbit/s: the first picture shown at
         once, 720p soon after.
  ACT 2  280 ms each way, a geostationary satellite: the same playback,
         its first picture seconds later, the TCP connection, the
         manifest, the initialisation segment and the first segment each
         a round trip or several; the rate the player measures well
         under the 10 Mbit/s of the line.

Image: media_trixie (nginx, ffmpeg, GStreamer, abrplay)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
  The SYN of the television, the GET of the manifest, then of the first
  segment, each half a second after the one before:

    cloonix cli nemo cnf tv eth0 sniff=on
    cloonix cli nemo sniff tv eth0 --dump tcp port 80
"""
import os
import re
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, run, ssh, step,
    story, wait_answer)

HISTORY = """\
MPEG published DASH in April 2012: a manifest in XML, the segments named by a
template. Under it, TCP grows its window one round trip at a time and starts
again after a silence: across a geostationary satellite, half a second each.
The operators split TCP with a proxy at each end of the hop.

Today: DASH carries the video of most players that are not of Apple.
"""

ADDR = {"srv": "10.0.0.1", "tv": "10.0.0.2"}


def playback(secs):
    """abrplay of the manifest on tv: its first picture, the pictures, the
    last rate it measured, its summary."""
    out = ssh("tv", "abrplay http://10.0.0.1/vod/manifest.mpd %d" % secs,
              check=False)
    first, rate, summary = None, None, ""
    for l in out.splitlines():
        m = re.match(r"\s*([\d.]+) s  (.*)", l)
        if m and m.group(2) == "first picture shown" and first is None:
            first = float(m.group(1))
        if m and m.group(2).startswith("measured"):
            rate = float(m.group(2).split()[1])
        if m and not m.group(2).startswith("measured"):
            story("      %5.1f s  %s" % (float(m.group(1)), m.group(2)))
        if l.startswith("summary"):
            summary = l
    story("      the last rate measured: %s Mbit/s" % rate)
    story("      " + summary)
    story()
    if first is None:
        sys.exit("the television showed no picture in %d s:\n%s"
                 % (secs, out.strip()[-600:]))
    return first, rate


def main():
    step("checking the net and the image")
    need_image("media_trixie")
    story(HISTORY)
    story("""
     srv 10.0.0.1 --- lan_srv --- [ line ] --- lan_tv --- tv 10.0.0.2

    A video under DASH, on a line on the ground, then across a
    satellite.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv x=-380 y=0
cloonix cli {NET} cnf lan_srv x=-190 y=0
cloonix cli {NET} cnf line x=0 y=0
cloonix cli {NET} cnf lan_tv x=190 y=0
cloonix cli {NET} cnf tv x=380 y=0
cloonix cli {NET} cnf line A angle=270
cloonix cli {NET} cnf line B angle=90
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf tv eth0 angle=270
""")

    step("the two containers, the line between them")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 media_trixie
cloonix cli {NET} add cnt tv eth=1 media_trixie
cloonix cli {NET} add a2b line
cloonix cli {NET} plug srv eth0 lan_srv
cloonix cli {NET} plug tv eth0 lan_tv
cloonix cli {NET} plug line A lan_srv
cloonix cli {NET} plug line B lan_tv
""")
    wait_answer("srv")
    wait_answer("tv")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 10.0.0.1/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh tv "ip addr add 10.0.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} cnf line A2B rate=1250
cloonix cli {NET} cnf line B2A rate=1250
""")
    out = ssh("srv", "mediapack /var/www/html/vod 60 && nginx")
    story("      " + out.strip().splitlines()[-1])

    step("act 1: the manifest, then a playback on the ground")
    out = ssh("tv", "curl -s http://10.0.0.1/vod/manifest.mpd")
    story()
    for l in out.splitlines():
        l = l.strip()
        if l.startswith("<AdaptationSet") or l.startswith("<Representation") \
           or l.startswith("<SegmentTemplate"):
            story("      " + re.sub(r'\s+(xmlns|sar|par|frameRate|'
                                    r'segmentAlignment|bitstreamSwitching|'
                                    r'startWithSAP)="[^"]*"', "", l)[:150])
    story()
    if out.count("<Representation") != 3:
        failed("the manifest of srv holds %d Representations, 3 wanted"
               % out.count("<Representation"))
    first1, rate1 = playback(20)
    story("    An AdaptationSet of video, a Representation per rate, each")
    story("    segment named by its template, $RepresentationID$ and")
    story("    $Number$. On the ground the first picture comes %.1f s after"
          % first1)
    story("    the start.")
    hold()

    step("act 2: 280 ms each way, a geostationary satellite")
    run(f"""
cloonix cli {NET} cnf line A2B delay=280
cloonix cli {NET} cnf line B2A delay=280
""")
    first2, rate2 = playback(30)
    if first2 < first1 + 1.5:
        failed("the first picture %.1f s after the start across the "
               "satellite, 1.5 s more than the %.1f s of the ground wanted"
               % (first2, first1))
    else:
        story("    The first picture %.1f s after the start, against %.1f: the"
              % (first2, first1))
        story("    TCP handshake, the GET of the manifest, of the initialisation")
        story("    segment, of the first segment, each a round trip of 0.56 s or,")
        story("    for the segment, several, its window growing from 10 packets.")
        story("    The rate measured, %s Mbit/s against %s: TCP starts its window"
              % (rate2, rate1))
        story("    again after each pause of the player.")

    story(f"""
The two containers are left in place, the line across the satellite.
Things to try:

  each round trip of the start in the capture of the television:
cloonix cli {NET} cnf tv eth0 sniff=on
cloonix cli {NET} ssh tv "abrplay http://10.0.0.1/vod/manifest.mpd 20"

  no restart of the window after an idle time on srv:
cloonix cli {NET} ssh srv "sysctl -w net.ipv4.tcp_slow_start_after_idle=0"

  the satellite gone:
cloonix cli {NET} cnf line A2B delay=0
cloonix cli {NET} cnf line B2A delay=0
""")

if __name__ == "__main__":
    guarded(main, ["srv", "tv", "line"])
