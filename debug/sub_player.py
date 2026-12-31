#!/usr/bin/env python3
"""sub_player - a player who throws dice, against a model of the net.

Requests of every kind on a few names, those of an item, of a lan and of
another kind being the same ones; alone, or two at the same instant by two
clients. After each throw the topology of the server is that of the model:
two at once are as the one then the other, in some order, one of them being
refused when the item is busy with the other. A request refused by a server
that had no time, on a loaded machine, is said, and the game starts again from
an empty net.

A throw that leaves another state is a fault of the server or of the model:
the throws before it are played again on an empty net, fewer and fewer of
them, and the shortest list that still fails is told, ready to paste.

At its end, after del all: no item, no lan, no process, and the daemons hold
the descriptors they held before.

    PLAYER_SECS=30 PLAYER_SEED=<n> ./sub_player.py [net] [peer]
"""
import copy
import random
from sublib import *

SECS = env_i("PLAYER_SECS", 30)
SEED = env_i("PLAYER_SEED", int(time.time()) % 100000)
NAMES = ["tisubY%d" % i for i in range(5)]
LANS = ["tisubGl8", "tisubGl9", NAMES[0]]
# kind: what its add takes, its interfaces
KINDS = {"cnt": (("eth=2", CNT_ROOTFS), ("eth0", "eth1")),
         "tap": ((), ("",)),
         "nat": ((), ("",)),
         "a2b": ((), ("A", "B")),
         "sat": (("gateways=1", "terminals=1"), ("gw1", "st1")),
         "lte": (("enbs=1", "pdns=1", "ues=1"), ("pdn1", "ue1")),
         "bt": ((), ()),
         "c2c": ((PEER,), ("",))}
# the number of an interface, all that goes to the server
NUMS = {"": 0, "eth0": 0, "A": 0, "gw1": 0, "pdn1": 0, "eth1": 1, "B": 1,
        "st1": 4, "ue1": 4}
# said by a server that had no time, the machine doing something else: a few
# in a run
SLOW_MAX = 3
SLOW = re.compile(r"TIMEOUT|never answered|not ready|in \d+ s|did not end")


def played_on(state, words):
    """what the model answers and becomes: {name: kind, lans, sniffed, cut}"""
    s = copy.deepcopy(state)
    verb, *w = words
    if verb == "add":
        if w[1] in s or w[1] in [l for o in s.values()
                                 for l in o["lans"].values()]:
            return False, state
        s[w[1]] = {"kind": w[0], "lans": {}, "sniffed": set(), "cut": set()}
        return True, s
    if verb == "del":
        if w[0] == "all":
            return True, {}
        return (True, s) if s.pop(w[0], None) else (False, state)
    # a place is set before the add too, as the demos do
    if w[1].startswith("x="):
        return True, state
    it = s.get(w[0])
    if not it:
        return False, state
    ifaces = KINDS[it["kind"]][1]
    i, last = NUMS["" if len(w) == 2 else w[1]], w[-1]
    if i not in [NUMS[j] for j in ifaces]:
        return False, state
    if verb == "plug":
        if i in it["lans"] or last in s:
            return False, state
        it["lans"][i] = last
    elif verb == "unplug":
        if it["lans"].get(i, last) != last:
            return False, state
        it["lans"].pop(i, None)
    else:
        key, val = last.split("=")
        if key == "link" and it["kind"] != "cnt":
            return False, state
        held = it["sniffed" if key == "sniff" else "cut"]
        if it["kind"] == "cnt":         # seen() has those of a cnt alone
            (held.add if val in ("on", "down") else held.discard)(i)
    return True, s


def related(a, b):
    """a name in common, an item or a lan, or all of them"""
    return "all" in (a[1], b[1]) or bool(
        set(a[1:]) & set(b[1:]) & set(NAMES + LANS))


