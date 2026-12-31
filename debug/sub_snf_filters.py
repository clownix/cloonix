#!/usr/bin/env python3
r"""sub_snf_filters - the capture filters of cli sniff: what each lets by, and
the sentence a wrong one is refused with.

    ./sub_snf_filters.py [net] [peer]          defaults: nemo mito

  lets by   a frame of each kind thrown in a lan (arp, icmp, igmp, udp, tcp,
            ospf, a fragment, an ip with options, a long one, their ipv6
            likes, mpls of one and of two labels, lldp, some in a vlan and
            in two), captured by every
            filter of the grammar, 8 at once: each gets its frames, as they
            left, and no other
  refused   a word nobody knows, a number out of range, an address that is
            none, a bracket not closed, a word short, a filter too long, by
            the client or by the server: exit code and sentence, and the next
            sniff takes a good one; a filter of spaces is no filter
  too many  16 sniffs of one eth, the 17th told so, the others served; once
            they left another is taken
"""
from sublib import *
from sub_lan_wire import throw, mac

A, B, L = "tisubFa", "tisubFb", "tisubFl"
SRC = "02:00:00:00:0f:01"
IP1, IP2, FAR = "10.9.0.1", "10.9.0.2", "10.1.2.3"
V1, V2 = "2001:db8:3:3::1", "2001:db8:9::1"
SNIFFS = 16                   # those a capture serves at once
AT_ONCE = SNIFFS // 2         # the ones before may still be leaving


def ip4(proto, body, dst=IP2, src=IP1, frag=0, options=b""):
    return struct.pack(">BBHHHBBH4s4s", 0x45 + len(options) // 4, 0,
                       20 + len(options) + len(body), 1, frag, 64, proto, 0,
                       socket.inet_aton(src), socket.inet_aton(dst)) + \
        options + body


def ip6(nxt, body):
    return struct.pack(">IHBB", 6 << 28, len(body), nxt, 64) + \
        socket.inet_pton(socket.AF_INET6, V1) + \
        socket.inet_pton(socket.AF_INET6, V2) + body


def udp(sport, dport, size=20):
    return struct.pack(">HHHH", sport, dport, 8 + size, 0) + b"u" * size


def tcp(sport, dport):
    return struct.pack(">HHIIBBHHH", sport, dport, 1, 0, 0x50, 2, 100, 0, 0)


ARP = struct.pack(">HHBBH6s4s6s4s", 1, 0x800, 6, 4, 1, mac(SRC),
                  socket.inet_aton(IP1), b"\0" * 6, socket.inet_aton(IP2))
# the frames, by name: their type and what follows it; none is for a mac the
# lan has
KINDS = {
    "arp": (0x0806, ARP),
    "icmp": (0x0800, ip4(1, b"\x08\0\0\0\0\1\0\1" + b"i" * 30)),
    "igmp": (0x0800, ip4(2, b"\x16\0\0\0\xef\1\1\1", dst="239.1.1.1")),
    "ospf": (0x0800, ip4(89, b"o" * 40)),
    "sip": (0x0800, ip4(17, udp(1000, 5060))),
    "answer": (0x0800, ip4(17, udp(5060, 1000), dst=IP1, src=IP2)),
    "rtp": (0x0800, ip4(17, udp(10050, 10052))),
    "web": (0x0800, ip4(6, tcp(2000, 80), dst=FAR)),
    "ssh": (0x0800, ip4(6, tcp(22, 3000))),
    "fragment": (0x0800, ip4(17, udp(1000, 5060), frag=0x00b9)),
    "options": (0x0800, ip4(17, udp(1001, 5060), options=b"\1" * 8)),
    "long": (0x0800, ip4(17, udp(7, 9, 600))),
    "sip6": (0x86DD, ip6(17, udp(1000, 5060))),
    "web6": (0x86DD, ip6(6, tcp(2000, 80))),
    "icmp6": (0x86DD, ip6(58, b"\x80\0\0\0\0\1\0\1" + b"i" * 20)),
    "ospf6": (0x86DD, ip6(89, b"o" * 40)),
    "mpls": (0x8847, b"\x04\x01\x01\x40" + ip4(17, udp(1000, 5060))),
    "mpls2": (0x8847, b"\x04\x01\x00\x40\x00\x01\x11\x40" + ip4(1, b"m" * 20)),
    "vicmp": (0x8100, b"\0\x0a\x08\0" + ip4(1, b"\x08" + b"v" * 40)),
    "vsip": (0x8100, b"\xa0\x14\x08\0" + ip4(17, udp(1000, 5060))),
    "qinq": (0x88A8, b"\0\x1e\x81\0\0\x0a\x08\0" + ip4(6, tcp(2000, 80))),
    "lldp": (0x88CC, b"\2\7\4" + mac(SRC) + b"\0" * 40),
}
NAMES = list(KINDS)
UDP4 = "sip answer rtp fragment options long"
IP4 = "icmp igmp ospf web ssh " + UDP4
IP6 = "sip6 web6 icmp6 ospf6"
SIP = "sip answer options sip6"

