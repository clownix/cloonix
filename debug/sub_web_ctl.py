#!/usr/bin/env python3
"""sub_web_ctl - the control api of the web gui, driven as the browser drives
it: add-cnt, add-lan, add-edge, del-edge, del-node, add-sat, add-lte,
add-nr, rma as POSTs with the json bodies web_ctl_post.c reads; each seen by
dump topo, the sat, the lte and the nr with their counts in dump commands,
an add-sat, an add-lte and an add-nr of no name refused 400; the nr of the
json of /topo an lte of nr 1; GET /ctl/topo is a json snapshot naming the
objects; GET /ctl/commands, the Commands button of the Demo panel, is the
dump commands, the cabling written eth0. A lan of the canvas with no plug
yet goes to every browser on /topo, a new one included, and del-lan takes
it off; once plugged it is no more one of them; 64 of the longest names
are kept and sent whole, a 65th is refused with a KERR.
"""
import json
import time
from sublib import *

A, B, L = "tisubWa", "tisubWb", "tisubWl"
S, E, R = "tisubWct", "tisubWcl", "tisubWcr"
Q = "tisubWq"
LONG = ["tisubWq%056d" % i for i in range(65)]


def pending_until(ws, what, cond, secs=10):
    """The lans of the first pending_lans frame of ws within secs that meets
    cond."""
    end, last = time.time() + secs, None
    while time.time() < end:
        if ws.closed:
            raise Fail("%s: /topo closed" % what)
        for op, payload in ws.frames(min(1, end - time.time())):
            if op != 1 or b'"pending_lans"' not in payload:
                continue
            try:
                last = json.loads(payload)["lans"]
            except (ValueError, KeyError):
                raise Fail("%s: a pending_lans frame is no json: %.200r"
                           % (what, payload))
            if cond(last):
                return last
    raise Fail("%s: no pending_lans frame so in %d s, the last: %s"
               % (what, secs, last))


def post_lan(w, origin, route, name, quiet=False):
    st, _ = w.request("POST", "/ctl/" + route, json.dumps({"name": name}),
                      origin, quiet=quiet)
    if st != 200:
        raise Fail("POST /ctl/%s %s: %d" % (route, name, st))


def pending_off(w, origin):
    """del-lan of the lans of this test still waiting for a plug, after a
    failure"""
    ws = w.ws("/topo", quiet=True)
    try:
        left = pending_until(ws, "/topo as it opens", lambda l: True, 5)
    except Fail as err:
        print("      the lans with no plug not cleaned: %s" % err)
        return
    finally:
        ws.close()
    for n in set(left) & set([Q] + LONG):
        post_lan(w, origin, "del-lan", n, quiet=True)


def t_pending(w, origin):
    """the lans of the canvas with no plug yet, on /topo"""
    ws = w.ws("/topo")
    try:
        old = pending_until(ws, "/topo as it opens", lambda l: True)
        if L in old:
            raise Fail("%s, plugged, is still a lan with no plug: %s"
                       % (L, old))
        for n in old:
            print("      %s left with no plug by an earlier test, taken off"
                  % n)
            post_lan(w, origin, "del-lan", n)
        post_lan(w, origin, "add-lan", Q)
        pending_until(ws, "add-lan " + Q, lambda l: Q in l)
        other = w.ws("/topo", quiet=True)
        try:
            pending_until(other, "a new browser", lambda l: Q in l)
        finally:
            other.close()
        post_lan(w, origin, "del-lan", Q)
        pending_until(ws, "del-lan " + Q, lambda l: Q not in l)
        print("      %s with no plug went to two browsers, del-lan took it off"
              % Q)
    finally:
        ws.close()
    mark = ti.syslog_mark()
    for n in LONG:
        post_lan(w, origin, "add-lan", n, quiet=True)
    kerr(mark, "a 65th lan with no plug", "lan %s not kept: 64 lans"
         % LONG[64], ("cloonix-gui-server",))
    ws = w.ws("/topo")
    try:
        pending_until(ws, "64 lans of 63 chars", lambda l: l == LONG[:64])
        for n in LONG[:64]:
            post_lan(w, origin, "del-lan", n, quiet=True)
        pending_until(ws, "64 del-lan", lambda l: not set(l) & set(LONG))
        print("      64 lans of 63 chars kept and sent whole, a 65th refused")
    finally:
        ws.close()