def outcomes(state, volley):
    """What the server may answer to these requests and hold after them: they
    are played in some order. Two on one item: the second may be refused, the
    item busy with the first; the first may be told ko once done, overtaken by
    the second; what is to be gone and is gone already is ok."""
    if len(volley) == 1:
        ok, s = played_on(state, volley[0])
        yield [ok], s
        return
    for x, y in ((0, 1), (1, 0)):
        a, b = volley[x], volley[y]
        ok_a, mid = played_on(state, a)
        ok_b, s = played_on(mid, b)

        def told(first, second):
            return [first, second] if x == 0 else [second, first]
        yield told(ok_a, ok_b), s
        if related(a, b):
            yield told(ok_a, False), mid
            yield told(False, ok_b), s
            if b[0] in ("del", "unplug"):
                yield told(ok_a, True), s


class Player:
    def __init__(self, client):
        self.client, self.tid, self.slow = client, 0, []
        self.nets = client.load_config()[0]
        self.where = client.resolve(NET, self.nets)
        self.doors = [client.Doorways(*self.where) for _ in range(2)]

    def close(self):
        for d in self.doors:
            d.close()

    def ask(self, door, words):
        self.tid += 1
        door.send_json(dict(self.client.to_json(list(words), self.nets, NET),
                            tid=self.tid))
        return self.tid

    def answer(self, door, tid, words):
        door.sock.settimeout(60)
        while True:
            got = door.recv_json()
            if got is None:
                raise Fail("%s: no answer%s" % (" ".join(words), "" if
                           door.quiet else ", the server closed the link"))
            if got.get("tid") == tid:
                return got

    def topology(self):
        """asked by a link of its own, which subscribes to what follows"""
        door, words = self.client.Doorways(*self.where), ("dump", "json")
        try:
            t = self.answer(door, self.ask(door, words), words)
        finally:
            door.close()
        s = {o["name"]: {"kind": k, "lans": {}, "sniffed": set(),
                         "cut": set()} for k in KINDS for o in t.get(k) or ()}
        for o in t.get("cnt") or ():
            for n, e in enumerate(o["eth_table"]):
                if e["endp_type"] == 14:
                    s[o["name"]]["sniffed"].add(n)
                if e["link_down"]:
                    s[o["name"]]["cut"].add(n)
        for e in t.get("endp") or ():
            if e["name"] in s:
                s[e["name"]]["lans"][e["num"]] = " ".join(e["lans"])
            else:
                s[e["name"]] = {"kind": "no item", "sniffed": set(),
                                "lans": {e["num"]: str(e["lans"])}}
        return seen(s)

    def throw(self, states, volley):
        """the volley played on the server, the states it may be in after it:
        two when nothing tells which request came first, a c2c plugged and
        unplugged at once; the next request on it tells"""
        tids = [self.ask(d, w) for d, w in zip(self.doors, volley)]
        got = [self.answer(d, t, w) for d, t, w in zip(self.doors, tids,
                                                        volley)]
        oks = [g.get("fctident") == "status_ok" for g in got]
        slow = [self.client.reason(g) for g, ok in zip(got, oks)
                if not ok and SLOW.search(self.client.reason(g))]
        if slow:
            self.slow += slow
            if len(self.slow) > SLOW_MAX:
                raise Fail("%d requests refused by a server too slow: %s"
                           % (len(self.slow), "; ".join(self.slow)))
            print("      too slow, from an empty net again: %s" % slow)
            return self.throw([self.topology()], [("del", "all")])
        has, left = self.topology(), []
        fits = [s for state in states for told, s in outcomes(state, volley)
                if told == oks]
        for s in fits:
            if seen(s) == has and s not in left:
                left.append(s)
        if left:
            return left
        raise Fail("%s: %s; the net is\n  %s\nand not\n  %s" % (
            " and at once ".join(" ".join(w) for w in volley),
            ", ".join("ok" if g.get("fctident") == "status_ok" else
                      "ko, " + self.client.reason(g) for g in got),
            told(has), "\n  nor ".join(told(seen(s)) for s in fits) or
            "any the model can give with these answers"))


def seen(state):
    """what is compared: the captures of the eths alone, and not the lan of a
    c2c, in the topology once it is peered"""
    return {n: dict(o, sniffed=o["sniffed"] if o["kind"] == "cnt" else set(),
                    lans={} if o["kind"] == "c2c" else o["lans"])
            for n, o in state.items()}


