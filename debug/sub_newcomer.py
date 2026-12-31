#!/usr/bin/env python3
"""sub_newcomer - what is told to one who arrives while things change, against
one that was there from the start and against the net itself.

  state      the agent of a cnt stopped, then on again: told to the page that
             is there; a new page is told the same state and changes nothing
             for the first one, the topology comes first, then the states
  places     an item placed, deleted, made again: no old place for a new page
  churn      items added, placed, noted, plugged, unplugged and deleted by 3
             clients for 8 s, a new page every 0.1 s: once it is quiet, the
             pages that stayed, those that arrived meanwhile and one more
             hold the same net, that of dump json
  sniffers   a ping each 2 ms, numbered: 3 readers of its capture that come
             and go without end, 2 that stay, 2 cli sniff: each frame once
             and in order for each, those that stay with all of them; then
             the capture off and on 4 times among them
  records    a record of a page that leaves while another page starts one: the
             second is refused or whole, and its stop ends it
  websharks  3 pages that open the webshark of one eth at once: one webshark
             runs; a page closed while its webshark starts: none is left
  consoles   4 ssh consoles that print 20001 lines and exit: each has them all
             before its close; 4 pages that come to the console of a cnt as
             it prints: each line once and in order from where they came
"""
import re
import signal
import socket
import struct
import threading
import time
from sublib import *

MINE = "tisubN"
C, C2, L = MINE + "c", MINE + "cc", MINE + "l"
BTS = [MINE + "b%d" % i for i in range(6)]
NATS = [MINE + "n%d" % i for i in range(3)]
LANS = [L + str(i) for i in range(3)]


class Page(threading.Thread):
    """A page of the net: its frames folded as the canvas folds them."""

    def __init__(self, w):
        super().__init__(daemon=True)
        self.ws = w.ws("/topo", quiet=True)
        self.first, self.topo = None, {}
        self.pos, self.note, self.state = {}, {}, {}
        self.said, self.lock, self.halt = [], threading.Lock(), False
        self.start()

    def run(self):
        while not self.halt and not self.ws.closed:
            for op, payload in self.ws.frames(0.2):
                if op == 1:
                    with self.lock:
                        self.one(json.loads(payload.decode()))

    def one(self, m):
        kind = m["type"]
        if kind in ("beat", "activity", "traffic", "usage"):
            return
        self.first = self.first or kind
        if kind == "topo":
            gone = names(self.topo) - names(m)
            self.topo = m
            for name in gone:
                for tab in (self.pos, self.note, self.state):
                    tab.pop(name, None)
        elif kind == "vmstate":
            self.state[m["name"]] = m["state"]
            if m["name"].startswith(MINE):
                self.said.append((m["name"], m["state"]))
        elif kind == "itempos":
            self.pos[m["name"]] = (m["x"], m["y"])
        elif kind == "itemnote":
            self.note[m["name"]] = m["txt"]

    def holds(self):
        """What this page shows of the items of this test."""
        with self.lock:
            here = {n for n in names(self.topo) if n.startswith(MINE)}
            return {"items": sorted(here),
                    "cables": sorted((e["name"], e["num"], e["lan"])
                                     for e in self.topo.get("edge", [])
                                     if e["name"] in here),
                    "places": {n: p for n, p in self.pos.items()
                               if n in here},
                    "notes": {n: t for n, t in self.note.items()
                              if t and n in here},
                    "states": {n: s for n, s in self.state.items()
                               if n in here}}

    def close(self):
        self.halt = True
        self.join(5)
        self.ws.close()


def names(topo):
    return {x["name"] for kind in ("kvm", "cnt", "endp")
            for x in topo.get(kind, [])}


def same(what, page, want, secs=10):
    """page holds want within secs."""
    def differ():
        got = page.holds()
        return ["%s: %s, wanted %s" % (k, got[k], v) for k, v in want.items()
                if got[k] != v]
    end = time.time() + secs
    while differ() and time.time() < end:
        time.sleep(0.2)
    if page.ws.closed:
        raise Fail("%s: its websocket is closed" % what)
    if differ():
        raise Fail("%s: %s" % (what, "; ".join(differ())))


