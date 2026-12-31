#!/usr/bin/env python3
r"""live - a live stream of HLS: the delay of a viewer is the segment

    ./live.py [net]          the net defaults to nemo

A camera and its server, a viewer behind one line, an a2b::

     srv 10.0.0.1 --- lan_srv --- [ a2b line ] --- lan_tv --- tv 10.0.0.2

ffmpeg plays the camera: a test picture in real time, encoded as it
comes, cut in segments of fragmented MP4, its playlist live.m3u8
rewritten at each one: the last six segments, each with the time of its
first picture, EXT-X-PROGRAM-DATE-TIME; nginx serves them. The viewer
asks the playlist four times a second and notes when each segment
appears: a segment is listed once it is closed, so that its first
picture reaches the viewer no sooner than its duration after the camera:

  ACT 1  segments of 6 s: each listed about 6 s after its first
         picture, a player three segments behind about 24 s late.
  ACT 2  segments of 1 s: listed about 1 s after, the delay of a
         player some 4 s, six requests where there was one.
  ACT 3  the window: the playlist slides, its sequence number goes up,
         and a segment of the first minute is gone from the server, 404.

Image: media_trixie (nginx, ffmpeg)
Size:  2 containers, 2 lans, 1 a2b

THE PACKET TO CATCH
-------------------
  The GET of the playlist by the viewer, four a second, and the segments
  it lists:

    cloonix cli nemo cnf tv eth0 sniff=on
    cloonix cli nemo sniff tv eth0 --dump tcp port 80
"""
import datetime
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
    NET, erase_net, failed, guarded, hold, median, need_image, run, ssh,
    step, story, wait_answer)

HISTORY = """\
A server lists a segment once it is closed, and a player starts three segments
behind the end: with those of 10 s that Apple first advised in 2009, a viewer
was half a minute late. Apple advised 6 s in 2016, and gave a low latency HLS
in 2019, with parts of a fraction of a second.

Today: the live channels have segments of 2 to 6 s, and the low latency forms
where seconds count.
"""

ADDR = {"srv": "10.0.0.1", "tv": "10.0.0.2"}
PDT = re.compile(r"#EXT-X-PROGRAM-DATE-TIME:(\S+)")
SEQ = re.compile(r"#EXT-X-MEDIA-SEQUENCE:(\d+)")


def camera(seconds):
    """ffmpeg in srv, from nothing, segments of seconds: a picture of
    640x360 at 25 a second, a key picture each second, live.m3u8 the last
    six segments."""
    ssh("srv", "pkill -x ffmpeg; sleep 1; rm -rf /var/www/html/live; "
               "mkdir -p /var/www/html/live")
    ssh("srv", "nohup ffmpeg -nostdin -loglevel error -re -f lavfi -i "
               "testsrc2=size=640x360:rate=25 -c:v libx264 -preset veryfast "
               "-g 25 -keyint_min 25 -sc_threshold 0 -b:v 800k -f hls "
               "-hls_time %d -hls_list_size 6 -hls_segment_type fmp4 "
               "-hls_flags delete_segments+program_date_time+"
               "independent_segments /var/www/html/live/live.m3u8 "
               "</dev/null >/tmp/camera.log 2>&1 &" % seconds)


def watch(seconds):
    """The playlist asked by tv four times a second for that long: for
    each segment that appears, the seconds between its first picture and
    the moment it is listed."""
    out = ssh("tv", "end=$(($(date +%%s) + %d)); while [ $(date +%%s) -lt "
                    "$end ]; do echo now $(date +%%s.%%N); curl -s -m 2 "
                    "http://10.0.0.1/live/live.m3u8 | grep "
                    "PROGRAM-DATE-TIME | tail -1; sleep 0.25; done"
              % seconds, check=False, timeout=seconds + 30)
    now, last, late = None, None, []
    for line in out.splitlines():
        if line.startswith("now "):
            now = float(line.split()[1])
            continue
        m = PDT.match(line.strip())
        if not m or now is None or m.group(1) == last:
            continue
        first = last is None
        last = m.group(1)
        if not first:
            t = datetime.datetime.strptime(last, "%Y-%m-%dT%H:%M:%S.%f%z")
            late.append(now - t.timestamp())
    return late


def playlist():
    return ssh("tv", "curl -s -m 2 http://10.0.0.1/live/live.m3u8",
               check=False)