# a filter, the names of its frames
GOOD = (
    ("", " ".join(NAMES)),
    ("ip", IP4),
    ("ip6", IP6),
    ("arp", "arp"),
    ("tcp", "web ssh web6"),
    ("udp", UDP4 + " sip6"),
    ("icmp", "icmp"),
    ("icmp6", "icmp6"),
    ("igmp", "igmp"),
    ("ip proto 89", "ospf"),
    ("ip6 proto 89", "ospf6"),
    ("mpls", "mpls mpls2"),
    ("mpls 16400", "mpls mpls2"),
    ("mpls 16400 and mpls 17", "mpls2"),
    ("mpls 17", ""),
    ("mpls 17 or mpls 16400", "mpls mpls2"),
    ("vlan", "vicmp vsip qinq"),
    ("vlan 10", "vicmp"),
    ("vlan 10 or vlan 20", "vicmp vsip"),
    ("(vlan 10 or vlan 20) and udp", "vsip"),
    ("vlan 30 and vlan 10 and tcp port 80", "qinq"),
    ("vlan and vlan", "qinq"),
    ("vlan 5", ""),
    ("vlan and icmp", "vicmp"),
    ("not vlan and icmp", "icmp"),
    ("vlan 20 and host %s and port 5060" % IP1, "vsip"),
    ("vlan 10 or port 5060", "vicmp " + SIP),
    ("host " + IP1, "arp " + IP4),
    ("src host " + IP2, "answer"),
    ("dst host " + IP2, "arp icmp ospf sip rtp ssh fragment options long"),
    ("arp host " + IP2, "arp"),
    ("net 10.1.0.0/16", "web"),
    ("src net 10.1.0.0/16", ""),
    ("net 0.0.0.0/0", "arp " + IP4),
    ("host " + V2, IP6),
    ("src host " + V2, ""),
    ("net 2001:db8:3:3::/64", IP6),
    ("dst net 2001:db8:3:3::/64", ""),
    ("port 5060", SIP),
    ("src port 5060", "answer"),
    ("udp dst port 5060", "sip options sip6"),
    ("tcp port 5060", ""),
    ("port 80", "web web6"),
    ("portrange 10000-10100", "rtp"),
    ("dst portrange 80-5060", "sip answer web ssh options sip6 web6"),
    ("less 60", "arp igmp web ssh"),
    ("greater 600", "long"),
    ("icmp or arp", "icmp arp"),
    ("tcp and not port 22", "web web6"),
    ("host %s and not icmp" % IP1, "arp igmp ospf web ssh " + UDP4),
    ("(tcp or udp) and dst host " + IP2,
     "sip rtp ssh fragment options long"),
    ("not udp portrange 10000-10100",
     " ".join(n for n in NAMES if n != "rtp")),
    ("ip and not udp and not tcp", "icmp igmp ospf"),
    ("tcp || icmp && !arp", "web ssh web6 icmp"),
    ("udp port 5060 or tcp port 80 and ip6", SIP + " web6"),
    ("UDP Port 5060", SIP),
)