def agent_of(name):
    for pid in pgrep("cloonix-agent"):
        with open("/proc/%d/cgroup" % pid) as f:
            if name in f.read().replace("\n", "/").split("/"):
                return pid
    raise Fail("no agent of %s in /proc" % name)


def t_state():
    if TOY:
        raise Skip("a toy: the agent of one cnt is not told from another's")
    w = Web()
    stay = Page(w)
    pid = 0
    try:
        add_cnt(C, "v")
        wait_topo(C, True)
        same("the page that stays", stay, {"states": {C: "up"}})
        time.sleep(1)
        pid = agent_of(C)
        for sig, state in ((signal.SIGSTOP, "down"), (signal.SIGCONT, "up")):
            show("sudo kill -%s the agent of %s" % (sig.name[3:], C))
            sudo("kill", "-%s" % sig.name[3:], str(pid), quiet=True)
            same("the agent %s, the page that stays" % state, stay,
                 {"states": {C: state}}, 60)
            for k in range(3):
                n0 = len(stay.said)
                new = Page(w)
                same("the agent %s, a new page" % state, new,
                     {"items": [C], "states": {C: state}}, 2)
                time.sleep(0.3)
                new.close()
                if new.first != "topo":
                    raise Fail("a new page is told %s before the topology"
                               % new.first)
                if (C, state) in new.said and len(set(new.said)) > 1:
                    raise Fail("a new page is told %s" % new.said)
                if len(stay.said) > n0:
                    raise Fail("the agent %s: a page that arrives has the one "
                               "that stays told %s" % (state, stay.said[n0:]))
    finally:
        if pid:
            sudo("kill", "-CONT", str(pid), quiet=True)
        stay.close()
    delete(C)
    print("      the agent of a cnt lost then back: 6 new pages told so, "
          "the page there not disturbed")


def t_places():
    w = Web()
    b, other = BTS[:2]
    stay = Page(w)
    try:
        must(cli("add", "bt", other), "add bt")
        must(cli("add", "bt", b), "add bt")
        must(cli("cnf", b, "x=77", "y=-88"), "cnf x= y=")
        must(cli("cnf", b, "note=first"), "cnf note=")
        same("a bt placed", stay, {"places": {b: (77, -88)},
                                   "notes": {b: "first"}})
        delete(b)
        same("a bt deleted", stay, {"items": [other]})
        must(cli("add", "bt", b), "add bt")
        same("a bt made again", stay, {"items": [b, other], "places": {},
                                       "notes": {}})
        new = Page(w)
        same("a new page, a bt made again", new, {"items": [b, other]})
        time.sleep(0.5)
        new.close()
        same("a new page, a bt made again", new,
             {"places": {}, "notes": {}}, 0)
        delete(b)
        delete(other)
    finally:
        stay.close()
    print("      an item placed, deleted, made again: no place of the old "
          "one told")


def worker(k, over, said):
    """Its own items made, changed and deleted, no name shared; at the end a
    bt and a nat with its cable."""
    bts, nat, lan, i = BTS[2 * k:2 * k + 2], NATS[k], LANS[k], 0

    def go(*args):
        r = cli(*args, quiet=True)
        if r.returncode:
            said.append("%s: %s" % (" ".join(args),
                                    (r.stdout + r.stderr).strip()[:200]))

    while True:
        i += 1
        for b in bts:
            go("add", "bt", b)
            go("cnf", b, "x=%d" % (100 * k + i), "y=%d" % -i)
        go("cnf", bts[0], "note=turn %d of %d" % (i, k))
        go("add", "nat", nat)
        go("plug", nat, lan)
        go("cnf", nat, "x=%d" % i, "y=%d" % (100 * k))
        go("del", bts[1])
        if over.is_set():
            break
        go("unplug", nat, lan)
        go("del", nat)
        go("del", bts[0])