def main():
    step("checking the net and the image")
    need_image("media_trixie")
    story(HISTORY)
    story("""
     srv 10.0.0.1 --- lan_srv --- [ a2b line ] --- lan_tv --- tv 10.0.0.2

    A camera on srv, a viewer on tv: how late the viewer sees it.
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

    step("two containers, the line, their lans")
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
cloonix cli {NET} ssh srv "nginx"
""")

    step("act 1: segments of 6 s, the viewer 6 s behind at best")
    camera(6)
    time.sleep(8)
    late6 = watch(40)
    if len(late6) < 4 or not 5.5 < median(late6) < 8:
        failed("segments of 6 s: listed %s s after their first picture, "
               "4 or more of 5.5 to 8 s wanted"
               % ["%.1f" % x for x in late6])
    else:
        story()
        story("      segments of 6 s: %d listed, each %s s after its first "
              "picture" % (len(late6), ", ".join("%.1f" % x for x in late6)))
        story()
        story("    A segment is listed once ffmpeg has closed it: its first")
        story("    picture is 6 s old when the viewer can fetch it. RFC 8216")
        story("    has a player start no closer than three segments from the")
        story("    end of the playlist: some 24 s behind the camera.")
    hold()

    step("act 2: segments of 1 s, the viewer 1 s behind at best")
    camera(1)
    time.sleep(4)
    late1 = watch(12)
    if len(late1) < 8 or not 0.8 < median(late1) < 2.5 or \
       (late6 and median(late1) > median(late6) / 3):
        failed("segments of 1 s: listed %s s after their first picture, 8 "
               "or more of 0.8 to 2.5 s wanted, a third of those of 6 s"
               % ["%.1f" % x for x in late1])
    else:
        story()
        story("      segments of 1 s: %d listed, a median of %.1f s after "
              "the first picture, %.1f s with segments of 6 s"
              % (len(late1), median(late1),
                 median(late6) if late6 else 0))
        story()
        story("    Three segments of 1 s before the end: a player some 4 s")
        story("    behind.")
        story("    The price: a playlist and a segment to fetch every second")
        story("    instead of every 6 s, and a key picture each second.")
    hold()

    step("act 3: the window slides, its first segments gone")
    first = SEQ.search(playlist())
    time.sleep(8)
    text = playlist()
    later = SEQ.search(text)
    names = re.findall(r"^(live\d+\.m4s)$", text, re.M)
    gone = ssh("tv", "curl -s -o /dev/null -w '%{http_code}' "
                     "http://10.0.0.1/live/live0.m4s", check=False).strip()
    if not first or not later or int(later.group(1)) <= int(first.group(1)) \
       or len(names) != 6 or gone != "404":
        failed("the window: the sequence %s then %s, growing wanted, %d "
               "segments listed, 6 wanted, live0.m4s answered %s, 404 "
               "wanted" % (first and first.group(1),
                           later and later.group(1), len(names), gone))
    else:
        story()
        story("      EXT-X-MEDIA-SEQUENCE %s then %s 8 s later, %d segments "
              "listed, %s to %s; live0.m4s: %s"
              % (first.group(1), later.group(1), len(names), names[0],
                 names[-1], gone))
        story()
        story("    The playlist of a live stream is a window: the oldest")
        story("    segment leaves it as a new one comes, and ffmpeg deletes")
        story("    its file. A viewer who joins late starts in the window,")
        story("    never at the first picture.")
    ssh("srv", "pkill -x ffmpeg", check=False)

    story(f"""
The two machines are left in place, the camera stopped. Things to try:

  the camera again, segments of 2 s, and the playlist each second:
cloonix cli {NET} ssh srv "nohup ffmpeg -re -f lavfi -i testsrc2 -c:v libx264 -g 25 -f hls -hls_time 2 -hls_flags delete_segments+program_date_time /var/www/html/live/live.m3u8 </dev/null >/tmp/camera.log 2>&1 &"
cloonix cli {NET} ssh tv "curl -s http://10.0.0.1/live/live.m3u8"

  a line of 300 ms: the delay of every fetch added to that of the segment:
cloonix cli {NET} cnf line A2B delay=300
""")

if __name__ == "__main__":
    guarded(main, ["srv", "tv", "line"])
