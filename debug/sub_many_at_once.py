#!/usr/bin/env python3
"""sub_many_at_once - thousands of requests, dozens in flight, on some
connections that wait for no answer before the next one.

  known    names of one connection, one request in flight on each: a model
           says whether it exists, on which lan, sniffed, cut; each answer
           is the one the model wants, an add of what is there refused, a
           del of nothing too; now and then the list of dump commands is
           asked, and the names with nothing in flight are in it as the
           model has them, so that an ok means that it is done
  shared   names of all the connections, any request at any time: answered
           once, ok or ko
  end      no request without its answer nor with two; the server there;
           del all, nothing left, no process of the items; one of each
           kind is made again and deleted

    MANY_SECS=40 MANY_SEED=<n> ./sub_many_at_once.py [net] [peer]
"""
import random
import sys
from sublib import *

SECS = env_i("MANY_SECS", 40)
SEED = env_i("MANY_SEED", int(time.time()) % 100000)
CONNS = 4
LANS = ["tisubGl%d" % i for i in range(5)]
# kind: what its add takes, its interfaces, what its cnf takes
KINDS = {"cnt": (("eth=2", CNT_ROOTFS), ("eth0", "eth1"),
                 (("eth0", "link=down"), ("eth1", "link=up"), ("x=3", "y=4"),
                  ("note=a note",))),
         "tap": ((), ("",), (("x=1", "y=2"),)),
         "nat": ((), ("",), (("note=n",),)),
         "a2b": ((), ("A", "B"), (("A2B", "delay=3"), ("B2A", "loss=1"))),
         "sat": (("gateways=1", "terminals=1"), ("gw1", "st1"),
                 (("x=1", "y=2"),)),
         "lte": (("enbs=1", "pdns=1", "ues=1"), ("pdn1", "ue1"),
                 (("ue1", "x=100", "y=0"),))}


class Item:
    def __init__(self, kind, name):
        self.kind, self.name = kind, name
        self.there, self.lans, self.sniffed = False, {}, set()
        self.busy = False