def t_churn():
    w = Web()
    over, said, pages = threading.Event(), [], [Page(w)]
    jobs = [threading.Thread(target=worker, args=(k, over, said), daemon=True)
            for k in range(3)]
    try:
        for j in jobs:
            j.start()
        end, nb = time.time() + 8, 0
        while time.time() < end:
            new = Page(w)
            nb += 1
            if nb % 8:
                time.sleep(0.05)
                new.close()
            else:
                pages.append(new)
            time.sleep(0.05)
        over.set()
        for j in jobs:
            j.join(60)
        if said:
            raise Fail("%d commands refused: %s" % (len(said), said[:3]))
        pages.append(Page(w))
        time.sleep(1)
        want = pages[-1].holds()
        net = {n for n in ti.topo_names() if n.startswith(MINE)}
        if set(want["items"]) != net or len(net) != 6:
            raise Fail("the last page shows %s, the net has %s"
                       % (want["items"], sorted(net)))
        if set(want["places"]) != net or len(want["notes"]) != 3 or \
                len(want["cables"]) != 3:
            raise Fail("the last page: %s" % want)
        for k, page in enumerate(pages):
            same("the page %d of %d" % (k, len(pages)), page, want, 3)
    finally:
        over.set()
        for page in pages:
            page.close()
    print("      %d pages opened, %d kept: the same %d items, places, notes "
          "and cables on each" % (nb, len(pages), len(want["items"])))


