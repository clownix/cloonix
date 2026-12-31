#!/usr/bin/python3
"""abrplay - a player of HLS or DASH with no screen, for the streaming demos
of cloonix: GStreamer plays the manifest with its adaptive demuxer,
hlsdemux2 or dashdemux2, decodes the video in real time and shows it to no
one, and tells what a viewer would see.

    abrplay <url of a .m3u8 or a .mpd> <seconds>

Every 2 s a line: the rate the demuxer measures on its downloads, the
video it holds ahead; each rendition it chooses a line, its playlist and
its rate; each change of the picture a line, its size; each stall of the
playback a line. Then one line of summary the demos read:

    summary pictures=<WxH>:<s>,... stalls=<n> stalled=<s> switches=<n>

The demuxer keeps 6 s of video ahead, not its 30 by default, so that it
adapts within seconds of a change of the network, as a phone does.
"""
import os
import sys
import time

os.environ.setdefault("GST_DEBUG", "0")
import gi                                       # noqa: E402
gi.require_version("Gst", "1.0")
from gi.repository import GLib, Gst             # noqa: E402

AHEAD = 6 * Gst.SECOND if hasattr(Gst, "SECOND") else 6000000000


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: abrplay <url of a .m3u8 or a .mpd> <seconds>")
    url, secs = sys.argv[1], float(sys.argv[2])
    Gst.init(None)
    play = Gst.ElementFactory.make("playbin3", "play")
    if play is None:
        sys.exit("abrplay: no playbin3, gstreamer1.0-plugins-base missing")
    vsink = Gst.ElementFactory.make("fakesink", "video")
    vsink.set_property("sync", True)
    play.set_property("video-sink", vsink)
    play.set_property("audio-sink", Gst.ElementFactory.make("fakesink", "a"))
    play.set_property("uri", url)
    t0 = time.time()
    state = {"size": None, "since": t0, "shown": {}, "stalls": 0,
             "stalled": 0.0, "stall_t": None, "switches": 0,
             "playing": False, "demux": None}

    def now():
        return time.time() - t0

    def setup(_bin, elem):
        f = elem.get_factory()
        if f and f.get_name() in ("hlsdemux2", "dashdemux2", "hlsdemux",
                                  "dashdemux"):
            for prop, val in (("high-watermark-time", AHEAD),
                              ("max-buffering-time", AHEAD)):
                if elem.find_property(prop):
                    elem.set_property(prop, val)
            state["demux"] = elem
            print("%6.1f s  %s" % (now(), f.get_name()), flush=True)

    def tick():
        d = state["demux"]
        if d is not None and d.find_property("current-bandwidth"):
            ahead = d.get_property("current-level-time-video") \
                if d.find_property("current-level-time-video") else 0
            if ahead >= Gst.CLOCK_TIME_NONE:
                ahead = 0
            print("%6.1f s  measured %5.1f Mbit/s, %4.1f s ahead"
                  % (now(), d.get_property("current-bandwidth") / 1e6,
                     ahead / 1e9), flush=True)
        return True

    def shown(_pad, _info):
        state["playing"] = True
        print("%6.1f s  first picture shown" % now(), flush=True)
        return Gst.PadProbeReturn.REMOVE

    def picture(_pad, info):
        ev = info.get_event()
        if ev.type == Gst.EventType.CAPS:
            s = ev.parse_caps().get_structure(0)
            ok_w, w = s.get_int("width")
            ok_h, h = s.get_int("height")
            if ok_w and ok_h:
                size = "%dx%d" % (w, h)
                if size != state["size"]:
                    close_size()
                    state["size"], state["since"] = size, time.time()
                    print("%6.1f s  picture %s" % (now(), size), flush=True)
        return Gst.PadProbeReturn.OK

    def close_size():
        if state["size"]:
            d = time.time() - state["since"]
            state["shown"][state["size"]] = \
                state["shown"].get(state["size"], 0.0) + d

    def on_message(_bus, msg):
        t = msg.type
        if t == Gst.MessageType.ELEMENT:
            s = msg.get_structure()
            if s and s.get_name() == "adaptive-streaming-statistics":
                ok_b, rate = s.get_int("bitrate")
                if ok_b:
                    state["switches"] += 1
                    print("%6.1f s  rendition %s of %d kbit/s"
                          % (now(), (s.get_string("uri") or "").rsplit(
                              "/", 1)[-1], rate // 1000), flush=True)

        elif t == Gst.MessageType.BUFFERING:
            pct = msg.parse_buffering()
            if pct < 100 and state["stall_t"] is None and state["playing"]:
                state["stall_t"] = time.time()
                state["stalls"] += 1
                print("%6.1f s  stalled, buffering %d%%" % (now(), pct),
                      flush=True)
            elif pct >= 100 and state["stall_t"] is not None:
                state["stalled"] += time.time() - state["stall_t"]
                state["stall_t"] = None
                print("%6.1f s  playing again" % now(), flush=True)
        elif t == Gst.MessageType.ERROR:
            err, _dbg = msg.parse_error()
            print("%6.1f s  error: %s" % (now(), err.message), flush=True)
            loop.quit()
        elif t == Gst.MessageType.EOS:
            print("%6.1f s  end of the stream" % now(), flush=True)
            loop.quit()

    play.connect("element-setup", setup)
    vsink.get_static_pad("sink").add_probe(
        Gst.PadProbeType.EVENT_DOWNSTREAM, picture)
    vsink.get_static_pad("sink").add_probe(Gst.PadProbeType.BUFFER, shown)
    bus = play.get_bus()
    bus.add_signal_watch()
    bus.connect("message", on_message)
    loop = GLib.MainLoop()
    GLib.timeout_add(int(secs * 1000), loop.quit)
    GLib.timeout_add(2000, tick)
    play.set_state(Gst.State.PLAYING)
    try:
        loop.run()
    finally:
        close_size()
        if state["stall_t"] is not None:
            state["stalled"] += time.time() - state["stall_t"]
        play.set_state(Gst.State.NULL)
    print("summary pictures=%s stalls=%d stalled=%.1f switches=%d"
          % (",".join("%s:%.0f" % kv for kv in state["shown"].items())
             or "none", state["stalls"], state["stalled"],
             state["switches"]), flush=True)


if __name__ == "__main__":
    main()
