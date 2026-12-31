# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_why.py - cloonix cli <net> why <machine> <machine or address> [<port>]

One ping, or one connection to a port, followed on every cable: where it stops,
then what the machine of that place says of it. Nothing is changed.
--lines, after the names, is for a program: a line each, the words separated by
one space, <itf> being - for an item with one interface:

  hop <ms> <machine> <itf> <in|out> <question|answer|error> <text>
  end <reached|lost> <machine> <itf> <sentence>
  cause <machine> <sentence>       certain, it explains the end
  look <machine> <sentence>        seen on the way, may explain it
  try <a whole line of cloonix>    0 to 3 of them

The hops are in the order of time, <ms> from the first with 3 decimals; an item
crossed (a2b, nat, c2c, sat ...) is a machine too, by its name. question: from
the first machine to the other; answer: the way back; error: an icmp that says
no, on its way to the one it is told to. There is one end, after the hops. The
exit is 0 for reached, 1 for lost; with no line end nothing was sent, stderr
says why."""
import collections
import ipaddress
import json
import re
import socket
import struct
import sys
import threading
import time

# the client module, cloonix_lab.py and cloonix_reach.py
CL = LAB = REACH = None

# captures at once, frames kept, tunnels one in the other
ALL_MAX, FRAMES_MAX, DEEP = 64, 20000, 12
# what may hold the ping, or be asked before it; vlan and mpls last, they read
# what is in them
FILTER = ("arp or icmp or icmp6 or ip proto 4 or ip proto 41 or ip proto 47 "
          "or ip proto 50 or udp port 4789 or udp port 8472 %sor vlan or mpls")
# the address of every nat on its lan
NAT = "10.117.0.1"
# that silence ends the frames; an answer known to have come is waited for
QUIET_S, LATE_S = 0.1, 1.5


# --- what is in a frame ---

# over: in words, what is around it
Packet = collections.namedtuple("Packet", "src dst proto body ttl over")
# a frame seen, its time in us
Seen = collections.namedtuple("Seen", "t name itf smac dmac p")
Hop = collections.namedtuple("Hop", "t name itf way kind text p smac dmac")


def ip_text(raw):
    return socket.inet_ntop(socket.AF_INET if len(raw) == 4 else
                            socket.AF_INET6, raw)


def peel(data, over=()):
    """The packets of an ethernet frame, each before the one it holds."""
    kind, at = struct.unpack_from("!H", data, 12)[0], 14
    while kind in (0x8100, 0x88a8) and len(over) < DEEP:
        tag, kind = struct.unpack_from("!HH", data, at)
        over, at = over + ("vlan %d" % (tag & 0xfff),), at + 4
    if kind == 0x0806:
        yield Packet(ip_text(data[at + 14:at + 18]), ip_text(
            data[at + 24:at + 28]), "arp", data[at + 6:at + 8], 0, over)
    else:
        yield from inside(kind, data[at:], over)


def inside(kind, data, over=()):
    while kind == 0x8847 and len(over) < DEEP:
        label, data = struct.unpack_from("!I", data)[0], data[4:]
        over += ("mpls %d" % (label >> 12),)
        if label & 0x100:
            kind = 0x0800 if data[0] >> 4 == 4 else 0x86dd
    if len(over) >= DEEP or kind not in (0x0800, 0x86dd):
        return
    if kind == 0x0800:
        size, frag = struct.unpack_from("!2xH2xH", data)
        if frag & 0x1fff:
            return
        a, b, proto, ttl, body = data[12:16], data[16:20], data[9], data[8], \
            data[(data[0] & 15) * 4:size or None]
    else:
        a, b, proto, ttl, body = data[8:24], data[24:40], data[6], data[7], \
            data[40:]
    a, b = ip_text(a), ip_text(b)
    yield Packet(a, b, proto, body, ttl, over)
    if proto in (4, 41):
        yield from inside(0x0800 if proto == 4 else 0x86dd, body,
                          over + ("ipip %s > %s" % (a, b),))
    elif proto == 47:
        flags, kind = struct.unpack_from("!HH", body)
        body = body[4 + 4 * sum(flags >> i & 1 for i in (15, 13, 12)):]
        over += ("gre %s > %s" % (a, b),)
        yield from peel(body, over) if kind == 0x6558 else \
            inside(kind, body, over)
    elif proto == 17 and struct.unpack_from("!H", body, 2)[0] in (4789, 8472):
        yield from peel(body[16:], over + ("vxlan %d %s > %s" % (
            int.from_bytes(body[12:15], "big"), a, b),))


def who_has(p):
    """("asks" or "says", the address) of an arp or of its icmp of ipv6."""
    if p.proto == "arp":
        return ("asks", p.dst) if p.body[1] == 1 else ("says", p.src)
    if p.proto == 58 and p.body[0] in (135, 136):
        return "asks" if p.body[0] == 135 else "says", ip_text(p.body[8:24])
    return "", ""


class Probe:
    """What is sent, known again on each cable by what a router or a nat
    leaves as it is: the data of a ping, the sequence of a tcp."""

    def __init__(self, to, port, size):
        self.to, self.port, self.size = to, port, size
        self.mark = self.id = None
        self.refused = False

    def kind(self, p):
        """question, answer, error or "" """
        if p.proto == 6 and self.port:
            flags, port = p.body[13], struct.unpack_from("!H", p.body, 2)[0]
            if flags & 0x12 == 2:
                if not self.mark and (p.dst, port) == (self.to, self.port):
                    self.mark = p.body[4:8]
                return "question" if p.body[4:8] == self.mark else ""
            if self.mark and flags & 6 and int.from_bytes(p.body[8:12], "big") \
               == (int.from_bytes(self.mark, "big") + 1) % (1 << 32):
                self.refused |= bool(flags & 4)
                return "answer"
        if p.proto not in (1, 58):
            return ""
        what, data, asks = p.body[0], p.body[8:], p.body[0] in (8, 128)
        if what in ((8, 0) if p.proto == 1 else (128, 129)):
            if not (self.mark or self.port) and asks and p.dst == self.to and \
               len(data) == self.size:
                self.mark, self.id = data, p.body[4:6]
            return "" if self.port or not self.mark or data[:self.size] != \
                self.mark[:len(data)] else "question" if asks else "answer"
        if not self.mark or what not in ((3, 11, 12) if p.proto == 1 else
                                         (1, 2, 3, 4)):
            return ""
        # the question quoted by an icmp, cut after 8 bytes at least
        try:
            told = next(inside(0x0800 if p.proto == 1 else 0x86dd, data))
        except (StopIteration, IndexError, OSError, struct.error):
            return ""
        same = told.body[4:8] == self.mark if told.proto == 6 else \
            told.proto in (1, 58) and told.body[4:6] == self.id
        return "error" if same else ""


ERRORS = {(3, 0): "no route to that network", (3, 1): "no answer from that "
          "machine", (3, 4): "too big for the next cable", (3, 9): "forbidden",
          (3, 10): "forbidden", (3, 13): "forbidden", (11, 0): "it turns in a "
          "loop, its time is over"}


# port unreachable, forbidden; for ipv6 too
REFUSALS = ((3, 3), (3, 9), (3, 10), (3, 13), (1, 1), (1, 4))


# --- the net ---

class World:
    """The net as dump commands has it, then what its machines say."""

    def __init__(self, lines):
        words = [l.split() for l in lines if l.startswith("cloonix")]
        self.words = [w[3:] for w in words]
        self.kind = dict((w[2], w[1]) for w in self.words if w[0] == "add")
        self.lan = dict(((w[1], "".join(w[2:-1])), w[-1])
                        for w in self.words if w[0] == "plug")
        for w in [w for w in self.words if w[0] == "add"]:
            nb = next((int(x[5:]) for x in w if x[:5] == "wlan="), 0)
            self.lan.update(((w[2], i), CL.lan_of(words, w[2], i))
                            for i in ["wlan%d" % i for i in range(nb)])
        # what each says, {name: {interface: mac}}, {address: [(name, itf,
        # mask)]}
        self.said, self.macs = {}, {}
        self.owner = {NAT: [(n, "", 24) for n, k in self.kind.items()
                            if k == "nat"]}

    def on(self, lan):
        return [e for e, l in self.lan.items() if l == lan]

    def guest(self, name):
        return self.kind.get(name) in ("cnt", "kvm")

    def around(self, name, but=""):
        """{a name that cables join to it, the nearest first: the way to it,
        [(name, lan)]}, by no cable of the lan but."""
        ways, todo = {name: []}, [name]
        for one in todo:
            for lan in [l for (n, _), l in self.lan.items() if n == one and
                        l != but]:
                for m, _ in self.on(lan):
                    if m not in ways:
                        ways[m] = ways[one] + [(m, lan)]
                        todo.append(m)
        return ways

    def hear(self, name, said):
        self.said[name] = said
        self.macs[name] = dict(re.findall(
            r"^\d+: ([^:@\s]+)[^\n]*link/ether (\S+)", said.get("link", ""),
            re.M))
        for itf, ip, mask in REACH.addresses(said.get("addr", "")):
            self.owner.setdefault(ip, []).append((name, itf, int(mask)))

    def has(self, name, ip):
        return name in [n for n, _, _ in self.owner.get(ip, ())]

    def own(self, name, like, itf=None):
        """[(interface, address, mask)] of its addresses of that family"""
        return [(i, ip, m) for ip, o in self.owner.items() for n, i, m in o
                if n == name and (":" in ip) == (":" in like) and
                itf in (None, i)]

    def who(self, mac):
        return next((n for n, m in self.macs.items() if mac in m.values()), "")

    def ports(self, name):
        """{port of a bridge of name: what bridge says of it, else ip}"""
        said = self.said.get(name, {})
        return dict((p.get("ifname"), p) for p in table_of(
            said.get("ports"))) or dict(
                (i, {"master": m}) for i, m in re.findall(
                    r"^\d+: ([^:@\s]+)[^\n]* master (\S+)",
                    said.get("link", ""), re.M))

    def lan_with(self, name, itf):
        return self.joined(self.lan.get((name, itf)))

    def joined(self, lan):
        """The ends of that lan and of those that a switch or an a2b joins to
        it."""
        lans, ends = [lan], []
        for lan in filter(None, lans):
            for n, i in self.on(lan):
                ends.append((n, i))
                lans += [l for (m, j), l in self.lan.items() if m == n and
                         l not in lans and (self.kind[n] == "a2b" or {i, j} <=
                                            set(self.ports(n)))]
        return ends

    def mates(self, name, itf, like, lan):
        """The machines of that lan in the network of that interface."""
        mine = self.own(name, like, itf)
        return [n for n, i in self.joined(lan) if n != name and any(
            same_net(a, b, min(m, k)) for _, a, m in mine
            for _, b, k in self.own(n, like, i))]

    def home(self, name, itf, like):
        """The lan where its network is, the one with an end free first, ""
        when it is there."""
        def worth(lan):
            return len(self.mates(name, itf, like, lan))
        best = max(sorted(set(self.lan.values())), default="",
                   key=lambda l: (worth(l), -len(self.on(l))))
        return best if best and worth(best) > worth(
            self.lan.get((name, itf))) else ""

    def kin(self, lan):
        """The lans called as that one but for its number: a word misspelled
        has none."""
        def stem(word):
            return word.rstrip("0123456789")
        return len({l for l in self.lan.values() if stem(l) == stem(lan)})

    def routes(self, name):
        """True for a router."""
        return self.said.get(name, {}).get("forward", "")[:1] == "1"

    def senders(self, name, itf, ip):
        """The others of that lan that send by that address."""
        return sorted({n for n, _ in self.lan_with(name, itf) if n != name and
                       re.search(r" via %s(\s|$)" % re.escape(ip), self.said.get(
                           n, {}).get("routes", ""), re.M)})

    def wished(self, name, itf, ip, mask):
        """The address of nobody in that network by which the others of the
        lan send, else a free one."""
        said = " ".join(self.said.get(n, {}).get("routes", "")
                        for n, _ in self.lan_with(name, itf) if n != name)
        net = net_of(ip, mask)
        asked = [a for a in re.findall(r" via (\S+)", said)
                 if a not in self.owner and (":" in a) == (":" in ip) and
                 ipaddress.ip_address(a) in net]
        return (asked + [str(h) for h, _ in zip(net.hosts(), range(1000))
                         if str(h) not in self.owner] + [""])[0]

    def first(self, name):
        """The line that gives an address to a machine with none, of the
        network of its lan."""
        fed = self.fed(name)
        itf = fed or min([i for n, i in self.lan if n == name] or ["eth0"])
        some = [(n, a, m) for n, i in self.lan_with(name, itf)
                for _, a, m in self.own(n, ".", i)]
        words = ["ip=dhcp"] if fed else ["ip=%s/%s" % (self.wished(
            name, itf, *some[0][1:]), some[0][2])] if some else [
                "ip=10.0.0.1/24"]
        return LAB.line("cnf", name, itf, *words, *[
            "gw=" + a for n, a, _ in some if self.routes(n) and not fed][:1])

    def fed(self, name):
        """Its interface on the lan of a nat, that gives it an address."""
        return next((i for n, i in list(self.lan) if n == name and any(
            self.kind.get(m) == "nat" for m, _ in self.lan_with(n, i))), "")

    def next_to(self, name, ip):
        """(the address of the first machine on the way to the one that has ip,
        or to a nat for an address of nobody; the network of ip)"""
        there = self.owner.get(ip)
        for n, _, mask in there or self.owner[NAT]:
            for m, lan in self.around(name).get(n, ()):
                via = [a for i, a, _ in self.own(m, ip)
                       if self.lan.get((m, i)) == lan]
                if via and via[0] != ip:
                    return via[0], str(ipaddress.ip_interface(
                        "%s/%d" % (ip, mask)).network) if there else "default"
                if via:
                    break
        return "", ""

    def broken(self, name, itf):
        """What is wrong of that end of a cable: the words, the line."""
        flags = re.search(r"^\d+: %s[@:][^<]*<([^>]*)>" % re.escape(itf),
                          self.said.get(name, {}).get("link", ""), re.M)
        if ["cnf", name, itf, "link=down"] in self.words:
            return "the cable of its %s is cut" % itf, LAB.line(
                "cnf", name, itf, "link=up")
        flags = flags[1].split(",") if flags else ["UP"]
        if "UP" not in flags:
            return "its %s is down" % itf, LAB.line(
                "ssh", name, "ip link set %s up" % itf)
        if itf[:3] == "eth" and not self.lan.get((name, itf)):
            return "its %s is on no lan" % itf, LAB.line(
                "plug", name, itf, self.home(name, itf, ".") or
                self.home(name, itf, ":") or "lan1")
        if itf[:3] == "eth" and "NOARP" in flags:
            return "its %s does no arp" % itf, LAB.line(
                "ssh", name, "ip link set %s arp on" % itf)
        return ()


def table_of(text):
    """What a command says in json, [] when it does not."""
    try:
        return json.loads(text or "[]")
    except ValueError:
        return []


def net_of(ip, mask):
    return ipaddress.ip_interface("%s/%s" % (ip, mask)).network


def same_net(ip, other, mask):
    return ipaddress.ip_address(ip) in net_of(other, mask)


# in each machine, asked before and after: a word, then what it says
LOOK = (("addr", "ip -o addr show"), ("link", "ip -o -d link show || ip -o "
                                              "link show"),
        # for ipv4, then for ipv6
        ("forward", "cat /proc/sys/net/ipv4/ip_forward "
                    "/proc/sys/net/ipv6/conf/all/forwarding"),
        ("mute", "cat /proc/sys/net/ipv4/icmp_echo_ignore_all "
                 "/proc/sys/net/ipv6/icmp/echo_ignore_all"),
        ("rules", "if command -v nft; then nft list ruleset; "
                  "else iptables-save -c; fi"),
        ("vlans", "bridge -j vlan show"), ("ports", "bridge -j link show"),
        ("frr", "pidof ospfd bgpd && command -v vtysh"),
        ("routes", "ip route show; ip -6 route show"))


def look(name, more=()):
    """{word: what the machine says}, {} when it does not answer."""
    _, out, _ = LAB.ask(name, "; ".join("echo '== %s'; { %s; } 2>&1" % one
                                        for one in LOOK + tuple(more)), 10)
    parts = re.split(r"^== (\w+)\n", out, flags=re.M)
    return dict(zip(parts[1::2], parts[2::2]))


# --- the captures ---

class Captures:
    """Interfaces captured on one connection, those that were not put back at
    the end."""

    def __init__(self, door, words, ends, filt):
        self.door, self.frames, self.lost, self.last = door, [], "", 0
        self.ends = [(n, i, CL.sniff_num(words, n, i)) for n, i in ends]
        armed = [k for k, e in enumerate(self.ends)
                 if not CL.sniffed_in(words, *e[:2])]
        no = self.each(armed, "snf_add", val=1)
        self.armed = [k for k in armed if k not in no]
        self.each([k for k in range(len(ends)) if k not in no], "pcap_open",
                  filter=filt, batch=1)
        door.no_timeout()
        threading.Thread(target=self.read, daemon=True).start()

    def each(self, which, ident, **more):
        """That request for each; the numbers of those refused."""
        for k in which:
            name, _, num = self.ends[k]
            self.door.send_json(dict(more, fctident=ident, tid=k + 1,
                                     name=name, num=num))
        left, no = set(which), set()
        while left:
            got = self.door.recv_json()
            if got is None:
                LAB.failed("no answer from the server")
            k = got.get("tid", 0) - 1
            if got.get("fctident") in ("status_ok", "status_ko") and k in left:
                left.discard(k)
                no |= {k} if got["fctident"] == "status_ko" else set()
            self.keep(got)
        return no

    def keep(self, got):
        if got.get("fctident") != "pcap_traffic" or not got.get("type"):
            return
        end = got.get("name"), got.get("num")
        k = next((k for k, x in enumerate(self.ends) if x[::2] == end), None)
        for _, sec, usec, _, _, data in CL.sniffed_packets(got):
            if len(self.frames) < FRAMES_MAX and k is not None:
                self.frames.append((sec * 1000000 + usec, k, data))
        self.last = time.monotonic()
        if len(self.frames) == FRAMES_MAX:
            self.lost = "%d frames, the most" % FRAMES_MAX

    def read(self):
        try:
            for got in iter(self.door.recv_json, None):
                self.keep(got)
                if got.get("fctident") == "status_ko":
                    self.lost = "a capture has been stopped meanwhile"
        except (OSError, ValueError):
            pass

    def close(self):
        # its reader holds the connection until it is cut
        LAB.cut(self.door.sock)
        self.door.close()
        if self.armed:
            with LAB.door() as self.door:
                self.each(self.armed, "snf_add", val=0)


# --- the road of a packet ---

def packets(caught):
    """Each packet of each frame caught, those inside another too."""
    out = []
    for t, k, data in sorted(caught.frames, key=lambda f: f[0]):
        try:
            for p in peel(data):
                if len(p.body) < {"arp": 2, 6: 20, 58: 24}.get(p.proto, 8):
                    break
                out.append(Seen(t, *caught.ends[k][:2], data[6:12].hex(":"),
                                data[:6].hex(":"), p))
        except (struct.error, IndexError, OSError, ValueError):
            pass
    return out


def road(world, seen, kind, start):
    """The hops of what was seen of one packet that start sends. What a switch
    sends to a machine that it is not for is left out."""
    def sure(one):
        """out, in, or "" by the mac of the interface."""
        mine = world.macs.get(one.name, {}).get(one.itf)
        return "out" if one.smac == mine else "in" if one.dmac == mine else ""

    hops, had, done, ways = [], {start}, set(), {}
    for one in sorted(seen, key=lambda s: (s.t, sure(s) != "out")):
        # the one sent again a second after takes the ways of the first
        p, way = one.p, sure(one) or ways.setdefault(
            (one.name, one.itf, one.p.ttl), "out" if one.name in had else "in")
        # sent again after a second, or turning in a loop
        key = one.name, one.itf, way, p.ttl, p.over, p.dst
        if key in done:
            continue
        done.add(key)
        had.add(one.name)
        text = "%s > %s ttl %d%s" % (p.src, p.dst, p.ttl, "".join(
            " in " + o for o in p.over[::-1]))
        if kind == "error":
            text = "%s, %s" % (ERRORS.get(tuple(p.body[:2]), "unreachable"),
                               text)
        elif p.proto == 50:
            text = "ciphered, " + text
        hop = Hop(one.t, one.name, one.itf, way, kind, text, p, one.smac,
                  one.dmac)
        # two captures of one cable, their clocks a us apart: out, then in
        last = hops[-1] if hops else hop
        early = (last.way, way) == ("in", "out") and last.name != one.name and \
            one.t < last.t + 20 and world.lan.get((last.name, last.itf)) == \
            world.lan.get((one.name, one.itf))
        hops.insert(len(hops) - early, hop._replace(t=last.t) if early else hop)
    out = {h.name for h in hops if h.way == "out"}
    return [h for h in hops if h.name in out or not world.guest(h.name) or
            int(h.dmac[:2], 16) & 1 or not world.macs.get(h.name) or
            h.dmac in world.macs[h.name].values()]


def veiled(world, hops, seen):
    """The hops, and between two gateways those of the esp that hides them."""
    out = []
    for h, after in zip(hops, hops[1:] + [None]):
        out.append(h)
        shut = [s for s in seen if s.p.proto == 50 and h.t <= s.t <= (
            after.t if after else h.t + 50000)]
        first = next((s for s in shut if h.way == "in" and s.name == h.name and
                      s.smac in world.macs.get(h.name, {}).values()), None)
        if first and not (after and after.name == h.name):
            out += road(world, [s for s in shut if s.p.body == first.p.body],
                        h.kind, h.name)
    return out


class Trip:
    """What is sent from start, and its three roads."""

    def __init__(self, world, caught, start, to, port, size, wait, whole=""):
        self.start, self.to, self.port, self.whole = start, to, port, whole
        self.bytes = size + (48 if ":" in to else 28)
        self.probe, sent = Probe(to, port, size), time.monotonic()
        self.code, out, err = LAB.ask(start, (
            "if command -v bash > /dev/null; then timeout %d bash -c 'exec 3<>"
            "/dev/tcp/%s/%d'; else nc -z -w %d %s %d; fi" % (
                (wait, to, port) * 2)) if port else
            "ping -n -c 1 %s -s %d -W %d %s" % (whole, size, wait, to), wait + 5)
        self.ok, self.said = self.code == 0, (out + err).strip()
        end = time.monotonic()
        while True:
            time.sleep(QUIET_S / 2)
            now = time.monotonic()
            if now < caught.last + QUIET_S and now < end + LATE_S:
                continue
            by = {"question": [], "answer": [], "error": []}
            self.seen = packets(caught)
            for one in self.seen:
                by.get(self.probe.kind(one.p), []).append(one)
            # it has waited all its time, or nothing has left
            if end - sent > wait * 0.9 and self.code or now > end + LATE_S or \
               not by["question"] and now > end + 3 * QUIET_S or start in [
                    one.name for one in by["answer"] + by["error"]]:
                break
        self.question = veiled(world, road(world, by["question"], "question",
                                           start), self.seen)
        self.answer = veiled(world, road(
            world, by["answer"], "answer", self.question[-1].name
            if self.question else start), self.seen)
        self.error = road(world, by["error"], "error", world.who(
            by["error"][0].smac) if by["error"] else "")

    def hops(self):
        return sorted(self.question + self.answer + self.error,
                      key=lambda h: h.t)


# --- where it ends, in a sentence ---

# what: "question", or "answer" when it had to go back
End = collections.namedtuple("End", "ok name itf text what hop")


def turning(hops):
    """The machines that the packet comes into again and again."""
    came = collections.Counter((h.name, h.itf) for h in hops if h.way == "in")
    return list(dict.fromkeys(n for (n, _), nb in came.items() if nb > 2))


def end_of(world, trip):
    q, a, start = trip.question, trip.answer, trip.start
    if not q:
        return End(trip.ok, start, "", "the question goes by no cable that is "
                   "captured" if trip.ok or [
                       i for n, i in world.lan if n == start and i[0] == "w"]
                   else "the question never left %s" % start, "question", None)
    last, far = q[-1], q[-1].name
    if trip.ok:
        ways = " ".join(dict.fromkeys(h.name for h in q
                                      if h.name not in (start, far)))
        return End(True, far, last.itf, "%s reaches %s, %s%s, in %.3f ms%s" % (
            start, far, last.p.dst, trip.port and " port %d" % trip.port or "",
            ((a or q)[-1].t - q[0].t) / 1000, ways and " by " + ways),
                   "question", last)
    for kind, hops in (("answer", a), ("question", q)):
        if turning(hops):
            return End(False, hops[-1].name, "", "the %s turns between %s, "
                       "until its ttl is 0" % (kind, " and ".join(
                           turning(hops))), "turns", hops[-1])
    if trip.probe.refused and a[-1].name == start:
        return End(False, a[0].name, a[0].itf, "the question reached %s, which "
                   "refused it" % a[0].name, "refused", a[0])
    if not a and last.way == "in" and world.has(far, last.p.dst):
        return End(False, far, last.itf, "the question reached %s, which sent "
                   "no answer" % far, "back", last)
    head, last = ("the question", last) if not a else (
        "the question reached %s, its answer" % far, a[-1])
    return End(False, last.name, last.itf, head + (
        " left %s%s and nothing took it" if last.way == "out" else
        " came back to %s%s, which does not take it" if last.name == start else
        " came into %s%s and never left it" if world.kind.get(last.name) not in
        ("nat", "c2c", "tap", "phy") else " went out of the net by %s%s, and "
        "nothing came back") % (last.name, last.itf and " by " + last.itf),
               "answer" if a else "question", last)


# --- why ---

# (what must be there, what it is, the line to type) of a machine where a
# packet stops, in this order; the words of what must be there are those that
# facts() gives when they are true; ! is for a word that is not there
CAUSES = (
    ("broken", "%(broken)s", "%(mend)s"),
    ("still", "it is no router: its ip_forward is 0",
     "ssh %(name)s sysctl -w net.ipv%(v)s"),
    ("vlan", "%(vlan)s", "ssh %(name)s bridge vlan show"),
    ("lost thrown", "its route %(thrown)s throws it away",
     "ssh %(name)s ip route del %(thrown)s"),
    ("lost !own", "it has no address", "%(first)s"),
    ("lost frr", "it has no route to %(to)s, which its routing has to give",
     "ssh %(name)s vtysh -c \"show ip route\""),
    ("lost alone via", "it has no gateway", "cnf %(name)s %(eth)s gw=%(via)s"),
    ("lost via", "it has no route to %(to)s",
     "ssh %(name)s ip route add %(net)s via %(via)s"),
    ("lost nobody", "it has no route to %(to)s, which no machine here has",
     "ssh %(name)s ip route"),
    ("lost", "it has no route to %(to)s", "ssh %(name)s ip route"),
    ("small", "its %(dev)s takes %(mtu)s bytes at most, and nobody tells the "
     "one who sends more: its icmp does not leave", "%(pass)s"),
    ("wall", "its firewall drops it, chain %(chain)s: %(wall)s", "%(pass)s"),
    ("mute", "it answers no ping: its icmp_echo_ignore_all is 1",
     "ssh %(name)s sysctl -w net.ipv%(mute)s"),
    ("asks !there nat", "it asks who has %(asks)s, the address of nobody",
     "cnf %(name)s %(eth)s ip=dhcp"),
)
# the same, not certain
LOOKS = (
    ("may", "its firewall drops what no rule accepts, chain %(chain)s",
     "%(pass)s"),
    ("may_rule", "its firewall may drop it, chain %(chain)s: %(may_rule)s",
     "%(pass)s"),
    ("dev", "nothing it says explains it", "ssh %(name)s \"ip route; ip neigh; "
     "ip rule\""),
)


class Why:
    """The causes that are certain, what is only worth a look, the lines."""

    def __init__(self, world, trip):
        self.world, self.trip = world, trip
        self.cause, self.look, self.tries = [], [], []

    def found(self, name, text, *lines, sure=True):
        one, some = (name, CL.clean(text)), self.cause if sure else self.look
        if one not in some:
            some.append(one)
            self.tries += [l for l in lines if l and l not in self.tries]
        return sure

    def explain(self, end):
        """True when a cause is certain."""
        world, name, hop = self.world, end.name, end.hop
        if end.what == "refused":
            return self.closed(name)
        if end.what == "turns":
            return any(self.led(n, hop.p.dst) for n in turning(
                self.trip.answer) or turning(self.trip.question))
        # the two ends, where most of the mistakes are
        if not self.trip.whole and any(
                self.place(*e, self.trip.to) for e in [
                    o[:2] for o in world.owner.get(self.trip.to, ())] +
                [(self.trip.start, i) for i, _, _ in world.own(
                    self.trip.start, self.trip.to)][:1]):
            return True
        if hop and hop.way == "out":
            return self.untaken(name, end.itf, hop)
        if not world.guest(name):
            return self.item(name, end)
        if " lo " not in world.said[name].get("addr", ""):
            return self.found(name, "what is in it is not known, it does not "
                              "answer or has no ip", LAB.line("why", name),
                              sure=False)
        facts = self.facts(end)
        # a big packet: its size is the question, no other cause
        if self.trip.whole and not facts["small"]:
            return False
        if facts["lost"] and facts["own"] and self.near(name, facts["to"]):
            return True
        if hop and hop.way == "in" and not world.has(name, facts["to"]) and (
                self.place(name, hop.itf, facts["to"]) or
                (facts["still"] or facts["lost"]) and self.astray(name, hop)):
            return True
        for sure, table in ((True, CAUSES), (False, LOOKS)):
            for words, text, line in table:
                if all(bool(facts.get(w.strip("!"))) != (w[0] == "!")
                       for w in words.split()):
                    line = line % facts
                    self.found(name, text % facts, line if line[:7] in
                               ("", "cloonix") else LAB.line(line), sure=sure)
                    if words == "small" and facts["wall"]:
                        continue
                    if words == "lost frr":
                        routing(self)
                    return sure
            if not sure or self.trip.whole:
                break
            if facts["asks"] and (self.beside(name, facts["by"], facts["asks"],
                                              facts["to"]) or
                                  self.arp_stops(facts, name)):
                return True
            if self.look:
                return False
            if facts["there"]:
                return self.found(facts["there"], "it does not answer %s, that "
                                  "asks who has %s" % (name, facts["asks"]),
                                  LAB.line("ssh", facts["there"], "ip -br "
                                           "addr"), sure=False)
        if self.trip.error:
            h = self.trip.error[0]
            self.found(world.who(h.smac) or h.name, "it says to %s: %s" % (
                h.p.dst, h.text.split(", ")[0]), sure=False)
        return False

    def item(self, name, end):
        """An a2b, a nat, a sat ... is the last to have it."""
        world, to = self.world, end.hop.p.dst
        last = world.who(end.hop.smac)
        if to in world.owner and world.kind[name] != "a2b" and last and (
                self.near(last, to) or self.led(last, to)):
            return True
        if self.half(name):
            return True
        sets = " ".join(" ".join(w[2:]) for w in world.words if w[:2] ==
                        ["cnf", name] and "=" in w[-1])
        return self.found(name, "it has " + sets if sets else "it is the last "
                          "to have it", LAB.line("cnf", name, "loss=0")
                          if "loss=" in sets else "",
                          sure="loss=10000" in sets)

    def half(self, name):
        """An a2b with one side on no lan."""
        world = self.world
        for side in "AB" if world.kind[name] == "a2b" else "":
            if (name, side) not in world.lan:
                return self.found(name, "its %s is on no lan" % side, LAB.line(
                    "plug", name, side, min(world.lan.values(), key=lambda l:
                                            len(world.on(l)))))
        return False

    def place(self, name, itf, like, first=True):
        """That interface broken, on the lan of another network, or with an
        address of another network than its lan."""
        world = self.world
        if world.broken(name, itf):
            return self.found(name, *world.broken(name, itf))
        for _, ip, _ in world.own(name, like, itf):
            if [n for n, i, _ in world.owner[ip] if n != name and (n, i) in
                    world.lan_with(name, itf)]:
                return self.double(ip, name)
        on, home = world.lan.get((name, itf)), world.home(name, itf, like)
        if not on or world.mates(name, itf, like, on):
            return False
        if any(self.half(n) for n, _ in world.joined(on) + world.joined(home)):
            return True
        ip, mask = next((o[1:] for o in world.own(name, like, itf)), ("", 0))
        # the one alone on its lan is the one to move
        far = world.joined(home)
        if first and len(far) == 1 and (world.joined(on)[1:] or
                                        world.kin(on) > world.kin(home)):
            return self.place(*far[0], like, False)
        if home:
            # those of a router, before the machine alone that is beside it
            for n, i in world.joined(on) if first else ():
                if n != name and world.routes(n) and len([1 for m, j in [
                        *world.lan] if m == n and world.home(m, j, like)]) > 1:
                    return self.place(n, i, like, False)
            other = [(n, i) for n, i in world.on(home) if n == name and
                     i != itf and world.home(n, i, like)]
            return self.found(name, "its %s is on %s, and its network, %s, on "
                              "%s" % (itf, on, net_of(ip, mask), home),
                              LAB.line("plug", name, itf, home), *[
                                  LAB.line("plug", *e, world.home(*e, like))
                                  for e in other])
        near = [(n, i, o) for n, i in world.joined(on) if n != name
                for o in world.own(n, like, i)]
        if not ip or not near:
            return False
        n, i, (_, right, wide) = near[0]
        # of two alone, the router is right
        if len(near) == 1 and world.routes(name) and not world.routes(n):
            return self.place(n, i, like)
        net = net_of(right, wide)
        size = net.max_prefixlen - net.prefixlen
        same = str(net[int(ipaddress.ip_address(ip)) % (1 << size)])
        if same in world.owner or same == str(net[0]):
            same = world.wished(name, itf, right, wide)
        gw = next((o[1] for n, _, o in near if world.routes(n)), "")
        return self.found(name, "its address %s/%s is not of the network of "
                          "its lan, %s" % (ip, mask, net), LAB.line(
                              "cnf", name, itf, "ip=%s/%s" % (same, wide),
                              *["gw=" + gw] * bool(gw and not world.routes(
                                  name))))

    def near(self, name, to):
        """The one asked is on a lan of that machine, which does not see it:
        no address on it, or a mask too small."""
        world = self.world
        for n, i, mask in world.owner.get(to, ()):
            for m, itf in world.lan_with(n, i):
                if m != name or n == name or itf in world.ports(name):
                    continue
                has = world.own(name, to, itf)
                if not has:
                    return self.bare(name, itf, to, mask)
                if not any(same_net(to, a, k) for _, a, k in has) and \
                   same_net(has[0][1], to, mask):
                    return self.found(
                        name, "its mask is wrong: %s/%s leaves out %s, which "
                        "is on its lan" % (*has[0][1:], to), LAB.line(
                            "cnf", name, itf, "ip=%s/%s" % (has[0][1], mask)))
        # the next machine on the way there
        for _, lan in world.around(name).get(next(
                (o[0] for o in world.owner.get(to, ())), ""), ())[:1]:
            itf = next((i for m, i in world.on(lan) if m == name), "")
            some = [o for n, i in world.joined(lan) if n != name
                    for o in world.own(n, to, i)]
            if itf[:3] != "eth" or not some or itf in world.ports(name):
                continue
            return self.place(name, itf, to) if world.own(
                name, to, itf) else self.bare(name, itf, *some[0][1:])
        return False

    def bare(self, name, itf, beside, mask):
        """An interface with no address: the one that the others of its lan
        send to, else a free one."""
        return self.found(name, "its %s has no address" % itf, LAB.line(
            "cnf", name, itf, "ip=%s/%s" % (self.world.wished(
                name, itf, beside, mask), mask)))

    def untaken(self, name, itf, hop):
        """It left, and nothing took it."""
        world = self.world
        to, ends = world.who(hop.dmac), world.lan_with(name, itf)
        has = self.next_by(name, hop.p.dst)[0]
        if self.trip.whole:
            return False
        if has and self.beside(name, itf, has, hop.p.dst) or self.near(
                name, hop.p.dst):
            return True
        for one in ends:
            if world.broken(*one):
                return self.found(one[0], *world.broken(*one))
        if not ends[1:]:
            return self.found(name, "nothing else is on its lan")
        known = [n for n, _ in ends if world.macs.get(n) or
                 world.kind.get(n) == "a2b"]
        return self.found(name, "%s does not get it" % to if to else
                          "it sends to %s, an old mac of its arp table" %
                          hop.dmac, self.forget(name, itf, has),
                          sure=not to and len(known) == len(ends))

    def forget(self, name, itf, ip):
        """The line that takes a mac out of an arp table, a permanent too."""
        return LAB.line("ssh", name, "ip neigh del %s dev %s" % (ip, itf) if ip
                        else "ip neigh flush all")

    def next_by(self, name, to):
        """(the next machine by the route of name for to, that route)"""
        said = self.world.said.get(name, {}).get("routes", "")
        way = way_to(said, to)
        via = re.search(r" via (\S+)", way)
        return via[1] if via else to if " dev " in way else "", \
            (way.split() + [""])[0]

    def led(self, name, to):
        """The route of name for to, when it is not the way to it."""
        world = self.world
        has, route = self.next_by(name, to)
        via, net = world.next_to(name, to)
        if not (has and via) or has == via:
            return False
        who = next((n for n, _, _ in world.owner.get(has, ())), "")
        if route == "default" and not world.routes(name):
            return self.found(name, "its gateway is %s, %s, and the way is by "
                              "%s" % (has, who and who + ", no router" or
                                      "the address of nobody", via),
                              LAB.line("cnf", name, self.itf_to(name, via),
                                       "gw=" + via))
        return self.found(name, ("it has no route to %s but its default, by "
                                 "%s, and the way is by %s" if route ==
                                 "default" else "it sends what is for %s to %s"
                                 ", and the way is by %s") % (to, has, via),
                          LAB.line(
                              "ssh", name, "ip route replace %s via %s" % (
                                  net if route == "default" else route, via)))

    def itf_to(self, name, ip):
        return next((i for i, a, m in self.world.own(name, ip)
                     if same_net(ip, a, m)), "eth0")

    def astray(self, name, hop):
        """It came to a machine from where no way goes on: the one that sent
        it there."""
        world, to = self.world, hop.p.dst
        last = world.who(hop.smac)
        on = world.lan.get((name, hop.itf))
        ends = [o[0] for o in world.owner.get(to, world.owner[NAT])]
        if not world.guest(last) or world.said[last].get("frr", "")[:1] \
           .isdigit() or set(ends) & set(world.around(name, on)):
            return False
        has = self.next_by(last, to)[0]
        if not world.has(name, has):
            if not has or self.led(last, to):
                return bool(has)
            # told by a router that had a wrong route, for ten minutes
            if "redirected" in look(last, [(
                    "route", "ip route get " + to)]).get("route", ""):
                return self.found(last, "a redirect has told it to send to %s "
                                  "by %s, and it keeps it" % (to, name),
                                  LAB.line("ssh", last, "ip route flush cache"))
            return self.found(
                last, "it takes %s for %s, by its arp table" % (name, has),
                self.forget(last, self.itf_to(last, has), has))
        return self.double(has, name) or self.led(last, to)

    def double(self, ip, wrong, sure=True):
        """An address of two machines, wrong the one to change."""
        world = self.world
        all_of = world.owner.get(ip, ())
        names = sorted({n for n, _, _ in all_of})
        if len(names) < 2:
            return False
        # the others send to an address of nobody: that of the wrong one
        for n, i, m in all_of:
            if world.senders(n, i, world.wished(n, i, ip, m)):
                wrong = n
        _, itf, mask = next(o for o in all_of if o[0] == wrong)
        return self.found(wrong, "%s is the address of %s" % (
            ip, " and of ".join(names)), LAB.line(
                "ssh", wrong, "ip addr del %s/%s dev %s" % (ip, mask, itf))
                if len(world.own(wrong, ip, itf)) > 1 else LAB.line(
                    "cnf", wrong, itf, "ip=%s/%s" % (world.wished(
                        wrong, itf, ip, mask), mask)),
                          LAB.line("ssh", self.trip.start, "ip neigh flush "
                                   "all"), sure=sure)

    def beside(self, name, itf, ip, to):
        """The next machine, ip, that nothing brings by itf: who is at
        fault."""
        world = self.world
        lan, has = world.lan_with(name, itf), world.owner.get(ip, ())
        if not has:
            # the router of that lan, with no address on it
            for n, i in lan:
                if world.routes(n) and n != name and ip != to and not \
                   world.own(n, ip, i) and i not in world.ports(n):
                    return self.bare(n, i, ip, next((
                        m for _, _, m in world.own(name, ip, itf)), 24))
                has = world.own(n, ip, i)
                sent = world.senders(n, i, ip)
                if has and world.routes(n) and sent[1:]:
                    return self.found(n, "its %s is %s/%s, and %s send by %s, "
                                      "the address of nobody" % (
                                          i, *has[0][1:], " ".join(sent), ip),
                                      LAB.line("cnf", n, i, "ip=%s/%s" % (
                                          ip, has[0][2])))
            return self.led(name, to) or self.found(
                name, "it asks who has %s, the address of nobody" % ip)
        far, eth, good = next((o for o in has if o[:2] in lan), has[0])
        if world.broken(far, eth):
            return self.found(far, *world.broken(far, eth))
        if (far, eth) in lan:
            return False
        own, mask = next((o[1:] for o in world.own(name, ip, itf)), (ip, good))
        if same_net(own, ip, good) or not same_net(ip, own, mask):
            return self.place(far, eth, ip) or self.place(name, itf, ip)
        return self.found(name, "it asks %s on its lan, as its mask is /%s: "
                          "%s, which has it, is on another" % (ip, mask, far),
                          LAB.line("cnf", name, itf, "ip=%s/%s" % (own, good),
                                   *["gw=" + a for m, i in lan if m != name
                                     and world.routes(m) for _, a, _ in
                                     world.own(m, ip, i)][:1]))

    def facts(self, end):
        """What is known of the machine where it ends, for the tables."""
        world, trip, name, hop = self.world, self.trip, end.name, end.hop
        back, was = end.what == "back", world.said[end.name]
        to = trip.to if not hop else hop.p.src if back else hop.p.dst
        ports, itf = world.ports(name), end.itf
        # it sends, it is the one meant, or it only carries
        home = back or bool(hop) and world.has(name, to)
        mine = not hop or home
        carries = itf in ports and hop and hop.dmac != world.macs[name].get(
            ports[itf].get("master"))
        now = look(name, [("route", "ip route get %s%s" % (
            to, "" if mine or itf in ports or hop.p.over else
            " from %s iif %s" % (hop.p.src, itf)))])
        route, routes = now.get("route", ""), now.get("routes", "")
        # the small ip of an image of docker has no get
        if "small ip" in route:
            route = way_to(routes, to)
        dev = (re.findall(r" dev (\S+)", route) + [""])[0]
        lost = not dev and not carries
        thrown = re.match(r"(?:blackhole|unreachable|prohibit) (?!default)\S+",
                          way_to(routes, to)) if lost else None
        own = world.own(name, to)
        eth, ip, mask = next((o for o in own if o[0] == dev), (own + [("",) * 3])
                             [0])
        via, net = world.next_to(name, to)
        six, port = ":" in to, trip.port
        f = collections.defaultdict(
            str, name=name, to=to, dev=dev, own=ip, mask=mask, eth=eth,
            thrown=thrown and thrown[0], nobody=to not in world.owner,
            lost=lost, via=via, net=net, first=own or world.first(name),
            alone=mine and
            len({o[0] for o in own}) == 1, frr=was.get("frr", "")[:1].isdigit())
        for one in [dev] if dev else [
                i for i in world.macs[name] if lost and (not own or i in [
                    o[0] for o in own])]:
            f["broken"], f["mend"] = world.broken(name, one) or ("", "")
            if f["broken"]:
                break
        f["still"] = not mine and not carries and now.get(
            "forward", "").split()[six:six + 1] == ["0"]
        f["v"] = "6.conf.all.forwarding=1" if six else "4.ip_forward=1"
        if back and not port and now.get("mute", "").split()[six:six + 1] == [
                "1"]:
            f["mute"] = "6.icmp.echo_ignore_all=0" if six else \
                "4.icmp_echo_ignore_all=0"
        f["vlan"] = carries and switch(world, name, itf, hop.p)
        if trip.whole and dev:
            f["mtu"] = mtu_of(now, dev)
            f["small"] = trip.bytes > f["mtu"]
        self.walls(f, was, now, "output" if not hop or f["small"] else
                   "input output" if back else "input" if home else "forward",
                   hop.p if hop else None, end.what == "answer")
        self.asked(f, hop.t if hop else 0)
        return f

    def walls(self, f, was, now, hooks, p, answer):
        """The rule that has dropped it, its counter says it, else the one
        that may have; the line that lets it by."""
        port, six = self.trip.port, ":" in self.trip.to
        old = {w[:4]: w[4] for w in walls_of(was)}
        said = [w for w in walls_of(now) if w[2] in (*hooks.split(), "") and
                may_be(w[3], p, port, bool(f["small"]))]
        sure = [w for w in said if w[4] > old.get(w[:4], w[4])]
        # its own kernel tells the one that sends; an icmp of refusal, to a ping
        # or to a tcp, comes from a firewall alone
        if not sure and ("not permitted" in self.trip.said or any(
                h.name == f["name"] and h.way == "out" and tuple(
                    h.p.body[:2]) in REFUSALS for h in self.trip.error)):
            sure = [w for w in said if "reject" in w[3].lower()] or said[:1]
        for table, chain, hook, rule, _ in (sure or said)[:1]:
            f["chain"] = chain
            f["wall" if sure else "may_rule" if rule else "may"] = rule or \
                "its policy"
            back = (answer or hook == "output") and bool(p)
            what = ("tcp %s %d" % ("sport" if back else "dport", port),
                    "-p tcp --%s %d" % ("sport" if back else "dport", port)) \
                if port and not f["small"] else [
                    a + ("destination-unreachable" if f["small"] else
                         "echo-reply" if back else "echo-request")
                    for a in (("icmpv6 type ", "-p icmpv6 --icmpv6-type ")
                              if six else ("icmp type ",
                                           "-p icmp --icmp-type "))]
            if f["small"] and six:
                what = [w.replace("destination-unreachable", "packet-too-big")
                        for w in what]
            f["pass"] = LAB.line("ssh", f["name"], (
                "nft insert rule %s %s %s accept" % (table, chain, what[0]))
                if " " in table else "ip%stables -I %s %s -j ACCEPT" % (
                    "6" * six, chain, what[1]))

    def asked(self, f, since):
        """A next machine asked by arp, and nobody says to be it. For the ping
        alone: a machine asks for its own ends too, in ipv6."""
        world, name, six = self.world, f["name"], ":" in f["to"]
        mine = world.macs[name].values()
        told = {who_has(s.p)[1] for s in self.trip.seen if s.name == name and
                s.smac not in mine and who_has(s.p)[0] == "says"}
        one = next((s for s in self.trip.seen if s.t >= since and s.name == name
                    and s.smac in mine and who_has(s.p)[0] == "asks" and
                    who_has(s.p)[1] not in told and s.p.src != "::" and
                    (":" in s.p.dst) == six), None)
        if one:
            asks = who_has(one.p)[1]
            f.update(asks=asks, by=one.itf, there=next(
                (o[0] for o in world.owner.get(asks, ())), ""), nat=[
                    m for m, _ in world.lan_with(name, one.itf)
                    if world.kind.get(m) == "nat"])

    def arp_stops(self, f, name):
        """The arp of that machine followed, as the ping is."""
        world, seen = self.world, self.trip.seen
        far, asks = f["there"], f["asks"]
        for n, i in world.lan_with(name, f["eth"]):
            if n in (name, far) and world.broken(n, i):
                return self.found(n, *world.broken(n, i))
        way = [name] + [n for n, _ in world.around(name)[far]]
        # asked again each second: the first time alone
        sent = [s for s in seen if who_has(s.p) == ("asks", asks)]
        first = next((s.t for s in sent if s.name == name), 0)
        hops = [h for h in road(world, [s for s in sent if first <= s.t <
                                        first + 500000], "question", name)
                if h.name in way]
        back = road(world, [s for s in seen if who_has(s.p) == ("says", asks)],
                    "answer", far)
        last = back[-1] if back else max(hops, default=None, key=lambda h: (
            way.index(h.name), h.t))
        if not last or last.way == "out" or last.name == far:
            return False
        why = world.guest(last.name) and switch(world, last.name, last.itf,
                                                last.p)
        if why:
            return self.found(last.name, "%s, where the arp of %s stops" % (
                why, name), LAB.line("ssh", last.name, "bridge vlan show"))
        self.found(last.name, "the arp of %s comes into it%s and does not "
                   "leave it" % (name, last.itf and " by " + last.itf),
                   LAB.line("ssh", last.name, "ip -d link"), sure=False)
        return None

    def closed(self, name):
        """Its port is refused: nobody listens, or not there."""
        port = self.trip.port
        _, out, _ = LAB.ask(name, "ss -ltn || netstat -ltn")
        all_of = re.findall(r"\s(\S+):(\d+)\s+\S+:\*", out)
        here = [a for a, p in all_of if p == str(port)]
        if here and here[0].strip("[]") in ("0.0.0.0", "*", "::"):
            return self.found(name, "its port %d is served, its firewall "
                              "refuses it" % port, LAB.line(
                                  "ssh", name, "nft list ruleset"))
        others = " ".join(sorted({p for _, p in all_of}, key=int)[:8])
        return self.found(name, "its port %d is served on %s only" % (
            port, here[0]) if here else "nothing listens on its port %d%s" % (
                port, others and ", its ports are " + others),
                          LAB.line("ssh", name, "ss -ltnp"),
                          sure=not here or here[0][:3] in ("127", "[::"))


def way_to(routes, to):
    """The line of ip route show for an address, "" for none."""
    fit = []
    for one in routes.splitlines():
        try:
            net = ipaddress.ip_network(re.sub(
                "^(blackhole|unreachable|prohibit) ", "", one).split()[0]
                .replace("default", "::/0" if ":" in one else "0.0.0.0/0"))
            fit += [(net.prefixlen, one)] * (ipaddress.ip_address(to) in net)
        except (IndexError, ValueError):
            pass
    return max(fit, default=(0, ""), key=lambda f: f[0])[1]


def mtu_of(said, itf):
    m = re.search(r"^\d+: %s[@:].* mtu (\d+)" % re.escape(itf),
                  said.get("link", ""), re.M)
    return int(m[1]) if m else 0


def walls_of(said):
    """[(table, chain, its hook, the rule without its numbers, packets)] of
    what drops, for nft and for iptables; the rule of a policy is ""."""
    out, table, hooks, chain, hook = [], "", {}, "", ""
    for one in said.get("rules", "").splitlines():
        one = one.strip()
        m = re.match(r"table (.+) \{|chain (\S+) \{|\*(\S+)$|:(\S+) (\S+)|"
                     r"(?:\[\d+:\d+\] )?-A (\S+) ", one)
        if m and (m[1] or m[3]):
            table, hooks = m[1] or m[3], {}
        elif m:
            chain = m[2] or m[4] or m[6]
            hook = "" if m[2] else hooks.get(chain, "")
        if m and m[4] and m[5] != "-":
            hook = hooks[chain] = chain.lower()
        kind = re.match(r"type filter hook (\w+) ", one)
        hook = kind[1] if kind else hook
        nb = re.search(r"packets (\d+)|\[(\d+):\d+\]", one)
        nb = int(nb[1] or nb[2]) if nb else 0
        if re.search("policy drop", one) or m and m[5] == "DROP":
            out.append((table, chain, hook, "", nb))
        elif not kind and re.search(r"\b(drop|reject)\b", one, re.I):
            out.append((table, chain, hook, re.sub(
                r"packets \d+ bytes \d+ |\[\d+:\d+\] ?", "", one), nb))
    return out


def may_be(rule, p, port, small):
    """False when a rule that drops speaks of another packet."""
    for word, net in re.findall(r"(saddr|daddr|-s|-d) ([\da-f.:]+(?:/\d+)?)",
                                rule) if p else ():
        ip = p.src if word in ("saddr", "-s") else p.dst
        if (":" in ip) == (":" in net) and ipaddress.ip_address(
                ip) not in ipaddress.ip_network(net, False):
            return False
    one = re.search(r"(?:dport|sport) (\d+)$|(?:dport|sport) (\d+) ", rule)
    if one and int(one[1] or one[2]) != port:
        return False
    return not re.search(r"\budp\b|\bicmp" if port and not small else
                         r"\b(udp|tcp)\b", rule)


def switch(world, name, itf, p):
    """What a bridge does not let by, "" when nothing says it."""
    said, port = world.said[name], world.ports(name).get(itf, {})
    if port.get("state", "forwarding") != "forwarding":
        return "its port %s is %s by the spanning tree" % (itf, port["state"])
    # no bridge command in it: its vlans are not known
    if "vlan_filtering 1" not in said.get("link", "") or said.get(
            "vlans", "[")[:1] != "[":
        return ""
    has = [(v["vlan"], v.get("vlanEnd", v["vlan"]), v.get("flags", ()))
           for one in table_of(said.get("vlans")) if one.get("ifname") == itf
           for v in one.get("vlans", ())]
    tag = next((int(o[5:]) for o in p.over[::-1] if o[:5] == "vlan "), next(
        (a for a, _, flags in has if "PVID" in flags), 0))
    return "" if [a for a, b, _ in has if a <= tag <= b] else \
        "its port %s takes the vlans %s, not %s" % (
            itf, " ".join(str(a) for a, _, _ in has) or "of nobody",
            tag or "a frame without one")


# what two routers of a cable have to say the same
OSPF = (("area", "area"), ("timerMsecs", "hello-interval, in ms"),
        ("timerDeadSecs", "dead-interval"), ("networkType", "network type"),
        ("ipAddressPrefixlen", "mask"), ("mtuBytes", "mtu"))


def routing(why):
    """The routers of a cable that are no neighbours."""
    world = why.world
    names = [n for n, s in world.said.items() if s.get("frr", "")[:1].isdigit()]
    said = REACH.in_parallel(names, lambda n: [table_of(t) or {} for t in LAB.ask(
        n, "for i in 'ip ospf interface' 'bgp summary'; do vtysh -c \"show $i "
        "json\"; echo ==; done 2> /dev/null", 10)[1].split("==\n")] + [{}] * 2)
    ospf = dict(((n, i), one) for n in names for i, one in
                (said[n][0].get("interfaces") or {}).items())
    bgp = dict((n, said[n][1].get("ipv4Unicast") or {}) for n in names)
    for (n, i), a in ospf.items():
        for m, j in world.lan_with(n, i):
            b = ospf.get((m, j))
            odd = ["%s %s for %s, %s for %s" % (word, a.get(k), n, b.get(k), m)
                   for k, word in OSPF if a.get(k) != b.get(k)] \
                if b and n < m and not a.get("nbrAdjacentCount") else ()
            if odd:
                why.found(m, "%s and it are no neighbours of OSPF: %s" % (
                    n, ", ".join(odd)), LAB.line("ssh", m, 'vtysh -c "show ip '
                                                 'ospf interface %s"' % j))
    for n, ip, peer in [(n, ip, peer) for n in names for ip, peer in (
            bgp[n].get("peers") or {}).items() if peer["state"] !=
                        "Established"]:
        m = next((o[0] for o in world.owner.get(ip, ())), "")
        own, other = bgp[n].get("as"), bgp.get(m, {}).get("as")
        if other and other != peer.get("remoteAs"):
            why.found(n, "it expects the AS %s at %s, and %s is the AS %s" % (
                peer.get("remoteAs"), ip, m, other), LAB.line(
                    "ssh", n, 'vtysh -c "configure terminal" -c "router bgp %s"'
                    ' -c "neighbor %s remote-as %s"' % (own, ip, other)))


def twice(why, end, wanted, to):
    """An address that two machines have, the first one or two of a lan."""
    world, start = why.world, why.trip.start
    names = sorted({n for n, _, _ in world.owner.get(to, ())})
    lans = [{n for n, _ in world.lan_with(m, i)}
            for m, i, _ in world.owner.get(to, ())]
    itself = wanted not in ("", start) and start in names
    if len(names) < 2 or not (itself or any(set(names) <= l for l in lans)):
        return end
    why.double(to, start if itself else end.name if end.name in names and
               end.name != wanted else next(n for n in names if n != wanted),
               bool(wanted) or not end.ok)
    return end if not wanted or end.name == wanted or not end.ok else \
        end._replace(ok=False, text=end.text + ", and %s was wanted" % wanted)


def big(world, caught, trip, waits):
    """The trips of a packet as big as the interfaces take, not to be cut, one
    each way, that are lost with nobody told."""
    q = trip.question
    if not q or not world.guest(q[-1].name) or q[0].p.src != q[-1].p.src or \
       q[0].name != trip.start:
        return []

    def one(way):
        name, itf, to = way
        # another size each way, they go together
        size = min(mtu_of(world.said[name], itf), 9000) - (
            48 if ":" in to else 28) - (name == trip.start)
        return size > 100 and Trip(world, caught, name, to, 0, size, waits,
                                   "-M do")

    return [t for t in REACH.in_parallel((
        (trip.start, q[0].itf, trip.to), (q[-1].name, q[-1].itf, q[-1].p.src)),
                                         one).values()
            if t and t.code == 1 and t.question and not t.error and
            not re.search("rag needed|too long|too big|DUP", t.said)]


# --- the line ---

def rows_of(hops):
    """A line a machine crossed: when, by where in, by where out, what."""
    rows = []
    for h in hops:
        if h.way == "in":
            rows.append([h.t, h.name, h.itf or "-", "", h.text])
        elif rows and rows[-1][1] == h.name and not rows[-1][3]:
            rows[-1][3:] = [h.itf or "-", h.text]
        else:
            rows.append([h.t, h.name, "", h.itf or "-", h.text])
    return rows


def show(trips, end, why, as_lines):
    notes = [(w, "%s %s" if as_lines else "%s: %s", x) for w, some in (
        ("cause", why.cause), ("look", why.look)) for x in some]
    if as_lines:
        hops = [h for trip in trips for h in trip.hops()]
        for h in hops:
            print("hop %.3f %s %s %s %s %s" % ((
                (h.t - hops[0].t) / 1000, h.name, h.itf or "-") + h[3:6]))
        print("end %s %s %s %s" % ("reached" if end.ok else "lost", end.name,
                                   end.itf or "-", end.text))
    for trip in () if as_lines else trips:
        hops = trip.hops()
        wide = max([len(h.name) for h in hops] + [1])
        for some in (trip.question, trip.answer, trip.error):
            if some:
                print("the %s%s" % (some[0].kind, ", in a packet of %d bytes"
                                    % trip.bytes if trip.whole else ""))
            rows, most = rows_of(some), 10 if turning(some) else None
            for t, name, *more in rows[:most]:
                print("%9.3f ms  %-*s  %5s -> %-5s  %s" % (
                    (t - hops[0].t) / 1000, wide, name, *more))
            if rows[:most] != rows:
                print("      ...     %d times more" % len(rows[most:]))
    if not as_lines:
        print("\n%-6s%s" % ("ok" if end.ok else "STOP", end.text))
    pad = "%s " if as_lines else "%-6s"
    for word, text, one in notes:
        print(pad % word + text % one)
    for one in why.tries[:3]:
        print(pad % "try" + one)


def hear(world, names):
    for n, said in REACH.in_parallel(names, look).items():
        world.hear(n, said)


def followed(world, words, start, to, wanted, port, waits, as_lines):
    ends = [e for n in world.around(start) for e in world.lan if e[0] == n and
            not e[1].startswith("wlan")]
    if len(ends) > ALL_MAX:
        sys.stderr.write("WARNING %d interfaces, the %d nearest of %s taken\n"
                         % (len(ends), ALL_MAX, start))
    with LAB.door() as door:
        caught = Captures(door, words, ends[:ALL_MAX],
                          FILTER % ("or tcp port %d " % port if port else ""))
        try:
            trip = Trip(world, caught, start, to, port, 57 + int(
                time.time() * 1000) % 32, waits)
            if trip.code == 127:
                LAB.failed("%s has nothing to send it with" % start, trip.said)
            trips, why = [trip], Why(world, trip)
            end = end_of(world, trip)
            if not end.ok:
                hear(world, [n for n in world.kind if world.guest(n) and
                             n not in world.said][:ALL_MAX])
            end = twice(why, end, wanted, to)
            if not end.ok and not why.cause:
                why.explain(end)
            for lost in big(world, caught, trip, waits) if end.ok else ():
                last, other = end_of(world, lost), Why(world, lost)
                if other.explain(last):
                    trips, why = [trip, lost], other
                    end = last._replace(text="%s reaches %s, but not with %d "
                                        "bytes: from %s, %s" % (
                                            start, end.name, lost.bytes,
                                            lost.start, last.text))
                    break
        finally:
            caught.close()
    if caught.lost:
        sys.stderr.write("WARNING %s: some packets were not seen\n"
                         % caught.lost)
    show(trips, end, why, as_lines)
    return 0 if end.ok else 1


def run(client, server, words):
    global CL, LAB, REACH
    CL, LAB = client, client.needed("cloonix_lab", "why")
    REACH = LAB.speak_to(client, server)
    as_lines = "--lines" in words
    words = [w for w in words if w != "--lines"]
    port = words[2] if len(words) == 3 else "0"
    if len(words) not in (2, 3) or not port.isdecimal() or int(port) > 65535:
        LAB.refuse("why takes a machine, then where it does not go: a machine "
                   "or an address, and a port", "",
                   LAB.line("why", "pc1", "10.0.2.10"),
                   LAB.line("why", "pc1", "srv", "80"))
    (start, to), wanted, lines = words[:2], "", LAB.commands()
    world, guests = World(lines), LAB.guests_of(lines)
    there = "those of the net: %s" % (" ".join(sorted(guests)) or "none")
    if start not in guests:
        LAB.failed("no machine is called %s" % start,
                   there + CL.near(start, guests))
    names = [n for n in world.around(start) if world.guest(n)]
    names += [to] * (to in guests and to not in names)
    hear(world, names)
    if not world.said[start]:
        LAB.failed("%s does not answer" % start, "", LAB.line("why", start))
    if to in guests:
        wanted, to = to, next((ip for ip in world.owner if world.has(to, ip)),
                              "")
        if not to:
            LAB.failed("%s has no address" % wanted, "", world.first(wanted))
    try:
        to = str(ipaddress.ip_address(to))
    except ValueError:
        LAB.failed("%s is no machine of the net and no address" % to,
                   there + CL.near(to, guests))
    delay = sum(float(w[-1][6:]) for w in world.words if w[0] == "cnf" and
                re.match(r"delay=[\d.]+$", w[-1]))
    waits = 1 + min(int(delay / 1000 + 0.99) + 2 * any(
        k in ("sat", "lte", "nr") for k in world.kind.values()), 10)
    return followed(world, [l.split() for l in lines], start, to, wanted,
                    int(port), waits, as_lines)