# a wrong filter, words of its sentence
WRONG = (
    ("http", "'http' is not something this filter understands"),
    ("port http", "'http' is not a port number"),
    ("port 65536", "'65536' is not a port number"),
    ("port", "'(nothing)' is not a port number"),
    ("portrange 10", "'10' is not a range like 5060-5070"),
    ("portrange 20-10", "'20-10' is not a range like 5060-5070"),
    ("portrange", "portrange needs low-high after it"),
    ("host", "host needs an address after it"),
    ("host 10.0.0", "'10.0.0' is not an ipv4 address"),
    ("host 10.0.0.256", "'10.0.0.256' is not an ipv4 address"),
    ("host www.example.com", "is not an ipv4 address"),
    ("host 2001:::1", "'2001:::1' is not an ipv6 address"),
    ("net 10.0.0.0/33", "'33' is not a prefix length between 0 and 32"),
    ("net 2001:db8::/129", "'129' is not a prefix length between 0 and 128"),
    ("ip proto 256", "'256' is not a protocol number, 0 to 255"),
    ("ip proto tcp", "'tcp' is not a protocol number, 0 to 255"),
    ("mpls 1048576", "'1048576' is not an mpls label, 0 to 1048575"),
    ("less x", "'x' is not a length"),
    ("src", "src or dst has nothing after it"),
    ("dst " + IP1, "src or dst only goes before host, net or port, not"),
    ("(tcp", "a bracket was opened and not closed"),
    ("tcp)", "')' does not belong there"),
    ("tcp and", "the filter ends where something was expected"),
    ("not", "the filter ends where something was expected"),
    ("tcp.port == 80", "'tcp.port' is not something this filter"),
    ("vlan 4096", "'4096' is not a vlan, 0 to 4095"),
    ("vlan and vlan and vlan and vlan", "a frame is read in 3 vlans at most"),
    ("(" * 130 + "tcp" + ")" * 130, "the filter has too many words in it"),
    ("tcp & port 22", "'&' is not something this filter understands"),
)


def frame(name):
    """the frame of that name, its rank the end of its destination"""
    typ, body = KINDS[name]
    return (mac("02:00:00:00:0b:%02x" % NAMES.index(name)) + mac(SRC) +
            struct.pack(">H", typ) + body)


class Taken:
    """One sniff of B eth0 on a connection of its own, as the client opens
    it: the names of the frames it was given."""

    def __init__(self, filt):
        self.filt, self.pending = filt, []
        nets, _ = CLIENT.load_config()
        ip, port, passwd = CLIENT.resolve(NET, nets)
        self.door = CLIENT.Doorways(ip, port, passwd, 15)
        self.names = []
        self.door.send_json({"fctident": "pcap_open", "tid": 0, "name": B,
                             "num": 0, "filter": filt, "batch": 1})
        self.why = CLIENT.sniff_open_answer(self.door, self.pending)

    def take(self, reply):
        if reply.get("fctident") == "status_ko":
            raise Fail("filter '%s': its sniff ended: %s"
                       % (self.filt, reply.get("reason") or
                          reply.get("txt")))
        if reply.get("fctident") != "pcap_traffic" or not reply.get("type", 1):
            return
        for pkt in CLIENT.sniffed_packets(reply):
            data = pkt[-1]
            if data[6:12] != mac(SRC):
                continue
            name = NAMES[data[5]] if data[5] < len(NAMES) else "?"
            if data != frame(name):
                raise Fail("filter '%s': the frame %s came changed: %s"
                           % (self.filt, name, data.hex()))
            self.names.append(name)

    def until(self, want, secs):
        """read until the frames of want came, then what the server sent
        before its answer to a dump commands"""
        end, asked = time.time() + secs, False
        while time.time() < end:
            if not asked and set(want) <= set(self.names):
                self.door.send_json({"fctident": "list_commands_req",
                                     "tid": 0})
                asked = True
            self.door.sock.settimeout(max(0.1, end - time.time()))
            got = self.pending.pop(0) if self.pending else \
                self.door.recv_json()
            if got is None or got.get("fctident") == "list_commands_resp":
                break
            self.take(got)
        return self.names

    def close(self):
        """closed, and gone from the server when it was taken"""
        if self.why is None:
            self.door.send_json({"fctident": "pcap_close", "tid": 0,
                                 "name": B, "num": 0})
            self.door.sock.settimeout(5)
            while (self.door.recv_json() or {}).get("fctident") not in (
                    None, "status_ok", "status_ko"):
                pass
        self.door.close()


def its_frames(case):
    t, want = case
    if t.why:
        raise Fail("filter '%s' refused: %s" % (t.filt, t.why))
    got = t.until(want, 15)
    if sorted(got) != sorted(want):
        raise Fail("filter '%s': %s in excess, %s missing"
                   % (t.filt, sorted(set(got) - set(want)) or "none",
                      sorted(set(want) - set(got)) or "none"))