def sub_web_ctl():
    clean(A, B, S, E)
    w = Web()
    origin = "https://" + w.host
    try:
        for n in (A, B):
            body = json.dumps({"name": n,
                               "image": CNT_ROOTFS, "nb_eth": 1,
                               "eth": [{"type": "eths"}]})
            st, _ = w.request("POST", "/ctl/add-cnt", body, origin)
            if st != 200:
                raise Fail("POST /ctl/add-cnt %s: %d" % (n, st))
        for n in (A, B):
            wait_topo(n, True, timeout=60)
        st, _ = w.request("POST", "/ctl/add-lan", json.dumps({"name": L}),
                          origin)
        if st != 200:
            raise Fail("POST /ctl/add-lan: %d" % st)
        for n in (A, B):
            st, _ = w.request("POST", "/ctl/add-edge",
                              json.dumps({"name": n, "num": 0, "lan": L}),
                              origin)
            if st != 200:
                raise Fail("POST /ctl/add-edge %s: %d" % (n, st))
        end = time.time() + 30
        while time.time() < end and "%s eth0" % B not in topo():
            time.sleep(0.2)
        wait_answer(A)
        wait_answer(B)
        address(A, 0, "10.23.0.1/24")
        address(B, 0, "10.23.0.2/24")
        ping(A, "10.23.0.2")
        st, body = w.request("GET", "/ctl/commands", None, origin)
        if st != 200:
            raise Fail("GET /ctl/commands: %d" % st)
        for want in ("add cnt %s " % A, "plug %s eth0 %s" % (A, L),
                     "plug %s eth0 %s" % (B, L)):
            if want not in body:
                raise Fail("GET /ctl/commands lacks \"%s\":\n%s"
                           % (want, body))
        st, body = w.request("GET", "/ctl/topo", None, origin)
        if st != 200:
            raise Fail("GET /ctl/topo: %d" % st)
        snap = json.loads(body)
        text = json.dumps(snap)
        for n in (A, B, L):
            if '"%s"' % n not in text:
                raise Fail("/ctl/topo does not name %s" % n)
        t_pending(w, origin)
        st, _ = w.request("POST", "/ctl/del-edge",
                          json.dumps({"name": B, "num": 0, "lan": L}), origin)
        if st != 200:
            raise Fail("POST /ctl/del-edge: %d" % st)
        end = time.time() + 30
        while time.time() < end and "%s eth0" % B in topo():
            time.sleep(0.2)
        if "%s eth0" % B in topo():
            raise Fail("del-edge did not unplug %s" % B)
        st, _ = w.request("POST", "/ctl/del-node", json.dumps({"name": B}),
                          origin)
        if st != 200:
            raise Fail("POST /ctl/del-node: %d" % st)
        wait_topo(B, False, timeout=60)
        for route, body in (("add-sat", {"name": S, "gateways": 2,
                                         "terminals": 3}),
                            ("add-lte", {"name": E, "enbs": 2, "pdns": 1,
                                         "ues": 3}),
                            ("add-nr", {"name": R, "enbs": 2, "pdns": 1,
                                        "ues": 3})):
            st, _ = w.request("POST", "/ctl/" + route, json.dumps(body),
                              origin)
            if st != 200:
                raise Fail("POST /ctl/%s: %d" % (route, st))
            del body["name"]
            st, _ = w.request("POST", "/ctl/" + route, json.dumps(body),
                              origin)
            if st != 400:
                raise Fail("POST /ctl/%s of no name: %d, 400 wanted"
                           % (route, st))
        for n in (S, E, R):
            wait_topo(n, True, timeout=60)
        cmds = dump_list()
        for want in ("add sat %s gateways=2 terminals=3" % S,
                     "add lte %s enbs=2 pdns=1 ues=3" % E,
                     "add nr %s gnbs=2 dns=1 ues=3" % R):
            if want not in cmds:
                raise Fail("dump commands lacks \"%s\":\n%s" % (want, cmds))
        # the canvas follows the server a second late, its topology sent
        # once the changes of a second are in
        end = time.time() + 15
        while True:
            canvas = json.loads(Web().websocket("/topo"))
            kinds = dict((e.get("name"), (e.get("kind"), e.get("nr")))
                         for e in canvas.get("endp", []))
            if kinds.get(E) == ("lte", 0) and kinds.get(R) == ("lte", 1):
                break
            if time.time() > end:
                raise Fail("the canvas has %s %s and %s %s, an lte of nr 0 "
                           "and one of nr 1 wanted" % (E, kinds.get(E), R,
                                                       kinds.get(R)))
            time.sleep(0.2)
        st, _ = w.request("POST", "/ctl/rma", "", origin)
        if st != 200:
            raise Fail("POST /ctl/rma: %d" % st)
        for n in (A, S, E, R):
            wait_topo(n, False, timeout=60)
        if "(no objects)" not in topo():
            raise Fail("rma from the web left objects:\n%s" % topo())
    finally:
        pending_off(w, origin)
        clean(A, B, S, E, R)


if __name__ == "__main__":
    run("web control api", sub_web_ctl)
