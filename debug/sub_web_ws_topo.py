#!/usr/bin/env python3
"""sub_web_ws_topo - the websocket the gui draws from: /topo upgrades, and
its first text frame is the topology snapshot, json with type topo, naming
within 2 s a container just added; /images upgrades and answers a frame too.
A net of bt items only: the place of one, given before another was added, comes
to a new browser. With no traffic the rates of an eth still come, at 0. The
picture of the net, made by the scripts of the page where node is: an svg that
names each item, its note as it was written.
"""
import json
import os
import shutil
import subprocess
import tempfile
import time
import xml.etree.ElementTree
from sublib import *

C, B1, B2 = "tisubWs", "tisubWsb1", "tisubWsb2"
NAT, LAN = "tisubWsnat", "tisubWsl"
SCRIPTS = ["topo-core", "notes", "topo-draw", "tidy", "wire", "topo-menu",
           "traffic", "lab", "teach", "walk", "address", "reach",
           "picture"]


def until(what, cond):
    """cond() on the frames a new browser gets, within 15 s"""
    end = time.time() + 15
    while True:
        ws = Web().ws("/topo", quiet=True)
        got = ws.read(2.5)
        ws.close()
        if any(cond(m) for m in got):
            return
        if time.time() > end:
            raise Fail("%s: not told to a new browser in 15 s" % what)


def place_kept(w):
    must(cli("add", "bt", B1), "add bt")
    wait_topo(B1, True)
    must(cli("cnf", B1, "x=77", "y=-88"), "cnf x= y=")
    must(cli("add", "bt", B2), "add bt")
    until("bt %s" % B2, lambda m: '"%s"' % B2 in json.dumps(m))
    until("the place of %s" % B1, lambda m: m.get("type") == "itempos" and
          (m["name"], m["x"], m["y"]) == (B1, 77, -88))
    print("      the place of a bt in a net of bt only: kept")
    delete(B1)
    delete(B2)


def picture(w):
    if not shutil.which("node"):
        print("      no node here, the picture of the net not made")
        return
    note = 'the <b>"gate"</b> & more'
    must(cli("add", "nat", NAT), "add nat")
    must(cli("plug", C, "eth0", LAN), "plug")
    must(cli("plug", NAT, LAN), "plug")
    must(cli("cnf", C, "note=" + note), "cnf note=")
    until("the note of %s" % C, lambda m: m.get("txt") == note)
    until("%s on %s" % (NAT, LAN), lambda m:
          {(e["name"], e["lan"]) for e in m.get("edge", [])} >=
          {(C, LAN), (NAT, LAN)})
    ws = w.ws("/topo", quiet=True)
    told = "\n".join(json.dumps(m) for m in ws.read(2.5))
    ws.close()
    with tempfile.TemporaryDirectory() as here:
        for one in SCRIPTS:
            st, text = w.request("GET", "/cr-%s.js" % one)
            if st != 200:
                raise Fail("GET /cr-%s.js: %d" % (one, st))
            with open("%s/cr-%s.js" % (here, one), "w") as f:
                f.write(text)
        svg = must(subprocess.run(
            ["node", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                  "check_canvas.js"), "picture", here],
            input=told, capture_output=True, text=True), "node")
    top = xml.etree.ElementTree.fromstring(svg)
    items = [g.findtext("{*}title") for g in top.findall("{*}g")]
    texts = [t.text for t in top.iter("{http://www.w3.org/2000/svg}text")]
    if not {C, NAT, LAN} <= set(items) or \
            not {C, NAT, LAN, note} <= set(texts):
        raise Fail("the picture names %s and says %s" % (items, texts))
    if any("script" in e.tag or any(k.startswith("on") for k in e.attrib)
           for e in top.iter()):
        raise Fail("the picture holds a script")
    print("      the picture of the net: an svg of %d elements that names "
          "%s" % (len(list(top.iter())), " ".join(sorted(items))))
    delete(NAT)


def sub_web_ws_topo():
    clean(C, B1, B2, NAT)
    w = Web()
    try:
        add_cnt(C, "s")
        wait_topo(C, True)
        # told to the gui server half a second after a change at most
        end = time.time() + 2
        frame = w.websocket("/topo")
        # a gui server just started tells the state of a machine first
        while ('"%s"' % C not in frame or '"vmstate"' in frame) and \
                time.time() < end:
            time.sleep(0.1)
            frame = w.websocket("/topo")
        try:
            msg = json.loads(frame)
        except ValueError:
            raise Fail("/topo first frame is not json: %r" % frame[:120])
        if msg.get("type") != "topo":
            raise Fail("/topo first frame has type %r" % msg.get("type"))
        if '"%s"' % C not in frame:
            raise Fail("/topo snapshot does not name %s" % C)
        frame = w.websocket("/images")
        try:
            json.loads(frame)
        except ValueError:
            raise Fail("/images first frame is not json: %r" % frame[:120])
        until("a rate of 0 of %s eth0 with no traffic" % C, lambda m:
              m.get("type") == "traffic" and
              any((e["name"], e["btx"], e["brx"]) == (C, 0, 0)
                  for e in m["evts"]))
        picture(w)
        delete(C)
        place_kept(w)
    finally:
        clean(C, B1, B2, NAT)


if __name__ == "__main__":
    run("web topo websocket", sub_web_ws_topo)