class Conn:
    def __init__(self, client, nb, rnd):
        self.client, self.rnd = client, rnd
        self.door = client.Doorways(*client.resolve(
            NET, client.load_config()[0]))
        self.items = [Item(k, "tisubG%d%s%d" % (nb, k, i)) for k in KINDS
                      for i in range(3 if k == "cnt" else 1)]
        # tid: what was asked, what is wanted, what the ok changes
        self.waits, self.done, self.asked, self.nb = {}, set(), 0, 0

    def ask(self, words, want=None, then=None):
        self.nb += 1
        self.waits[self.nb] = (words, want, then, time.time())
        self.door.send_json(dict(self.client.to_json(list(words)),
                                 tid=self.nb))

    def known(self, it):
        """a request on an item of its own, and the answer wanted"""
        add, ifaces, cnfs = KINDS[it.kind]
        r, i = self.rnd.random(), self.rnd.choice(ifaces)
        plug = [it.name] + ([i] if i else [])
        on, lan = it.lans.get(i), self.rnd.choice(LANS)

        def set_there(v):
            it.there, it.lans, it.sniffed = v, {}, set()

        if not it.there and r < 0.8 or it.there and r < 0.05:
            return ("add", it.kind, it.name) + add, not it.there, \
                lambda: set_there(True)
        if r < 0.2 or not it.there and r < 0.9:
            return ("del", it.name), it.there, lambda: set_there(False)
        if r < 0.5:
            return ("plug", *plug, lan), it.there and not on, \
                lambda: it.lans.update({i: lan})
        if r < 0.7:
            lan = on if on and r < 0.65 else lan
            return ("unplug", *plug, lan), it.there and on in (None, lan), \
                lambda: it.lans.pop(i, None)
        if r < 0.85:
            v = self.rnd.choice(("on", "off"))
            return ("cnf", *plug, "sniff=" + v), it.there, \
                lambda: (it.sniffed.add if v == "on" else
                         it.sniffed.discard)(i)
        return ("cnf", it.name) + self.rnd.choice(cnfs), \
            True if it.there else None, None

    def shared(self):
        kind = self.rnd.choice(list(KINDS))
        name = "tisubGs%s%d" % (kind, self.rnd.randrange(2))
        add, ifaces, cnfs = KINDS[kind]
        i = self.rnd.choice(ifaces)
        on = [name] + ([i] if i else [])
        lan = self.rnd.choice(LANS)
        return self.rnd.choice((
            ("add", kind, name) + add, ("add", kind, name) + add,
            ("del", name), ("plug", *on, lan), ("unplug", *on, lan),
            ("cnf", *on, "sniff=on"), ("cnf", *on, "sniff=off"),
            ("cnf", name) + self.rnd.choice(cnfs)))

    def step(self, most):
        """as many requests more as are answered"""
        while len(self.waits) < most:
            r, free = self.rnd.random(), [i for i in self.items if not i.busy]
            if r < 0.02:
                self.ask(("dump", "commands"),
                         {i.name: (i.there, dict(i.lans), set(i.sniffed))
                          for i in free})
                # what is asked behind it may be done before it is read
                for i in free:
                    i.busy = True
                self.waits[self.nb] += (free,)
            elif r < 0.6 and free:
                it = self.rnd.choice(free)
                words, want, then = self.known(it)
                it.busy = True
                self.ask(words, want, then)
                self.waits[self.nb] += ([it],)
            else:
                self.ask(self.shared())

    def answer(self, secs):
        self.door.sock.settimeout(secs)
        got = self.door.recv_json()
        if got is None:
            if self.door.quiet:
                return False
            raise Fail("the server closed the connection, %d requests in "
                       "flight" % len(self.waits))
        what, tid = got.get("fctident", ""), got.get("tid")
        if "status" not in what and what != "list_commands_resp":
            return True
        if tid in self.done or tid not in self.waits:
            raise Fail("the request %s answered twice: %s" % (tid, got))
        self.done.add(tid)
        words, want, then, _, *busy = self.waits.pop(tid)
        self.asked += 1
        if what == "list_commands_resp":
            self.listed(json.dumps(got), want)
        else:
            ok = what == "status_ok"
            if want is not None and ok != want:
                raise Fail("%s: %s, %s wanted; it says %s"
                           % (" ".join(words), "ok" if ok else "ko",
                              "ok" if want else "ko", got))
            if ok and then:
                then()
        for it in busy[0] if busy else ():
            it.busy = False
        return True

    def listed(self, text, want):
        """the names of the model in a list of dump commands"""
        for name, (there, lans, sniffed) in want.items():
            if there != bool(re.search(r" add \w+ %s[ \"]" % name, text)):
                raise Fail("%s %s, dump commands says the contrary"
                           % (name, "there" if there else "deleted"))
            has = {i: l for i, l in re.findall(
                r" plug %s (?:(\w+) )?(tisubGl\d)" % name, text)}
            if has != lans:
                raise Fail("%s is on %s, dump commands has %s"
                           % (name, lans, has))
            has = set(re.findall(r" cnf %s (?:(\w+) )?sniff=on" % name, text))
            if has != sniffed:
                raise Fail("%s sniffed on %s, dump commands has %s"
                           % (name, sniffed, has))


def left():
    return sorted(set(re.findall(r"tisubG\w+", dump_list())))


def many_at_once():
    client, = client_modules("client")
    sys.setswitchinterval(0.001)
    show("%d connections, requests at once for %d s, MANY_SEED=%d"
         % (CONNS, SECS, SEED))
    conns = [Conn(client, i, random.Random(SEED + i)) for i in range(CONNS)]
    end = time.time() + SECS
    try:
        while time.time() < end:
            for c in conns:
                c.step(16)
                while c.answer(0.002):
                    pass
        end = time.time() + 60
        while any(c.waits for c in conns):
            for c in conns:
                if c.waits:
                    c.answer(0.1)
            if time.time() > end:
                raise Fail("not answered in 60 s:\n  %s" % "\n  ".join(
                    " ".join(w[0]) for c in conns for w in c.waits.values()))
        print("      %d requests, each answered once, as the model wants"
              % sum(c.asked for c in conns))
    finally:
        for c in conns:
            c.door.close()
        must(cli("del", "all"), "del all")
    if left():
        raise Fail("there after the del all: %s" % left())
    end = time.time() + 5
    while True:
        still = [cmdline(p) for p in pgrep("cloonix-.*tisubG")]
        if not still:
            break
        if time.time() > end:
            raise Fail("still running after the del all:\n  %s"
                       % "\n  ".join(still))
        time.sleep(0.1)
    for kind, (add, _, _) in KINDS.items():
        must(cli("add", kind, "tisubGz" + kind, *add), "add " + kind)
        delete("tisubGz" + kind)


if __name__ == "__main__":
    run("many requests at once", many_at_once)