class Capture(threading.Thread):
    """A reader of a capture on its socket: the numbers of the echo requests
    in it."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect(path)
        self.seqs, self.left = [], b""
        self.start()

    def run(self):
        buf, off = b"", 24
        while True:
            try:
                d = self.s.recv(1 << 16)
            except OSError:
                break
            if not d:
                break
            buf += d
            while len(buf) >= off + 16:
                cap = struct.unpack_from("<I", buf, off + 8)[0]
                if len(buf) < off + 16 + cap:
                    break
                f = buf[off + 16:off + 16 + cap]
                if f[12:14] == b"\x08\x00" and f[23] == 1 and f[34] == 8:
                    self.seqs.append(struct.unpack(">H", f[40:42])[0])
                off += 16 + cap
        self.left = buf[off:]

    def close(self):
        try:
            self.s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.join(5)
        self.s.close()


def once(what, seqs):
    """What is wrong with the numbers a reader got."""
    twice = len(seqs) - len(set(seqs))
    lost = seqs[-1] - seqs[0] + 1 - len(set(seqs)) if seqs else 0
    if twice or lost or seqs != sorted(seqs):
        return ["%s: %d frames, %d twice, %d missing" % (what, len(seqs),
                                                         twice, lost)]
    return []


def t_sniffers():
    path = "/var/lib/cloonix/%s/snf/%s_0_pcap_sock" % (NET, C)
    nb, wrong, got = 2500, [], []
    for name, ip in ((C, "10.73.0.1/24"), (C2, "10.73.0.2/24")):
        add_cnt(name, "s" if name == C else "v")
        wait_answer(name)
        must(cli("plug", name, "eth0", L), "plug %s" % name)
        address(name, 0, ip)
    ping(C, "10.73.0.2")
    if not os.path.exists(path):
        raise Skip("no %s: a toy, its files are in its container" % path)

    def flow():
        ssh(C, "ping -q -i 0.002 -c %d 10.73.0.2" % nb, timeout=120)

    def comes(k, over):
        while not over.is_set():
            try:
                c = Capture(path)
            except OSError:
                time.sleep(0.02)
                continue
            time.sleep(0.05 + 0.07 * k)
            c.close()
            got.append(len(c.seqs))
            wrong.extend(once("a reader that comes and goes", c.seqs))

    def play(during):
        over = threading.Event()
        jobs = [threading.Thread(target=comes, args=(k, over), daemon=True)
                for k in range(3)]
        for j in jobs:
            j.start()
        f = threading.Thread(target=flow, daemon=True)
        f.start()
        during()
        f.join(130)
        time.sleep(0.5)
        over.set()
        for j in jobs:
            j.join(10)

    stay = [Capture(path) for _ in range(2)]
    cli_ones = [Sniff(C, 0, "icmp"), Sniff(C, 0, "icmp")]
    for s in cli_ones:
        s.keep = 3 * nb
        s.start()
    play(lambda: None)
    for s in cli_ones:
        s.stop()
    for c in stay:
        c.close()
    for what, seqs in [("a reader that stays", c.seqs) for c in stay] + [
            ("a cli sniff", [struct.unpack(">H", f[40:42])[0] for f in
                             s.packets if f[34] == 8]) for s in cli_ones]:
        wrong.extend(once(what, seqs))
        if len(seqs) != nb:
            wrong.append("%s: %d frames of the %d sent" % (what, len(seqs),
                                                           nb))
    for s in cli_ones:
        if s.gaps:
            wrong.append("a cli sniff: %d numbers missing" % s.gaps)
    if wrong:
        raise Fail("%d wrong: %s" % (len(wrong), "; ".join(wrong[:6])))
    print("      %d frames, 4 readers with all of them, %d that came and "
          "went, each frame once" % (nb, len(got)))
    n = len(got)

    def off_on():
        for _ in range(4):
            time.sleep(0.6)
            for word in ("off", "on"):
                must(cli("cnf", C, "eth0", "sniff=" + word, quiet=True),
                     "sniff=" + word)

    play(off_on)
    if wrong:
        raise Fail("the capture off and on 4 times: %d wrong: %s"
                   % (len(wrong), "; ".join(wrong[:6])))
    print("      the capture off and on 4 times among %d readers: each frame "
          "once" % (len(got) - n))


def receivers(path):
    """The connections on the socket of a capture, the listener left out."""
    with open("/proc/net/unix") as f:
        return sum(line.split()[-1] == path and line.split()[5] == "03"
                   for line in f)


def recording(path):
    if not until(lambda: receivers(path), 10):
        raise Fail("a record started: nobody reads its capture in 10 s")


def told(ws, *kinds):
    """The next message of one of those types, within 10 s."""
    end, left = time.time() + 10, ws.__dict__.setdefault("left", [])
    while time.time() < end and not ws.closed:
        while left:
            m = left.pop(0)
            if m["type"] in kinds:
                return m
        left += ws.read(0.05)
    raise Fail("/rec: none of %s in 10 s" % ", ".join(kinds))


def t_records():
    w = Web()
    path = "/var/lib/cloonix/%s/snf/%s_0_pcap_sock" % (NET, C)
    if not in_topo(C):
        add_cnt(C, "s")
    if not os.path.exists(path):
        raise Skip("no %s: a toy, its files are in its container" % path)

    def start(nb):
        return {"cmd": "start", "dir": "pcap/tisub",
                "ifaces": [{"name": C, "num": 0}] * nb}

    taken = refused = 0
    for _ in range(8):
        a, b = w.ws("/rec", quiet=True), w.ws("/rec", quiet=True)
        try:
            a.send(start(12))
            told(a, "started")
            recording(path)
            a.send(b"", op=8)
            for _ in range(6):
                b.send(start(1))
            said = [told(b, "started", "error")["type"] for _ in range(6)]
            end = time.time() + 10
            while "started" not in said:
                if time.time() > end:
                    raise Fail("the page that recorded is gone, a record is "
                               "refused 10 s later: record already running")
                b.send(start(1))
                said.append(told(b, "started", "error")["type"])
            refused += said.index("started")
            taken += 1
            recording(path)
            b.send({"cmd": "stop"})
            told(b, "stopped")
            time.sleep(0.1)
            if receivers(path):
                raise Fail("a record told stopped: %d receivers of its "
                           "capture are there yet" % receivers(path))
        finally:
            a.close()
            b.close()
    print("      %d records as that of another page ends, %d refused before, "
          "each ended by its stop" % (taken, refused))


def t_websharks():
    w, sock = Web(), "sock_%s_0" % C
    start = "/ctl/start?sock=%s&snf_sock=%s_0" % (sock, C)
    path = "/var/lib/cloonix/%s/snf/%s_0_pcap_sock" % (NET, C)
    if not in_topo(C):
        add_cnt(C, "s")
    if not os.path.exists(path):
        raise Skip("no %s: a toy, its files are in its container" % path)
    wrong = []

    def live():
        return [p for p in pgrep("cloonix-webshark") if sock in cmdline(p)]

    def one(what):
        st, body = w.request("GET", what, quiet=True)
        if st != 200:
            wrong.append("%s: %d %s" % (what, st, body.strip()[:100]))

    def ask(what):
        t = threading.Thread(target=one, args=(what,))
        t.start()
        return t

    for _ in range(5):
        for t in [ask(start) for _ in range(3)]:
            t.join()
        if len(live()) != 1:
            wrong.append("3 starts at once: %d websharks" % len(live()))
        while live():
            ask("/ctl/stop?sock=" + sock).join()
        t = ask(start)
        end = time.time() + 10
        while not live() and time.time() < end:
            time.sleep(0.01)
        ask("/ctl/stop?sock=" + sock).join()
        t.join()
        if live():
            wrong.append("a stop during a start: %d webshark left"
                         % len(live()))
            ask("/ctl/stop?sock=" + sock).join()
    if wrong:
        raise Fail("%d wrong: %s" % (len(wrong), "; ".join(wrong)))
    print("      3 starts at once, 5 times: one webshark; a stop during a "
          "start, 5 times: none left")


def printed(ws, secs, last=None, over=None):
    """The numbers of the lines a console shows, to the last, to its close or,
    over set, to a silence."""
    got, more, end = b"", b"", time.time() + secs
    while time.time() < end and not ws.closed and \
            not (last and b"\n%d\r" % last in got[-99999:]) and \
            not (over and over.is_set() and not more):
        more = b"".join(p for op, p in ws.frames(0.2) if op in (1, 2))
        got += more
    return [int(n) for n in re.findall(rb"[\r\n](\d{6})(?=\r\n)", got)]


def t_consoles():
    w, wrong = Web(), []
    first, last, slow = 100000, 120000, 100800
    whole = list(range(first, last + 1))
    if not in_topo(C):
        add_cnt(C, "s")
    wait_answer(C)
    path = "/sh-%s/%%s/%s/ws" % (NET, C)
    shells = [w.ws(path % "ssh", quiet=True) for _ in range(4)]
    for ws in shells:
        # no seq in a toy
        ws.send(b"for ((i=%d;i<=%d;i++)); do echo $i; done; exit\r"
                % (first, last), op=2)
    for ws in shells:
        nums = printed(ws, 60)
        if nums != whole or not ws.closed:
            wrong.append("an ssh console: %d lines of %d, to %s, %s" % (
                len(nums), len(whole), nums[-1:],
                "closed" if ws.closed else "open yet"))
        ws.close()
    stay = w.ws(path % "box", quiet=True)
    stay.frames(1)
    stay.send(b"for ((i=%d;i<=%d;i++)); do echo $i; sleep 0.002; done\r"
              % (first, slow), op=2)
    come, jobs, over = [], [], threading.Event()

    def page():
        ws = w.ws(path % "box", quiet=True)
        come.append(printed(ws, 60, over=over))
        ws.close()

    for _ in range(4):
        jobs.append(threading.Thread(target=page, daemon=True))
        jobs[-1].start()
    nums = printed(stay, 60, slow)
    over.set()
    for j in jobs:
        j.join(40)
    stay.close()
    if nums != list(range(first, slow + 1)):
        wrong.append("the console that stays: %d lines of %d, %s to %s" % (
            len(nums), slow - first + 1, nums[:1], nums[-1:]))
    for nums in come:
        wrong.extend(once("a console that comes", nums))
    if wrong:
        raise Fail("%d wrong: %s" % (len(wrong), "; ".join(wrong)))
    print("      4 ssh consoles whole to their exit; %s lines in the pages "
          "that came to a console, each once" % " ".join(
              str(len(n)) for n in come))


def sub_newcomer():
    clean(C, C2, *(BTS + NATS))
    try:
        steps(t_state, t_places, t_churn, t_sniffers, t_records,
              t_websharks, t_consoles,
              mend=lambda: clean(C, C2, *(BTS + NATS)))
    finally:
        clean(C, C2, *(BTS + NATS))


if __name__ == "__main__":
    run("what a newcomer is told", sub_newcomer)