def t_lets_by():
    need_in(A, "perl")
    lines = [frame(n).hex() for n in NAMES]

    def at_once(part):
        subs = [(Taken(f), want.split()) for f, want in part]
        try:
            show("%d sniffs of %s eth0, a filter each" % (len(subs), B))
            throw(A, lines)
            each("filters", subs, its_frames)
        finally:
            for t, _ in subs:
                t.close()
    each("throws", [GOOD[i:i + AT_ONCE] for i in
                    range(0, len(GOOD), AT_ONCE)], at_once)
    print("      %d kinds of frames, %d filters: each its own"
          % (len(NAMES), len(GOOD)))


def t_refused():
    def check(case):
        filt, words = case
        t = Taken(filt)
        t.close()
        if t.why is None or not t.why.startswith("bad filter: ") or \
                words not in t.why:
            raise Fail("filter '%.60s': '%s' wanted, said: %s"
                       % (filt, words, t.why))
    each("wrong filters", WRONG, check)
    print("      %d wrong filters, each refused with its reason" % len(WRONG))


def t_client():
    """what the command line says, and its exit code"""
    for args, rc, words in (
            (("port", "http"), 1, "bad filter: 'http' is not a port number"),
            (("udp or " * 90 + "tcp",), 2,
             "the filter is longer than 511 characters")):
        r = cli("sniff", B, "eth0", *args)
        said = (r.stdout + r.stderr).strip()
        if r.returncode != rc or words not in said:
            raise Fail("sniff %.40s: exit %d and '%s' wanted, exit %d: %s"
                       % (" ".join(args), rc, words, r.returncode, said))
    s = Sniff(B, 0, "icmp").start()
    ping(A, IP2, 3)
    expect_count(s, 6, what="a good filter after the wrong ones")
    t = Taken("  ")
    t.close()
    if t.why:
        raise Fail("a filter of two spaces, no filter, refused: %s" % t.why)


def first_word(p):
    """what a cli sniff has when its capture starts, "" when it ended"""
    for line in p.stdout:
        if not line.startswith("# waiting"):
            return line
    return ""


def t_too_many():
    cmd = CLOONIX + ["cli", NET, "sniff", B, "eth0"]
    show("cloonix cli %s sniff %s eth0, %d at once" % (NET, B, SNIFFS + 1))
    ps = []

    def one():
        ps.append(subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True,
                                   stdin=subprocess.DEVNULL))
        return first_word(ps[-1])
    try:
        # the sniffs of the step before may still be leaving
        end = time.time() + 15
        while len(ps) < SNIFFS:
            if not one():
                said = ps.pop().stderr.read().strip()
                if time.time() > end:
                    raise Fail("sniff %d of %d ended: %s"
                               % (len(ps) + 1, SNIFFS, said))
                time.sleep(0.2)
        if one():
            raise Fail("%d sniffs of one eth, %d at most" % (len(ps), SNIFFS))
        rc, said = ps[-1].wait(10), ps[-1].stderr.read().strip()
        if rc != 1 or "too many sniffs of it already" not in said:
            raise Fail("the sniff %d of one eth: exit %d: %s"
                       % (SNIFFS + 1, rc, said))
        dead = [p for p in ps[:SNIFFS] if p.poll() is not None]
        if dead:
            raise Fail("%d of the %d sniffs ended with the one too many"
                       % (len(dead), SNIFFS))
    finally:
        for p in ps:
            p.kill()
            p.wait()
    end = time.time() + 20
    while not one():
        if time.time() > end:
            raise Fail("20 s after the end of %d sniffs none is taken: %s"
                       % (SNIFFS, ps[-1].stderr.read().strip()))
        time.sleep(0.2)
    ps[-1].kill()
    ps[-1].wait()
    print("      %d sniffs of one eth, the next told it is too many; one "
          "taken once they left" % SNIFFS)


def sub_snf_filters():
    global CLIENT
    CLIENT, = client_modules("client")
    clean(A, B)
    try:
        for n, ip in ((A, IP1), (B, IP2)):
            add_cnt(n, "s")
            wait_answer(n)
            must(cli("plug", n, "eth0", L), "plug %s" % n)
            address(n, 0, ip + "/24")
        ping(A, IP2, 1)
        steps(t_lets_by, t_refused, t_client, t_too_many)
        delete(A)
        delete(B)
    finally:
        clean(A, B)


if __name__ == "__main__":
    run("the capture filters", sub_snf_filters)
