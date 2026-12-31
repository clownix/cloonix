#!/usr/bin/python3
"""rtcpeer - one end of a WebRTC call of the webrtc demo of cloonix, the
webrtcbin of GStreamer in place of a browser.

    rtcpeer offer  <signal host> [options]     sends a test picture in VP8
    rtcpeer answer <signal host> [options]     receives it, counts its frames

    --stun <host>              a STUN server on udp 3478
    --turn <user:pass@host>    a TURN server on udp 3478, its relay
    --relay                    the relay candidates only, as a browser told
                               iceTransportPolicy relay
    --seconds <n>              the length of the call, 20 by default

The two meet through rtcsignal on tcp 8443 of <signal host>: the offer and
the answer in SDP, then each candidate as ICE gathers it, host, srflx of
the STUN server, relay of the TURN server. Each candidate is a line, each
state of ICE a line, the pair ICE selects a line; the answer counts the
frames it decodes. One line of summary the demo reads:

    summary state=<ice> local=<type> <address> remote=<type> <address> frames=<n>
"""
import json
import socket
import sys
import threading
import time

import gi
gi.require_version("Gst", "1.0")
gi.require_version("GstWebRTC", "1.0")
gi.require_version("GstSdp", "1.0")
from gi.repository import GLib, Gst, GstSdp, GstWebRTC    # noqa: E402

SEND = ("videotestsrc is-live=true pattern=ball ! "
        "video/x-raw,width=640,height=360,framerate=25/1 ! "
        "vp8enc deadline=1 target-bitrate=600000 ! rtpvp8pay ! queue ! "
        "application/x-rtp,media=video,encoding-name=VP8,payload=96,"
        "clock-rate=90000 ! webrtcbin name=rtc bundle-policy=max-bundle")


