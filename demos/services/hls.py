#!/usr/bin/env python3
r"""hls - adaptive video over HTTP: the picture follows the rate of the line

    ./hls.py [net]          the net defaults to nemo

A video server and a television behind one line, an a2b, its rate told
to fall and to come back::

     srv 10.0.0.1 --- lan_srv --- [ a2b line ] --- lan_tv --- tv 10.0.0.2

ffmpeg encodes a test picture once at three rates, 240p at 400 kbit/s,
480p at 1200, 720p at 2800, cuts each rendition in segments of 2 s of
fragmented MP4 and writes its manifests: master.m3u8 lists the three
renditions of HLS, each with its own playlist of segments; nginx serves
them. The television, abrplay, the hlsdemux2 of GStreamer with no
screen, reads the master playlist, fetches the segments one after the
other, measures the rate of each download and takes the best rendition
that fits in 80% of it; it holds 6 s of video ahead. One playback of
96 s, the line changed every 24 s under it:

  ACT 1  a line of 10 Mbit/s: the player starts on the first rendition
         of the master playlist and climbs to 720p.
  ACT 2  2 Mbit/s: it measures the line, falls to 480p; the picture
         follows once the 6 s it holds are shown.
  ACT 3  640 kbit/s: 240p, the only rendition that fits.
  ACT 4  10 Mbit/s again: back up to 720p.

Image: media_trixie (nginx, ffmpeg, GStreamer, abrplay)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
  The GET of each segment by the television, its rendition in its name,
  chunk-stream0 to 2:

    cloonix cli nemo cnf tv eth0 sniff=on
    cloonix cli nemo sniff tv eth0 --dump tcp port 80
"""
import os
import re
import sys
import time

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
The first players of the web kept a connection per viewer, at a rate the
server chose. Move Networks, around 2007, cut the video in small files at
several rates, the player choosing the next one. Apple published HTTP Live
Streaming in 2009. Since CMAF, of 2018, the same files serve HLS and DASH.

Today: most of the traffic that comes down the internet is video, fetched this
way from caches.
"""

ADDR = {"srv": "10.0.0.1", "tv": "10.0.0.2"}
ACT = 24
SIZES = {"426x240": "240p", "854x480": "480p", "1280x720": "720p"}


def played():
    """The lines of abrplay on tv so far: (seconds of its run, text)."""
    out = ssh("tv", "cat /tmp/play.log", check=False)
    got = []
    for l in out.splitlines():
        m = re.match(r"\s*([\d.]+) s  (.*)", l)
        if m:
            got.append((float(m.group(1)), m.group(2)))
    return got


def picture_at(lines, t):
    """The picture shown at t seconds of the run."""
    shown = None
    for at, text in lines:
        if at <= t and text.startswith("picture "):
            shown = text.split()[1]
    return shown


def served(seen):
    """The segments srv served of each rendition since seen, the counts
    so far."""
    out = ssh("srv", "cut -d ' ' -f 7 /var/log/nginx/access.log",
              check=False)
    now = [sum("chunk-stream%d-" % k in l for l in out.splitlines())
           for k in range(3)]
    return [n - s for n, s in zip(now, seen)], now


def told(lines, start, end, seen, want):
    """The lines of the player in an act, the segments srv served, the
    picture at its end, which must be want."""
    for at, text in lines:
        if start <= at < end and not text.startswith("measured"):
            story("      %5.1f s  %s" % (at, text))
    last = [(at, text) for at, text in lines
            if start <= at < end and text.startswith("measured")]
    if last:
        story("      %5.1f s  %s" % last[-1])
    got, seen = served(seen)
    story("      srv served %d segments of 240p, %d of 480p, %d of 720p"
          % tuple(got))
    story()
    shown = picture_at(lines, end - 1)
    if shown != want:
        failed("at %d s of the playback the picture %s, %s wanted"
               % (end - 1, shown, want))
    return seen


def main():
    step("checking the net and the image")
    need_image("media_trixie")
    story(HISTORY)
    story("""
     srv 10.0.0.1 --- lan_srv --- [ line ] --- lan_tv --- tv 10.0.0.2

    A video server, a line whose rate falls then comes back, a
    television choosing its picture from what the line gives.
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
""")

    step("the video: three renditions, segments of 2 s, two manifests")
    out = ssh("srv", "mediapack /var/www/html/vod 100 && nginx")
    story("      " + out.strip().splitlines()[-1])
    out = ssh("tv", "curl -s http://10.0.0.1/vod/master.m3u8")
    story()
    for l in out.splitlines():
        if l.startswith("#EXT-X-STREAM-INF") or l.endswith(".m3u8"):
            story("      " + l)
    story()
    story("    The master playlist: one line per rendition, its bandwidth and")
    story("    its resolution, then its playlist of segments; the manifest.mpd")
    story("    of DASH beside it lists the same segments.")
    if out.count("#EXT-X-STREAM-INF") != 3:
        sys.exit("the master playlist of srv holds %d renditions, 3 wanted"
                 % out.count("#EXT-X-STREAM-INF"))
    hold()

    step("act 1: a line of 10 Mbit/s, the player climbs")
    run(f"""
