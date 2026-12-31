"""cellsub - what sub_lte_system.py and sub_nr_system.py play alike, written
once: an item of 2 cells, its core and its 2 ues, a server beyond the core
and a machine behind each ue. A Cells is told what an lte and an nr say each
in their own words.
"""
import json
import re
import time
import flowprof
from sublib import *

SKY = 32


def dump_map():
    return must(cli("dump", "map", quiet=True), "dump map")


class Cells:

    def __init__(self, kind, tag, cell, core, alg, leave, ping_min, link,
                 magic, protos, refused):
        self.kind = kind
        self.cell, self.core = cell, core       # enb and pdn, gnb and dn
        self.alg = alg                          # eea, nea
        self.leave = leave                      # the event of a ue off
        self.ping_min = ping_min
        self.link, self.magic, self.protos = link, magic, protos
        self.refused = refused
        self.item, self.full = tag + "t", tag + "f"
        self.s, self.u1, self.u2 = tag + "s", tag + "1", tag + "2"
        self.lans = (tag + "ls", tag + "l1", tag + "l2")
        self.server = "172.17.0.2"
        self.ip = {self.s: self.server, self.u1: "172.16.0.2",
                   self.u2: "172.16.0.3"}
        self.gw = "172.17.0.1"

    def cnf(self, *words):
        must(cli("cnf", self.item, *words),
             "cnf %s %s" % (self.item, " ".join(words)))

    def line(self, who):
        return item_line(self.item, who)

    def head(self):
        return item_state(self.item).splitlines()[0]

    def no_loss(self, src, count, what):
        """Pings of the server, none lost."""
        return no_loss(src, self.server, count, what, self.item)

    def until(self, who, test, secs, what):
        """The line of who once test holds, secs at most."""
        end = time.time() + secs
        while True:
            l = self.line(who)
            if test(l):
                return l
            if time.time() > end:
                raise Fail("%s: not in %d s: %s" % (what, secs, l))
            time.sleep(0.2)

    def events(self):
        out = must(cli("cnf", self.item, "show", "events", quiet=True),
                   "cnf %s show events" % self.item)
        if not out.startswith("# events of %s %s" % (self.kind, self.item)):
            raise Fail("show events: %s" % out[:200])
        return out

    def event(self, word, who, after=0.0):
        """The times of the events word of who since after."""
        return [float(t) for t in re.findall(r"^([\d.]+) %s %s " % (word, who),
                                             self.events(), re.M)
                if float(t) >= after]

    def last_t(self):
        t = re.findall(r"^([\d.]+) ", self.events(), re.M)
        return float(t[-1]) if t else 0.0

    def registered(self, who, secs=30):
        ip = self.ip[{"ue1": self.u1, "ue2": self.u2}[who]]
        return self.until(who, lambda l: " registered " in l and
                          field(l, "ip") == ip and self.session_up(l), secs,
                          "%s registered" % who)

    def session_up(self, l):
        """An nr says the pdu session of a ue apart."""
        return self.kind == "lte" or field(l, "session") == "up"

    def t_ping(self):
        for src, dst, what in ((self.u1, self.server, "ue1 to the server"),
                               (self.u2, self.server, "ue2 to the server"),
                               (self.u1, self.ip[self.u2], "ue1 to ue2"),
                               (self.u1, self.gw, "ue1 to the core")):
            vals = no_loss(src, dst, 10, what, self.item)
            print("      %s: median %.0f ms" % (what, median(vals)))
            if not self.ping_min <= median(vals) <= 150:
                raise Fail("%s: %s ms" % (what, vals))
        vals = no_loss(self.u1, "172.16.0.1", 10,
                       "ue1 to the gateway of its modem", self.item)
        print("      ue1 to the gateway of its modem, on its lan: median "
              "%.1f ms" % median(vals))
        if median(vals) > 5:
            raise Fail("the gateway of the modem answers through the air: "
                       "%s ms" % vals)
        out = ssh(self.u1, "ping -c 3 -s 1400 -W 4 %s" % self.server,
                  check=False, timeout=60)
        if len(re.findall(r"1408 bytes from", out)) != 3:
            raise Fail("1400 bytes from ue1: %s" % out)

    def t_stats(self):
        """The counters of the process, a2b/<item>.stats: an echo of the
        server is two frames in and two out."""
        item = "a2b %s of %s" % (self.item, NET)
        time.sleep(1.5)
        before = flowprof.counts()[item][self.kind]
        self.no_loss(self.u1, 20, "counted")
        time.sleep(1.5)
        after = flowprof.counts()[item]
        moved = [after[self.kind][k] - before[k] for k in ("in", "out")]
        print("      20 echoes: %d frames in, %d out; %s"
              % (*moved, after["all"]))
        if min(moved) < 40:
            raise Fail("40 frames at least: %s, %s" % (moved, after))
        radio_points(self.item, "core", "radio", "ue_rrc", "ue_mac",
                     "cell_rrc", "cell_mac", "rlc")

    def t_idle(self):
        self.cnf("inactivity=2000")
        for who in ("ue1", "ue2"):
            self.until(who, lambda l: " idle " in l, 15, "%s idle" % who)
        t0 = self.last_t()
        vals = self.no_loss(self.u1, 5, "a ping of ue1 from idle")
        if not self.event("service", "ue1", t0):
            raise Fail("ue1 from idle: no service request in the events\n%s"
                       % self.events())
        print("      inactivity=2000: idle, a ping from idle, %.0f ms first, "
              "its service request" % vals[0])
        self.cnf(self.core + "1", "nat=off")
        ssh(self.s, "ip route replace 172.16.0.0/24 via %s" % self.gw)
        self.until("ue2", lambda l: " idle " in l, 15, "ue2 idle")
        t0 = self.last_t()
        no_loss(self.s, self.ip[self.u2], 5, "the server to the idle ue2",
                self.item)
        if not self.event("paging", "ue2", t0) or \
           field(self.line("ue2"), "paged") is None:
            raise Fail("the server to the idle ue2: no paging\n%s\n%s"
                       % (self.line("ue2"), self.events()))
        print("      nat=off: the server to the idle ue2, paged: %s"
              % field(self.line("ue2"), "paged"))
        self.cnf(self.core + "1", "nat=on")
        self.cnf("inactivity=30000")

    def t_handover(self):
        t0 = self.last_t()
        cell2 = self.cell + "2"
        before = int(field(self.line(cell2), "ho_in"))
        self.cnf("ue1", "speed=150", "heading=0")
        vals = rtt_list(self.u1, self.server, 40, 0.5)
        self.cnf("ue1", "speed=0")
        l = self.line("ue1")
        after = int(field(self.line(cell2), "ho_in"))
        print("      ue1 at 150 km/h: cell=%s ho=%s, %d echoes of 40, ho_in "
              "of %s %d to %d" % (field(l, "cell"), field(l, "ho"), len(vals),
                               cell2, before, after))
        if field(l, "cell") != "2" or int(field(l, "ho")) < 1 or \
           after <= before or len(vals) < 38 or \
           not self.event("handover", "ue1", t0):
            raise Fail("handover: %s, %d echoes, ho_in %d to %d\n%s"
                       % (l, len(vals), before, after, self.events()))
        t1, ho = self.last_t(), int(field(l, "ho"))
        self.cnf("ue1", "speed=150", "heading=180")
        vals = rtt_list(self.u1, self.server, 50, 0.5)
        self.cnf("ue1", "speed=0")
        l = self.line("ue1")
        print("      back at 150 km/h: cell=%s ho=%s, %d echoes of 50"
              % (field(l, "cell"), field(l, "ho"), len(vals)))
        if field(l, "cell") != "1" or int(field(l, "ho")) <= ho or \
           len(vals) < 48 or not self.event("handover", "ue1", t1):
            raise Fail("handover back: %s, %d echoes\n%s"
                       % (l, len(vals), self.events()))

    def placed(self, *words):
        must(cli("cnf", self.u1, "map", *words),
             "cnf %s map %s" % (self.u1, " ".join(words)))

    def at_listed(self, ue, m):
        return re.search(r"^\s*%s +%s +%s at %s$"
                         % (self.kind, self.item, ue, m), dump_map(),
                         re.M) is not None

    def t_at(self):
        l = self.line("ue1")
        x0, y0 = field(l, "x"), field(l, "y")
        self.placed("x=50", "y=0")
        self.cnf("ue1", "at=%s" % self.u1)
        l = self.line("ue1")
        if field(l, "x") != "50.0" or field(l, "y") != "0.0":
            raise Fail("ue1 at=%s on the map at 50 0: %s" % (self.u1, l))
        if not self.at_listed("ue1", self.u1):
            raise Fail("dump map lacks ue1 at %s:\n%s" % (self.u1, dump_map()))
        if "cnf %s ue1 at=%s" % (self.item, self.u1) not in dump_list():
            raise Fail("dump commands lacks cnf %s ue1 at=%s"
                       % (self.item, self.u1))
        self.placed("speed=72", "heading=90")
        time.sleep(2)
        l = self.line("ue1")
        self.placed("speed=0")
        if abs(float(field(l, "speed")) - 72) > 0.5 or \
           abs(float(field(l, "heading")) - 90) > 0.5 or \
           float(field(l, "y")) < 30:
            raise Fail("ue1 at %s moving 72 km/h toward y: %s" % (self.u1, l))
        l = self.until("ue1", lambda l: float(field(l, "speed")) == 0, 5,
                  "ue1 stopped with %s" % self.u1)
        print("      ue1 at %s: placed with it, 72 km/h with it, stopped at "
              "y=%s" % (self.u1, field(l, "y")))
        self.t_at_height()
        self.cnf("ue1", "alt=30")
        if self.at_listed("ue1", self.u1) or \
           field(self.line("ue1"), "alt") != "30":
            raise Fail("a height by hand did not end ue1 at %s: %s"
                       % (self.u1, self.line("ue1")))
        self.cnf("ue1", "alt=0")
        self.cnf("ue1", "at=%s" % self.u1)
        self.cnf("ue1", "x=%s" % x0, "y=%s" % y0)
        if self.at_listed("ue1", self.u1):
            raise Fail("a place by hand did not end ue1 at %s" % self.u1)
        self.cnf("ue1", "at=%s" % self.u1)
        self.cnf("ue1", "at=off")
        x1 = field(self.line("ue1"), "x")
        self.placed("x=300", "y=0")
        time.sleep(1)
        if self.at_listed("ue1", self.u1) or \
           field(self.line("ue1"), "x") != x1:
            raise Fail("at=off and ue1 still at %s: %s"
                       % (self.u1, self.line("ue1")))
        self.placed("off")
        self.cnf("ue1", "x=%s" % x0, "y=%s" % y0)
        print("      a place or a height by hand ends it, at=off too")

    def t_at_height(self):
        self.placed("alt=120")
        l = self.until("ue1", lambda l: field(l, "alt") == "120", 5,
                  "ue1 at 120 m with %s" % self.u1)
        cells = (field(l, "rsrp_cells") or "").split(",")
        if len(cells) != 2:
            raise Fail("ue1 at 120 m: rsrp_cells of its 2 cells wanted: %s"
                       % l)
        self.placed("climb=5")
        time.sleep(2)
        l = self.line("ue1")
        if field(l, "climb") != "5" or \
           not 125 <= float(field(l, "alt")) <= 140:
            raise Fail("ue1 at %s climbing 5 m/s from 120 m: %s"
                       % (self.u1, l))
        self.placed("alt=0", "climb=0")
        l = self.until("ue1", lambda l: field(l, "alt") is None, 5,
                  "ue1 back on the ground with %s" % self.u1)
        if field(l, "climb") is not None or field(l, "rsrp_cells") is not None:
            raise Fail("ue1 on the ground with a climb or rsrp_cells: %s" % l)
        print("      ue1 at %s: 120 m high, rsrp_cells %s, then climbing "
              "5 m/s, then on the ground" % (self.u1, ",".join(cells)))

    def t_power(self):
        t0 = self.last_t()
        self.cnf("ue2", "power=off")
        self.until("ue2", lambda l: l.startswith(
            "ue2 power=off off deregistered "), 10, "ue2 off")
        if not self.event(self.leave, "ue2", t0):
            raise Fail("ue2 off: no %s in the events\n%s"
                       % (self.leave, self.events()))
        if rtt_list(self.u2, self.server, 3):
            raise Fail("ue2 off and echoes")
        self.cnf("ue2", "power=on")
        self.registered("ue2")
        self.no_loss(self.u2, 5, "ue2 on again")
        print("      ue2 off: deregistered, its %s, no echo; on: registered, "
              "echoes" % self.leave)

    def t_cell(self):
        one, two = self.cell + "1", self.cell + "2"
        self.cnf(two, "power=off")
        for who in ("ue1", "ue2"):
            self.until(who, lambda l: field(l, "cell") == "1" and
                       " registered " in l, 30, "%s on %s" % (who, one))
        for who, src in (("ue1", self.u1), ("ue2", self.u2)):
            self.no_loss(src, 5, "%s on %s, %s off" % (who, one, two))
        self.cnf(two, "power=on")
        if not self.line(two).startswith(two + " power=on "):
            raise Fail("%s on again: %s" % (two, self.line(two)))
        print("      %s off: both ues on %s, echoes; on again" % (two, one))

    def t_radio(self):
        self.cnf("ue2", "loss=100")
        if rtt_list(self.u2, self.server, 5):
            raise Fail("loss=100 and echoes: %s" % self.line("ue2"))
        self.cnf("ue2", "loss=0", "fading=eva70")
        self.registered("ue2")
        vals = self.no_loss(self.u2, 10, "ue2 under eva70")
        if field(self.line("ue2"), "fading") != "eva70":
            raise Fail("fading=eva70 not shown: %s" % self.line("ue2"))
        self.cnf("ue2", "fading=off")
        print("      loss=100: no echo; fading=eva70: echoes, median %.0f ms"
              % median(vals))

    def t_cipher(self):
        for alg in (self.alg + "1", self.alg + "2", self.alg + "3"):
            self.cnf("cipher=%s" % alg)
            self.cnf("ue2", "power=off")
            self.until("ue2", lambda l: " deregistered " in l, 10, "ue2 off")
            self.cnf("ue2", "power=on")
            self.registered("ue2")
            self.no_loss(self.u2, 5, "ue2 under %s" % alg)
            if field(self.head(), "cipher") != alg:
                raise Fail("cipher=%s not shown: %s"
                           % (alg, self.head()))
        self.cnf("cipher=%s0" % self.alg)
        print("      %s1 of SNOW 3G, 2 of AES, 3 of ZUC: ue2 registered again "
              "under each, echoes" % self.alg)

    def sky_up(self, on, secs=15):
        end = time.time() + secs
        want = "capture=%s" % ("on" if on else "off")
        while want not in self.head():
            if time.time() > end:
                raise Fail("not %s in %d s: %s"
                           % (want, secs, self.head()))
            time.sleep(0.2)

    def drawn_captured(self, want, secs=15):
        end = time.time() + secs
        while True:
            topo = json.loads(Web().websocket("/topo"))
            got = [(e.get("sky"), e.get("nr", 0)) for e in topo.get("endp", [])
                   if e.get("name") == self.item]
            if got == [(want, int(self.kind == "nr"))]:
                return
            if time.time() > end:
                raise Fail("the %s of the canvas has (sky, nr) %s, sky %d "
                           "wanted" % (self.kind, got, want))
            time.sleep(0.2)

    def t_sky(self):
        self.cnf("sniff=on")
        self.sky_up(True)
        if "cnf %s sniff=on" % self.item not in \
           must(cli("dump", "commands", quiet=True), "dump commands"):
            raise Fail("dump commands lacks cnf %s sniff=on" % self.item)
        self.drawn_captured(1)
        sky_records(self.item, SKY, self.link, self.magic, {1, 2, 4, 6},
                    lambda: rtt_list(self.u1, self.server, 5))
        self.cnf("sniff=off")
        self.sky_up(False)
        self.drawn_captured(0)

    def t_web(self):
        w = Web()
        origin = "https://" + w.host
        sock = "sock_%s_%d" % (self.item, SKY)

        def post(route, body, want=200):
            st, out = w.request("POST", "/ctl/" + route, json.dumps(body),
                                origin)
            if st != want:
                raise Fail("POST /ctl/%s %s: %d, wanted %d %s"
                           % (route, json.dumps(body), st, want, out.strip()))
            return out

        def get(route):
            st, out = w.request("GET", "/ctl/" + route, None, origin)
            if st != 200:
                raise Fail("GET /ctl/%s: %d %s" % (route, st, out.strip()))
            return out

        post("snf", {"name": self.item, "num": SKY, "on": 1})
        self.sky_up(True)
        post("wireshark-start", {"name": self.item, "num": SKY})
        if "started" not in get("start?sock=%s&snf_sock=%s_%d"
                                % (sock, self.item, SKY)):
            raise Fail("/ctl/start of %s: not started" % sock)
        r = Reader(w.ws("/ws-%s/ws" % sock))
        try:
            r.msg("the link of the air", 20, "link", linktype=self.link)
            self.no_loss(self.u1, 5, "ue1 while its air is captured")
            expr = "%s.kind >= 5" % self.kind
            r.ws.send({"cmd": "filter", "expr": expr})
            r.wait("filter %s" % expr, 20, lambda: [
                a for a in r.replays if a.get("filter") == expr])
            with r.lock:
                m = [a for a in r.replays if a.get("filter") == expr][0]
            proto = m["cols"].index("Protocol")
            protos = set(p["cols"][proto] for p in m["packets"])
            if "GTP-U" not in protos or not protos <= self.protos:
                raise Fail("filter %s on the air: protocols %s"
                           % (expr, sorted(protos)))
            post("snf", {"name": self.item, "num": SKY, "on": 0})
            print("      from the page: captured, webshark core rows %s, "
                  "sniff off closed its webshark" % sorted(protos))
        finally:
            r.stop()
        if "none" not in get("stop?sock=%s" % sock):
            raise Fail("sniff off left the webshark %s running" % sock)
        self.sky_up(False)
        ws = w.ws("/topo")
        try:
            ws.read(2)
            post("cnf-lte", {"name": self.item, "cmd": "show events"})
            got = [m for m in ws.read(10) if m.get("type") == "lte_answer"]
            if not any(m.get("ok") == 1 and m.get("txt", "").startswith(
                    "# events of %s %s" % (self.kind, self.item))
                    for m in got):
                raise Fail("show events from the panel: %s" % got)
        finally:
            ws.close()
        print("      show events from the panel")

    def t_refusals(self):
        each("refusals", self.refused, self.refused_as_said)
        print("      %d settings refused, each with its reason"
              % len(self.refused))

    def refused_as_said(self, case):
        words, code, said = case
        r = cli("cnf", self.item, *words)
        got = (r.stdout + r.stderr).strip()
        if r.returncode != code or said not in got:
            raise Fail("cnf %s %s: exit %d, %r wanted with exit %d:\n%s"
                       % (self.item, " ".join(words), r.returncode, said, code,
                          got))

    def add(self, item, cells, cores, ues):
        must(cli("add", self.kind, item, "%ss=%d" % (self.cell, cells),
                 "%ss=%d" % (self.core, cores), "ues=%d" % ues),
             "add %s %s" % (self.kind, item))

    def t_full(self):
        self.add(self.full, 8, 4, 28)
        want = [w + str(k) for w, nb in ((self.cell, 8), (self.core, 4),
                                         ("ue", 28)) for k in range(1, nb + 1)]
        end = time.time() + 90
        while True:
            parts = [l for l in item_state(self.full).splitlines()
                     if re.match(r"(%s|%s|ue)\d+ "
                                 % (self.cell, self.core), l)]
            reg = [l for l in parts if l.startswith("ue") and
                   " registered " in l and self.session_up(l)]
            if len(reg) == 28:
                break
            if time.time() > end:
                raise Fail("%s: %d ues of 28 registered in 90 s:\n%s"
                           % (self.full, len(reg), "\n".join(parts)))
            time.sleep(0.2)
        if [l.split()[0] for l in parts] != want:
            raise Fail("%s shows %s"
                       % (self.full, [l.split()[0] for l in parts]))
        must(cli("cnf", self.full, "ue28", "at=%s" % self.s),
             "cnf %s ue28 at=%s" % (self.full, self.s))
        if " %s " % self.full not in dump_map():
            raise Fail("dump map lacks %s ue28 at %s" % (self.full, self.s))
        delete(self.full)
        end = time.time() + 5
        while " %s " % self.full in dump_map():
            if time.time() > end:
                raise Fail("%s deleted, dump map still gives its ue28"
                           % self.full)
            time.sleep(0.2)
        print("      %s: 8 cells, 4 %ss, 28 ues registered, ue28 at %s, "
              "deleted" % (self.full, self.core, self.s))

    def t_gateway(self):
        """Another item in its place, then itself again: the server, that
        asks nothing, has the mac of the gateway plugged last."""
        core = self.core + "1"

        def mac():
            w = ssh(self.s, "ip neigh show %s dev eth0" % self.gw,
                    check=False, quiet=True).split()
            return w[w.index("lladdr") + 1] if "lladdr" in w else ""

        def told(item, was):
            must(cli("plug", item, core, self.lans[0]), "plug %s" % item)
            end = time.time() + 3
            while mac() in ("", was):
                if time.time() > end:
                    raise Fail("%s %s plugged, %s has still '%s' for %s"
                               % (item, core, self.s, mac(), self.gw))
                time.sleep(0.1)
            return mac()

        clean(self.full)
        ping(self.s, self.gw)
        first = mac()
        self.add(self.full, 1, 1, 1)
        must(cli("unplug", self.item, core), "unplug %s" % self.item)
        other = told(self.full, first)
        delete(self.full)
        if told(self.item, other) != first:
            raise Fail("%s plugged again: %s, not its mac %s"
                       % (self.item, mac(), first))
        print("      %s in the place of %s, then it again: %s told each time"
              % (self.full, self.item, self.s))

    def up(self):
        """The item made, its sides plugged: at the start, and again after a
        step that fails, for the steps after it."""
        clean(self.item, self.full)
        self.add(self.item, 2, 1, 2)
        for side, lan in zip((self.core + "1", "ue1", "ue2"), self.lans):
            must(cli("plug", self.item, side, lan),
                 "plug %s %s" % (self.item, side))

    def again(self):
        self.up()
        for who in ("ue1", "ue2"):
            self.registered(who, 60)

    def kerr_none(self, mark):
        item_kerr_none(mark, "sub_%s_system" % self.kind, self.kind)
        got = [l.decode(errors="replace")
               for l in ti.syslog_after(mark).splitlines()
               if b"KERR" in l and b" map.c:" in l]
        if got:
            raise Fail("%d KERR of map.c, none wanted:\n  %s"
                       % (len(got), "\n  ".join(got[:20])))

    def t_del(self):
        for n in (self.s, self.u1, self.u2, self.item):
            delete(n)

    def play(self, *todo):
        """The machines and the item, the steps, what the syslog says."""
        machines = (self.s, self.u1, self.u2)
        clean(*machines, self.item, self.full)
        mark = ti.syslog_mark()
        try:
            for n in machines:
                add_cnt(n, "s")
            for n, lan in zip(machines, self.lans):
                must(cli("plug", n, "eth0", lan), "plug %s" % n)
            self.up()
            for n in machines:
                wait_answer(n)
                address(n, 0, self.ip[n] + "/24")
            for n in (self.u1, self.u2):
                ssh(n, "ip route replace default via 172.16.0.1")
            steps(*todo, self.t_refusals, self.t_full,
                  ("kerr", lambda: self.kerr_none(mark)), self.t_del,
                  mend=self.again)
        finally:
            clean(*machines, self.item, self.full)