class Peer:
    def __init__(self, role, sig, stun, turn, relay, secs):
        self.role, self.secs = role, secs
        self.t0 = time.time()
        self.frames = 0
        self.state = "new"
        self.pair = None
        self.loop = GLib.MainLoop()
        if role == "offer":
            self.pipe = Gst.parse_launch(SEND)
            self.rtc = self.pipe.get_by_name("rtc")
        else:
            self.pipe = Gst.Pipeline.new("answer")
            self.rtc = Gst.ElementFactory.make("webrtcbin", "rtc")
            self.rtc.set_property("bundle-policy",
                                  GstWebRTC.WebRTCBundlePolicy.MAX_BUNDLE)
            self.pipe.add(self.rtc)
        if stun:
            self.rtc.set_property("stun-server", "stun://%s:3478" % stun)
        if turn:
            self.rtc.set_property("turn-server", "turn://%s:3478" % turn)
        if relay:
            self.rtc.set_property("ice-transport-policy",
                                  GstWebRTC.WebRTCICETransportPolicy.RELAY)
        self.rtc.connect("on-ice-candidate", self.local_candidate)
        self.rtc.connect("notify::ice-connection-state", self.ice_state)
        self.rtc.connect("pad-added", self.incoming)
        if role == "offer":
            self.rtc.connect("on-negotiation-needed", self.negotiate)
        self.sock = socket.create_connection((sig, 8443), timeout=30)
        self.sock.settimeout(None)
        self.out = self.sock.makefile("w")
        threading.Thread(target=self.signal_in, daemon=True).start()

    def say(self, fmt, *a):
        print("%6.1f s  %s" % (time.time() - self.t0, fmt % a), flush=True)

    def send(self, obj):
        self.out.write(json.dumps(obj) + "\n")
        self.out.flush()

    def negotiate(self, _rtc):
        self.rtc.emit("create-offer", None,
                      Gst.Promise.new_with_change_func(self.offered, None))

    def offered(self, promise, _data):
        promise.wait()
        reply = promise.get_reply()
        offer = reply.get_value("offer")
        self.rtc.emit("set-local-description", offer, Gst.Promise.new())
        self.say("offer sent, its SDP %d bytes", len(offer.sdp.as_text()))
        self.send({"sdp": {"type": "offer", "sdp": offer.sdp.as_text()}})

    def answered(self, promise, _data):
        promise.wait()
        reply = promise.get_reply()
        answer = reply.get_value("answer")
        self.rtc.emit("set-local-description", answer, Gst.Promise.new())
        self.say("answer sent, its SDP %d bytes", len(answer.sdp.as_text()))
        self.send({"sdp": {"type": "answer", "sdp": answer.sdp.as_text()}})

    def local_candidate(self, _rtc, mline, cand):
        # the candidates of udp alone, as most calls: those of tcp kept
        # out of the signalling
        if not cand or cand.split()[2].lower() != "udp":
            return
        self.say("candidate here   %s", short(cand))
        self.send({"ice": {"candidate": cand, "sdpMLineIndex": mline}})

    def signal_in(self):
        for line in self.sock.makefile("r"):
            msg = json.loads(line)
            GLib.idle_add(self.on_signal, msg)

    def on_signal(self, msg):
        if "sdp" in msg:
            kind, text = msg["sdp"]["type"], msg["sdp"]["sdp"]
            _res, sdp = GstSdp.SDPMessage.new_from_text(text)
            if kind == "offer":
                self.say("offer received")
                desc = GstWebRTC.WebRTCSessionDescription.new(
                    GstWebRTC.WebRTCSDPType.OFFER, sdp)
                self.rtc.emit("set-remote-description", desc,
                              Gst.Promise.new())
                self.rtc.emit("create-answer", None,
                              Gst.Promise.new_with_change_func(self.answered,
                                                               None))
            else:
                self.say("answer received")
                desc = GstWebRTC.WebRTCSessionDescription.new(
                    GstWebRTC.WebRTCSDPType.ANSWER, sdp)
                self.rtc.emit("set-remote-description", desc,
                              Gst.Promise.new())
        elif "ice" in msg:
            self.say("candidate there  %s", short(msg["ice"]["candidate"]))
            self.rtc.emit("add-ice-candidate", msg["ice"]["sdpMLineIndex"],
                          msg["ice"]["candidate"])
        return False

    def ice_state(self, rtc, _spec):
        st = rtc.get_property("ice-connection-state").value_nick
        if st != self.state:
            self.state = st
            self.say("ice %s", st)
            if st in ("connected", "completed") and self.pair is None:
                self.pair = ("?", "?")
                GLib.timeout_add(500, self.selected)

    def selected(self):
        self.rtc.emit("get-stats", None,
                      Gst.Promise.new_with_change_func(self.stats, None))
        return False

    def stats(self, promise, _data):
        promise.wait()
        reply = promise.get_reply()
        found = {}

        def each(_field, value):
            if isinstance(value, Gst.Structure):
                found[value.get_string("id") or value.get_name()] = value
            return True
        reply.foreach(each)
        pair = None
        for s in found.values():
            if s.get_name() == "candidate-pair" or \
               (s.has_field("type") and
                str(s.get_value("type")).endswith("CANDIDATE_PAIR")):
                pair = s
                break
        if pair is None:
            return
        loc = found.get(pair.get_string("local-candidate-id"))
        rem = found.get(pair.get_string("remote-candidate-id"))
        self.pair = (cand_of(loc), cand_of(rem))
        self.say("pair selected    local %s, remote %s", *self.pair)

    def incoming(self, _rtc, pad):
        if pad.direction != Gst.PadDirection.SRC:
            return
        dec = Gst.ElementFactory.make("decodebin")
        dec.connect("pad-added", self.decoded)
        self.pipe.add(dec)
        dec.sync_state_with_parent()
        pad.link(dec.get_static_pad("sink"))
        self.say("media arriving")

    def decoded(self, _dec, pad):
        sink = Gst.ElementFactory.make("fakesink")
        sink.set_property("sync", False)
        self.pipe.add(sink)
        sink.sync_state_with_parent()
        pad.link(sink.get_static_pad("sink"))
        pad.add_probe(Gst.PadProbeType.BUFFER, self.frame)

    def frame(self, _pad, _info):
        self.frames += 1
        if self.frames in (1, 100) or self.frames % 250 == 0:
            GLib.idle_add(self.say, "%d frames decoded", self.frames)
        return Gst.PadProbeReturn.OK

    def run(self):
        self.pipe.set_state(Gst.State.PLAYING)
        GLib.timeout_add(int(self.secs * 1000), self.loop.quit)
        self.loop.run()
        self.pipe.set_state(Gst.State.NULL)
        loc, rem = self.pair or ("none", "none")
        print("summary state=%s local=%s remote=%s frames=%d"
              % (self.state, loc.replace(" ", ":"), rem.replace(" ", ":"),
                 self.frames), flush=True)


def short(cand):
    """typ and address of an a=candidate line."""
    w = cand.split()
    typ = w[w.index("typ") + 1] if "typ" in w else "?"
    return "%-5s %s %s:%s" % (typ, w[2].lower() if len(w) > 2 else "?",
                              w[4] if len(w) > 4 else "?",
                              w[5] if len(w) > 5 else "?")


def cand_of(s):
    if s is None:
        return "none"
    typ = s.get_value("candidate-type") if s.has_field("candidate-type") \
        else "?"
    return "%s %s:%s" % (typ, s.get_string("address") or s.get_string("ip"),
                         s.get_value("port"))


def main():
    a = sys.argv[1:]
    if len(a) < 2 or a[0] not in ("offer", "answer"):
        sys.exit(__doc__)
    opt = {"--stun": None, "--turn": None, "--seconds": "20"}
    relay = "--relay" in a
    i = 2
    while i < len(a):
        if a[i] in opt and i + 1 < len(a):
            opt[a[i]] = a[i + 1]
            i += 2
        elif a[i] == "--relay":
            i += 1
        else:
            sys.exit("rtcpeer: %s not known\n%s" % (a[i], __doc__))
    Gst.init(None)
    Peer(a[0], a[1], opt["--stun"], opt["--turn"], relay,
         float(opt["--seconds"])).run()


if __name__ == "__main__":
    main()
