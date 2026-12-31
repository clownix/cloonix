#!/usr/bin/env python3
r"""sub_web_settings - the settings of the items with no panel of their own,
from the menu of the canvas: POST /ctl/cnf-setting {"name", "kind", "cmd"},
the cmd as cnf takes it, the answer of the server back on the websocket of
the page as a setting_answer.

    ./sub_web_settings.py [net] [peer]          defaults: nemo mito

  nat     publish=tcp:<port>:80 taken, in dump commands; publish=none takes
          it away
  lan     stp=on taken, in dump commands; stp=off
  c2c     mac_mangle= taken, in dump commands
  cnt     cpu= ram= taken and in dump commands on a bundle; on a toy, the
          refusal of the server (no cgroup) is the answer
  refused a setting of one kind sent to an item of another: ok 0 and the
          words of the server, what holds the name and where the setting
          goes; a kind the page does not send, a cmd with a control
          character: 400, nothing sent to the server
  menu    the other requests of the menu refused by the server: a cnt of an
          image not there, an add of a name taken, a c2c to no net, a plug
          and a del of no item, a sat of 99 gateways, each a setting_answer
"""
import json
import time
from sublib import *

C, N, X = "tisubWsC", "tisubWsN", "tisubWsX"
LAN = "tisubWsL"


def sub_web_settings():
    clean(C, N, X)
    if in_topo(X, PEER):
        cli("del", X, net=PEER, quiet=True)
        wait_topo(X, False, net=PEER, timeout=60)
    w = Web()
    origin = "https://" + w.host
    ws = w.ws("/topo")

    def asked(what, route, body, ok, words):
        st, out = w.request("POST", "/ctl/" + route, json.dumps(body), origin)
        if st != 200:
            raise Fail("%s: %d %s" % (what, st, out.strip()))
        end = time.time() + 15
        while time.time() < end:
            got = [m for m in ws.read(1) if m.get("type") == "setting_answer"]
            if got:
                a = got[0]
                if a.get("ok") != ok or words not in a.get("txt", ""):
                    raise Fail("%s: ok=%d '%s' wanted, got %s"
                               % (what, ok, words, a))
                return a
        raise Fail("%s: no setting_answer in 15 s" % what)

    def setting(name, kind, cmd, ok=1, words=""):
        return asked("cnf-setting %s %s %s" % (name, kind, cmd), "cnf-setting",
                     {"name": name, "kind": kind, "cmd": cmd}, ok, words)

    def dumped(line, there=True):
        end = time.time() + 10
        while (line in dump_list()) != there:
            if time.time() > end:
                raise Fail("dump commands %s \"%s\" after the setting of the "
                           "canvas" % ("lacks" if there else "still has",
                                       line))
            time.sleep(0.2)

    try:
        ws.read(2)
        add_cnt(C, "s")
        must(cli("add", "nat", N), "add nat")
        must(cli("add", "c2c", X, PEER), "add c2c")
        must(cli("plug", C, "eth0", LAN), "plug")

        port = host_port_free()
        setting(N, "nat", "publish=tcp:%d:80" % port)
        dumped("add nat %s publish=%d:80" % (N, port))
        setting(N, "nat", "publish=none")
        dumped("add nat %s publish=" % N, False)
        # the most a nat takes, an address to each
        many = ["127.0.0.1:%d:%d" % (host_port_free(), 10000 + i)
                for i in range(16)]
        setting(N, "nat", "publish=" + ",".join("tcp:" + m for m in many))
        dumped(" publish=".join(["add nat " + N] + many))
        setting(N, "nat", "publish=none")
        print("      nat: publish= from the canvas, sixteen of them, and none")

        setting(LAN, "lan", "stp=on")
        dumped("cnf %s stp=on" % LAN)
        setting(LAN, "lan", "stp=off")
        dumped("cnf %s stp=on" % LAN, False)
        print("      lan: stp on and off from the canvas")

        setting(X, "c2c", "mac_mangle=02:C2:00:00:00:09")
        dumped("cnf %s mac_mangle=02:C2:00:00:00:09" % X)
        print("      c2c: mac_mangle= from the canvas")

        cnt = {"name": C + "2", "nb_eth": 0,
               "image": "tisub_no_image", "nb_vwif": 0, "persistent": 0}
        for route, body, words in (
                ("add-cnt", cnt, "tisub_no_image"),
                ("add-nat", {"name": C}, C),
                ("add-c2c", {"name": C + "2", "dest": "tisubnonet"},
                 "no net tisubnonet"),
                ("add-edge", {"name": C + "2", "num": 0, "lan": LAN}, ""),
                ("del-node", {"name": C + "2"}, ""),
                ("add-sat", {"name": C + "2", "gateways": 99, "terminals": 1},
                 "gateways=")):
            asked("%s %s" % (route, body), route, body, 0, words)
        print("      menu: six requests refused by the server, each said to "
              "the page")

        if TOY:
            setting(C, "cnt", "cpu=30 ram=300", ok=0, words="no cgroup")
            print("      cnt: the caps refused on a toy, the reason shown")
        else:
            setting(C, "cnt", "cpu=30 ram=300")
            dumped("cnf %s cpu=30 ram=300" % C)
            setting(C, "cnt", "cpu=0 ram=0")
            print("      cnt: the caps from the canvas, and lifted")

        setting(C, "nat", "publish=tcp:%d:80" % port, ok=0,
                words="%s is a container, publish= goes on a nat" % C)
        setting(N, "lan", "stp=on", ok=0,
                words="%s is a nat, stp= goes on a lan" % N)
        setting(LAN, "cnt", "cpu=10", ok=0,
                words="%s is a lan, cpu=|ram= goes on a cnt" % LAN)
        for body in ({"name": C, "kind": "kvm", "cmd": "cpu=1"},
                     {"name": C, "kind": "cnt", "cmd": "cpu=1\u0007"},
                     {"name": "", "kind": "cnt", "cmd": "cpu=1"}):
            st, _ = w.request("POST", "/ctl/cnf-setting", json.dumps(body),
                              origin)
            if st != 400:
                raise Fail("POST /ctl/cnf-setting %s: %d, 400 wanted"
                           % (body, st))
        print("      refusals: the words of the server on the canvas, a bad "
              "request a 400")
        delete(X)
        wait_topo(X, False, net=PEER, timeout=60)
        delete(N)
        delete(C)
    finally:
        ws.close()
        clean(C, N, X)


if __name__ == "__main__":
    run("settings from the canvas", sub_web_settings)