def told(state):
    return "; ".join("%s %s %s" % (o["kind"], n, " ".join(
        ["%d:%s" % l for l in sorted(o.get("lans", {}).items())] +
        ["%d sniffed" % i for i in sorted(o.get("sniffed", ()))] +
        ["%d cut" % i for i in sorted(o.get("cut", ()))]))
        for n, o in sorted(state.items())) or "empty"


def dice(rnd, state):
    """a request: on what is there most often, on nothing now and then"""
    name, r = rnd.choice(NAMES), rnd.random()
    kind = state[name]["kind"] if name in state else rnd.choice(list(KINDS))
    if r < 0.01:
        return ("del", "all")
    if r < (0.10 if name in state else 0.85):
        kind = rnd.choice(list(KINDS))
        return ("add", kind, name) + KINDS[kind][0]
    if r < 0.25:
        return ("del", name)
    itf = (name,) + tuple(i for i in (rnd.choice(KINDS[kind][1] or
                                                 ("eth0",)),) if i)
    if r < 0.55:
        return ("plug",) + itf + (rnd.choice(LANS),)
    if r < 0.75:
        on = state.get(name, {}).get("lans", {}).get(NUMS["".join(itf[1:])])
        return ("unplug",) + itf + (on if on and rnd.random() < 0.8 else
                                    rnd.choice(LANS),)
    if r < 0.90:
        return ("cnf",) + itf + ("sniff=" + rnd.choice(("on", "off")),)
    if kind == "cnt":
        return ("cnf",) + itf + ("link=" + rnd.choice(("down", "up")),)
    return ("cnf", name, "x=%d" % rnd.randrange(100), "y=5")


def shorter(player, volleys, secs):
    """the shortest list found in secs that still fails"""
    end = time.time() + secs

    def fails(some):
        states = player.throw([player.topology()], [("del", "all")])
        for v in some:
            try:
                states = player.throw(states, v)
            except Fail as err:
                return str(err)
        return None

    n, best = 1, None
    while n < 2 * len(volleys) and not best and time.time() < end:
        best = volleys[-n:] if fails(volleys[-n:]) else None
        n *= 2
    i = 0
    while best and i < len(best) and time.time() < end:
        if fails(best[:i] + best[i+1:]):
            best = best[:i] + best[i+1:]
        else:
            i += 1
    return best


def pasted(volleys):
    return "\n".join(" & ".join("cloonix cli %s %s" % (NET, " ".join(w))
                                for w in v) for v in volleys)


def player():
    client, = client_modules("client")
    clean(*NAMES)
    before = {b: ti.fds_of(b) for b in ("cloonix-main-server",
                                        "cloonix-suid-power", "cloonix-lan")}
    rnd, end = random.Random(SEED), time.time() + SECS
    p, states, volleys = Player(client), [{}], []
    show("a throw after the other for %d s, PLAYER_SEED=%d" % (SECS, SEED))
    try:
        while time.time() < end:
            volleys.append([dice(rnd, states[0]) for _ in
                            range(2 if rnd.random() < 0.3 else 1)])
            try:
                states = p.throw(states, volleys[-1])
            except Fail as err:
                best = shorter(p, volleys, 60)
                raise Fail("PLAYER_SEED=%d, throw %d: %s\n%s" % (
                    SEED, len(volleys), err, "the shortest that still "
                    "fails:\n" + pasted(best) if best else
                    "it does not fail again; the last ones:\n" +
                    pasted(volleys[-12:])))
        print("      %d throws, each as the model" % len(volleys))
        p.throw(states, [("del", "all")])
    finally:
        p.close()
        cli("del", "all")
    deadline = time.time() + 60
    while True:
        still = [cmdline(q) for q in pgrep("cloonix-.*tisubY")]
        more = ["%s holds %d descriptors, %d before" % (b, ti.fds_of(b), n)
                for b, n in before.items() if ti.fds_of(b) > n + 1]
        if not still + more:
            return
        if time.time() > deadline:
            raise Fail("left by the player:\n  %s" % "\n  ".join(still + more))
        time.sleep(0.2)


if __name__ == "__main__":
    run("player", player)