cloonix cli {NET} cnf line A2B rate=1250
cloonix cli {NET} ssh tv "abrplay http://10.0.0.1/vod/master.m3u8 {4 * ACT} </dev/null >/tmp/play.log 2>&1 &"
""")
    t0 = time.time()
    time.sleep(ACT)
    seen = told(played(), 0, ACT, [0, 0, 0], "1280x720")
    story("    The player starts on the first rendition its master playlist")
    story("    lists, measures the first segments, then takes 720p: 2.8 Mbit/s")
    story("    fit in 80% of the line.")

    step("act 2: 2 Mbit/s")
    run(f"cloonix cli {NET} cnf line A2B rate=250")
    time.sleep(max(0, t0 + 2 * ACT - time.time()))
    seen = told(played(), ACT, 2 * ACT, seen, "854x480")
    story("    The download of a segment of 720p takes longer than the 2 s it")
    story("    shows: the player measures 2 Mbit/s and takes 480p, 1.2 Mbit/s;")
    story("    the 6 s it held of 720p are shown first.")
    hold()

    step("act 3: 640 kbit/s")
    run(f"cloonix cli {NET} cnf line A2B rate=80")
    time.sleep(max(0, t0 + 3 * ACT - time.time()))
    seen = told(played(), 2 * ACT, 3 * ACT, seen, "426x240")
    story("    Only 240p, 400 kbit/s, fits in what is left.")
    hold()

    step("act 4: 10 Mbit/s again")
    run(f"cloonix cli {NET} cnf line A2B rate=1250")
    time.sleep(max(0, t0 + 4 * ACT + 2 - time.time()))
    lines = played()
    told(lines, 3 * ACT, 4 * ACT, seen, "1280x720")
    summary = ssh("tv", "tail -n 1 /tmp/play.log", check=False).strip()
    story("      " + summary)
    story()
    story("    The segments of 240p come in a fraction of their 2 s: the")
    story("    player measures the line again and climbs back to 720p.")

    story(f"""
The two containers are left in place, the line at 10 Mbit/s. Things to
try:

  the GET of each segment, its rendition in its name:
cloonix cli {NET} cnf tv eth0 sniff=on
cloonix cli {NET} ssh tv "abrplay http://10.0.0.1/vod/master.m3u8 30"

  the same segments under DASH, its manifest in XML:
cloonix cli {NET} ssh tv "abrplay http://10.0.0.1/vod/manifest.mpd 30"

  a line of 1 Mbit/s and 100 ms each way:
cloonix cli {NET} cnf line A2B rate=125
cloonix cli {NET} cnf line A2B delay=100
""")

if __name__ == "__main__":
    guarded(main, ["srv", "tv", "line"])
