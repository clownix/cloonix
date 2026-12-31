#!/usr/bin/env python3
"""sub_why - why <machine> <machine or address> [<port>], cloonix_why.py: a
ping followed on every cable, where it stops and the cause. A chain of a pc, two
routers, an a2b between them and a server; the road that works, its hops one by
one; then faults made one after the other, the place and the cause of each
wanted, and the ping that works again by the line it gives; the table FAULTS,
those of beginners, each mended by the lines of why alone, asked again after
each; the ports, refused, served and refused by a rule, open; a vxlan read inside; the
captures left as they were;
what cannot be asked. With frames made here, for the kernels that have not all:
gre, ipip, mpls, vlan, 6in4, an esp followed between its gateways, the ports of
a switch with vlans, frames cut anywhere. Then the exercises fix_* that this
host can play: the fault found in each.
"""
import shlex
import socket
import types

from sublib import *

PC, R1, R2, SRV, WAN, NEW, NAT, PC2 = ("tisubW" + x for x in "pabswntq")
LAB = """name: why
defaults: {image: IMAGE}
nodes:
    %(p)s:
    %(a)s: {run: [sysctl -qw net.ipv4.ip_forward=1, ip route add 10.41.2.0/24 via 10.41.9.2]}
    %(b)s: {run: [sysctl -qw net.ipv4.ip_forward=1, ip route add 10.41.1.0/24 via 10.41.9.1]}
    %(s)s:
    %(q)s:
links:
    tisubW1: ["%(p)s 10.41.1.2/24 gw 10.41.1.1", %(a)s 10.41.1.1/24,
              "%(q)s 10.41.1.3/24 gw 10.41.1.1"]
    %(w)s: [%(a)s 10.41.9.1/30, %(b)s 10.41.9.2/30, delay=3]
    tisubW2: [%(b)s 10.41.2.1/24, "%(s)s 10.41.2.2/24 gw 10.41.2.1"]
""" % dict(p=PC, a=R1, b=R2, s=SRV, w=WAN, q=PC2)
SRV_IP = "10.41.2.2"


def build():
    # nft and iperf3 are in this one, not in trixie
    image = "nft_trixie" if in_bulk("nft_trixie", images()) else CNT_ROOTFS
    with tempfile.TemporaryDirectory() as place:
        path = os.path.join(place, "lab.yml")
        with open(path, "w") as f:
            f.write(LAB.replace("IMAGE", image))
        clean(PC, R1, R2, SRV, WAN, PC2)
        must(cli("apply", path), "apply")


def why(*words):
    """(exit, the hops as lists of words, {end, cause, look, try: texts})"""
    r = cli("why", *words, "--lines")
    hops, said = [], {"end": [], "cause": [], "look": [], "try": []}
    for one in r.stdout.splitlines():
        word, _, rest = one.partition(" ")
        if word == "hop":
            hops.append(rest.split(" ", 5))
        elif word in said:
            said[word].append(rest)
        else:
            raise Fail("not a line of --lines: %s" % one)
    if len(said["end"]) != 1:
        raise Fail("one end wanted: %s%s" % (r.stdout, r.stderr))
    return r.returncode, hops, said


def lost(words, end, cause, word="cause"):
    """That end and that cause; the lines it proposes."""
    code, hops, said = why(*words)
    if code != 1 or not re.match("lost " + end, said["end"][0]) or \
       not any(re.match(cause, one) for one in said[word]):
        raise Fail("why %s: lost %s and %s %s wanted, exit %d and %s" % (
            " ".join(words), end, word, cause, code, said))
    if word == "cause":
        print("      " + said["cause"][0])
    return said["try"]


def mended(said, *more):
    """The first line proposed typed, the ping then reaches."""
    for one in said[:1] + list(more):
        words = shlex.split(one)
        must(cli(*words[words.index(NET) + 1:]), one)
    code, _, end = why(PC, SRV)
    if code:
        raise Fail("mended by %s and still lost: %s" % (said[:1], end))


def t_reached():
    code, hops, said = why(PC, SRV)
    road = [tuple(h[1:5]) for h in hops]
    there = [(PC, "eth0", "out"), (R1, "eth0", "in"), (R1, "eth1", "out"),
             (WAN, "A", "in"), (WAN, "B", "out"), (R2, "eth0", "in"),
             (R2, "eth1", "out"), (SRV, "eth0", "in")]
    turn = {"in": "out", "out": "in"}
    want = [x + ("question",) for x in there] + [
        (n, i, turn[w], "answer") for n, i, w in there[::-1]]
    if code or road != want or not said["end"][0].startswith(
            "reached %s eth0 " % SRV) or said["cause"] or said["look"]:
        raise Fail("the road of a ping that works, wanted %s, got exit %d %s "
                   "%s" % (want, code, road, said))
    ms = [float(h[0]) for h in hops]
    if ms[0] or ms != sorted(ms) or not 5 < ms[-1] < 500:
        raise Fail("the times of the road: %s" % ms)
    said = must(cli("why", PC, SRV_IP), "why, for a reader")
    if "%s reaches %s, %s, in " % (PC, SRV, SRV_IP) not in said:
        raise Fail("not said that it is reached: " + said)


def t_left_as_it_was():
    must(cli("cnf", R1, "eth0", "sniff=on"), "sniff=on")
    was = must(cli("dump", "commands"), "dump commands")
    why(PC, SRV)
    now = must(cli("dump", "commands"), "dump commands")
    must(cli("cnf", R1, "eth0", "sniff=off"), "sniff=off")
    if sorted(was.split("\n")) != sorted(now.split("\n")):
        raise Fail("why has changed the net: %s then %s" % (was, now))


def t_no_router():
    ssh(R1, "sysctl -qw net.ipv4.ip_forward=0")
    mended(lost((PC, SRV), "%s eth0 .*came into %s by eth0" % (R1, R1),
                R1 + " it is no router"))


def t_no_way_back():
    ssh(R2, "ip route del 10.41.1.0/24")
    mended(lost((PC, SRV), "%s eth1 .*its answer came into" % R2,
                R2 + " it has no route to 10.41.1.2"))


def t_no_gateway():
    must(cli("cnf", SRV, "eth0", "gw=off"), "gw=off")
    mended(lost((PC, SRV), SRV + " eth0 .*sent no answer",
                SRV + " it has no gateway"))
    must(cli("cnf", PC, "eth0", "gw=off"), "gw=off")
    mended(lost((PC, SRV), PC + " - .*never left", PC + " it has no gateway"))


def t_gateway_of_nobody():
    must(cli("cnf", PC, "eth0", "gw=10.41.1.99"), "gw=")
    mended(lost((PC, SRV), PC + " - ", PC + " its gateway is 10.41.1.99, the "
                "address of nobody, and the way is by 10.41.1.1"))


def t_masks():
    must(cli("cnf", PC, "eth0", "ip=10.41.1.2/16"), "ip=")
    mended(lost((PC, SRV), PC + " - ", PC + " it asks 10.41.2.2 on its lan, "
                "as its mask is /16"))
    # a mask that leaves the pc out, and no gateway to hide it
    ssh(R1, "ip addr del 10.41.1.1/24 dev eth0; ip addr add 10.41.1.1/30 dev "
        "eth0; ip addr flush dev eth0; ip addr add 10.41.1.129/25 dev eth0")
    lost((PC, "10.41.1.129"), "%s eth0 .*sent no answer" % R1,
         R1 + " its mask is wrong: 10.41.1.129/25")
    must(cli("cnf", R1, "eth0", "ip=10.41.1.1/24"), "ip=")


def t_cut():
    ssh(SRV, "ip link set eth0 down")
    lost((PC, SRV_IP), R2, SRV + " its eth0 is down")
    ssh(SRV, "ip link set eth0 up; ip route replace default via 10.41.2.1")
    ssh(R2, "ip neigh flush all")
    must(cli("cnf", SRV, "eth0", "link=down"), "link=down")
    mended(lost((PC, SRV), R2, SRV + " the cable of its eth0 is cut"))
    must(cli("unplug", PC, "eth0"), "unplug")
    lost((PC, SRV), PC + " - ", PC + " its eth0 is on no lan")
    must(cli("plug", PC, "eth0", "tisubW1"), "plug")
    ssh(R2, "ip neigh replace %s lladdr 02:00:00:00:00:99 dev eth1 nud "
            "reachable" % SRV_IP)
    mended(lost((PC, SRV), R2 + " eth1 .*nothing took it", R2 + " it sends to "
                "02:00:00:00:00:99, an old mac"))


def t_a2b():
    must(cli("cnf", WAN, "A2B", "loss=10000"), "loss=10000")
    mended(lost((PC, SRV), WAN + " A ", WAN + " it has .*loss=10000"))
    must(cli("cnf", WAN, "loss=0"), "loss=0")


def t_firewall():
    need_in(R2, "nft")
    table = "nft add table inet f; nft 'add chain inet f forward { type " \
            "filter hook forward priority 0; policy %s; }'"
    ssh(R2, table % "accept" + "; nft add rule inet f forward icmp type "
        "echo-request counter drop")
    lost((PC, SRV), R2 + " eth0 ", R2 + " its firewall drops it, chain "
         "forward: icmp type echo-request counter drop")
    ssh(R2, "nft delete table inet f; " + table % "drop")
    lost((PC, SRV), R2 + " eth0 ", R2 + " its firewall drops what no rule "
         "accepts, chain forward", "look")
    ssh(R2, "nft delete table inet f")
    ssh(PC, "nft add table inet f; nft 'add chain inet f i { type filter hook "
            "input priority 0; }'; nft add rule inet f i icmp type echo-reply "
            "counter drop")
    lost((PC, SRV), PC + " eth0 .*came back to " + PC, PC + " its firewall "
         "drops it, chain i: icmp type echo-reply counter drop")
    ssh(PC, "nft delete table inet f")


def t_no_address():
    """On the lan of a nat, which gives one."""
    for words in (("add", "cnt", NEW, "eth=1", CNT_ROOTFS), ("add", "nat", NAT),
                  ("plug", NEW, "eth0", "tisubW3"), ("plug", NAT, "tisubW3"),
                  ("wait", NEW)):
        must(cli(*words), " ".join(words))
    said = lost((NEW, "10.117.0.1"), NEW, NEW + " it has no address")
    r = cli("why", PC, NEW)
    line = "cloonix cli %s cnf %s eth0 ip=dhcp" % (NET, NEW)
    if said != [line] or line not in r.stderr:
        raise Fail("%s wanted: %s and %s" % (line, said, r.stderr))
    must(cli(*shlex.split(line)[3:]), line)
    code, _, said = why(NEW, "10.117.0.1")
    clean(NEW, NAT)
    if code:
        raise Fail("the address by dhcp, and still lost: %s" % said)


# {fault: (what makes it, <machine>: <typed in it> or net: <a line of cli>;
# what why says of it)}, p a b s q w the names of the net above
FAULTS = {
    "lan_misspelled": (("net: plug %(s)s eth0 tisubWx",),
                       "%(s)s its eth0 is on tisubWx, and its network"),
    "cables_exchanged": (("net: plug %(a)s eth0 tisubWx",
                          "net: plug %(a)s eth1 tisubW1",
                          "net: plug %(a)s eth0 %(w)s_a"),
                         "%(a)s its eth[01] is on "),
    "a2b_unplugged": (("net: unplug %(w)s B",), "%(w)s its B is on no lan"),
    "other_network": (("s: ip addr flush dev eth0; ip addr add 10.41.22.2/24 "
                       "dev eth0",), "%(s)s its address 10.41.22.2/24 is not "
                      "of the network of its lan, 10.41.2.0/24"),
    "gateway_no_router": (("net: cnf %(p)s eth0 gw=10.41.1.3",),
                          "%(p)s its gateway is 10.41.1.3, %(q)s, no router"),
    "gateway_twice": (("q: ip route del default; ip addr add 10.41.1.1/24 dev "
                       "eth0", "p: ip neigh replace 10.41.1.1 dev eth0 nud "
                       "reachable lladdr $(cat /tmp/tisubWq)"),
                      "%(q)s 10.41.1.1 is the address of %(a)s and of %(q)s"),
    "router_mask": (("a: ip addr flush dev eth0; ip addr add 10.41.1.1/31 dev "
                     "eth0",), "%(a)s its mask is wrong: 10.41.1.1/31"),
    "router_no_address": (("b: ip addr flush dev eth1",),
                          "%(b)s its eth1 has no address"),
    "router_other_address": (("a: ip addr flush dev eth0; ip addr add "
                              "10.41.1.9/24 dev eth0",),
                             "%(a)s its eth0 is 10.41.1.9/24, and %(p)s "
                             "%(q)s send by 10.41.1.1"),
    "precise_route": (("b: ip route add 10.41.1.2/32 via 10.41.2.2",),
                      "%(b)s it sends what is for 10.41.1.2 to 10.41.2.2, and "
                      "the way is by 10.41.9.1"),
    "no_answer_to_ping": (("s: sysctl -qw net.ipv4.icmp_echo_ignore_all=1",),
                          "%(s)s it answers no ping"),
    "no_arp": (("s: ip link set eth0 arp off", "b: ip neigh flush all"),
               "%(s)s its eth0 does no arp"),
    "rule_no_counter": (("b: nft add table inet f; nft 'add chain inet f fw { "
                         "type filter hook forward priority 0; }'; nft add "
                         "rule inet f fw icmp type echo-request drop",),
                        "%(b)s its firewall may drop it, chain fw: icmp type "
                        "echo-request drop"),
    "policy_drop": (("b: nft add table inet f; nft 'add chain inet f fw { type "
                     "filter hook forward priority 0; policy drop; }'",),
                    "%(b)s its firewall drops what no rule accepts"),
}


def fault(name):
    typed, said = FAULTS[name]
    names = dict(p=PC, a=R1, b=R2, s=SRV, w=WAN, q=PC2)

    def play():
        if "nft" in typed[0]:
            need_in(R2, "nft")
        ssh(PC, "echo %s > /tmp/tisubWq" % ssh(
            PC2, "cat /sys/class/net/eth0/address").strip())
        for one in typed:
            where, _, line = (one % names).partition(": ")
            if where == "net":
                must(cli(*line.split()), line)
            else:
                ssh(names[where], line)
        code, _, got = why(PC, SRV)
        if code != 1 or not [t for t in got["cause"] + got["look"]
                             if re.match(said % names, t)]:
            raise Fail("%s wanted, exit %d and %s" % (said % names, code, got))
        # as somebody who types what is proposed, then asks again
        done = []
        while code and len(done) < 8:
            todo = [t for t in got["try"] if t not in done] or done[:1]
            done.append(todo[0])
            words = shlex.split(todo[0])
            must(cli(*words[words.index(NET) + 1:]), todo[0])
            time.sleep(0.3)
            code, _, got = why(PC, SRV)
        if code:
            raise Fail("still lost after %s: %s" % (done, got))
        print("      mended by %s" % "; ".join(done))
        build()
    return name, play


def t_ports():
    need_in(SRV, "iperf3")
    lost((PC, SRV, "80"), SRV + " eth0 .*refused",
         SRV + " nothing listens on its port 80")
    ssh(SRV, "iperf3 -s -D -B 127.0.0.1 -p 81; iperf3 -s -D -p 82; sleep 1")
    lost((PC, SRV, "81"), SRV, SRV + " its port 81 is served on 127")
    code, hops, said = why(PC, SRV, "82")
    if code or not hops:
        raise Fail("a port that is open: %s" % said)
    need_in(SRV, "nft")
    ssh(SRV, "nft add table inet f; nft 'add chain inet f i { type filter hook "
             "input priority 0; }'; nft add rule inet f i tcp dport 82 reject "
             "with tcp reset")
    lost((PC, SRV, "82"), SRV + " eth0 .*refused",
         SRV + " its port 82 is served, its firewall refuses it")
    ssh(SRV, "nft delete table inet f")


def t_big():
    """A packet that a cable does not take, and nobody says it."""
    need_in(R2, "nft")
    ssh(R2, "ip link set eth0 mtu 1300; nft add table inet f; nft 'add chain "
        "inet f o { type filter hook output priority 0; }'; nft add rule inet "
        "f o icmp type destination-unreachable counter drop")
    ssh(SRV, "ip route flush cache")
    lost((PC, SRV), "%s eth1 .*not with 1500 bytes" % R2,
         R2 + " its eth0 takes 1300 bytes at most")
    ssh(R2, "nft delete table inet f")
    code, _, said = why(PC, SRV)
    ssh(R2, "ip link set eth0 mtu 1500")
    if code:
        raise Fail("a small cable whose router says it is no fault: %s" % said)


def t_twice():
    must(cli("cnf", R1, "eth0", "ip=off"), "ip=off")
    must(cli("cnf", R1, "eth0", "ip=10.41.1.2/24"), "ip=")
    code, _, said = why(R1, PC)
    must(cli("cnf", R1, "eth0", "ip=10.41.1.1/24"), "ip=")
    if code != 1 or "10.41.1.2 is the address of %s and of %s" % (R1, PC) \
       not in said["cause"][0]:
        raise Fail("an address of two machines: %s" % said)
    build()


def t_vxlan():
    """What a tunnel holds is read in it."""
    for one, me, far, ip in ((R1, 1, 2, "10.42.0.1/24"),
                             (R2, 2, 1, "10.42.0.2/24")):
        r = cli("ssh", one, "ip link add vx type vxlan id 77 dstport 4789 "
                "local 10.41.9.%d remote 10.41.9.%d && ip link set vx up && ip "
                "addr add %s dev vx" % (me, far, ip))
        if r.returncode:
            raise Skip("no vxlan in this kernel")
    code, hops, said = why(R1, "10.42.0.2")
    ssh(R1, "ip link del vx")
    ssh(R2, "ip link del vx")
    if code or "in vxlan 77 10.41.9.1 > 10.41.9.2" not in hops[0][5]:
        raise Fail("a ping in a vxlan: %s %s" % (hops, said))


def t_small_ip():
    """A machine of docker has the small ip of the agent; one with none says
    nothing, and nothing is made up."""
    need_in(R2, "readlink")
    ip = ssh(R2, "readlink -f $(command -v ip)").strip()
    small = "ln -sf /cloonixmnt/cnf_fs/cloonix-agent %s" % ip
    try:
        ssh(R2, "ip route del 10.41.1.0/24; mv %s /root/ip; %s" % (ip, small))
        said = lost((PC, SRV), R2 + " eth1 ", R2 + " it has no route to "
                    "10.41.1.2")
        ssh(R2, "rm %s; /root/ip route add 10.41.1.0/24 via 10.41.9.1; sysctl "
                "-qw net.ipv4.ip_forward=0" % ip)
        lost((PC, SRV), R2 + " eth0 ", R2 + " what is in it is not known",
             "look")
        ssh(R2, small)
        mended(lost((PC, SRV), R2 + " eth0 ", R2 + " it is no router"))
    finally:
        ssh(R2, "mv -f /root/ip " + ip)
    if "ip route add 10.41.1.0/24 via 10.41.9.1" not in said[0]:
        raise Fail("the way back, by the small ip: %s" % said)


def t_refused():
    for words, rc, text in (
            ((PC, "10.41.7.7"), 1, "no route"), ((PC, "tisubWx"), 1,
                                                "is no machine"),
            (("tisubWx", PC), 1, "no machine is called"),
            ((PC, SRV, "http"), 2, "and a port")):
        r = cli("why", *words)
        if r.returncode != rc or text not in r.stdout + r.stderr:
            raise Fail("why %s: exit %d and %s wanted, %d and %s" % (
                " ".join(words), rc, text, r.returncode, r.stdout + r.stderr))


# --- frames made here ---

def the_module():
    """cloonix_why.py, spoken to with no net."""
    why, client = client_modules("why", "client")
    why.CL, why.LAB = client, client.needed("cloonix_lab", "why")
    why.REACH = why.LAB.speak_to(client, ("127.0.0.1", 1, "x", "x"))
    return why


def eth(src, dst, kind, data):
    return bytes.fromhex(dst.replace(":", "") + src.replace(":", "")) + \
        struct.pack("!H", kind) + data


def ip4(src, dst, proto, data):
    return struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(data), 0, 0, 64,
                       proto, 0, socket.inet_aton(src),
                       socket.inet_aton(dst)) + data


def t_frames():
    why = the_module()
    echo = struct.pack("!BBHHH", 8, 0, 0, 7, 1) + bytes(range(64))
    ping = ip4("10.0.1.10", "10.0.2.10", 1, echo)
    m, g = ("02:00:00:00:00:0%d" % i for i in (1, 2)), "10.1.0.1 > 10.1.0.2"
    m = list(m)
    inner = eth(*m, 0x0800, ping)

    def tunnel(proto, data):
        return ip4("10.1.0.1", "10.1.0.2", proto, data)
    for name, kind, data, over in (
            ("plain", 0x0800, ping, ()),
            ("vlan", 0x8100, struct.pack("!HH", 0x6014, 0x0800) + ping,
             ("vlan 20",)),
            ("mpls", 0x8847, struct.pack("!II", 100 << 12, 200 << 12 | 0x100) +
             ping, ("mpls 100", "mpls 200")),
            ("ipip", 0x0800, tunnel(4, ping), ("ipip " + g,)),
            ("gre", 0x0800, tunnel(47, struct.pack("!HHI", 0x2000, 0x0800, 5) +
                                   ping), ("gre " + g,)),
            ("gretap", 0x0800, tunnel(47, struct.pack("!HH", 0, 0x6558) +
                                      inner), ("gre " + g,)),
            ("vxlan", 0x0800, tunnel(17, struct.pack(
                "!HHHHII", 9, 4789, 0, 0, 1 << 27, 100 << 8) + inner),
             ("vxlan 100 " + g,))):
        frame = eth(*m, kind, data)
        got = list(why.peel(frame))[-1]
        if (got.src, got.dst, got.proto, got.over) != (
                "10.0.1.10", "10.0.2.10", 1, over) or got.body != echo:
            raise Fail("%s: read as %s" % (name, got))
        probe = why.Probe("10.0.2.10", 0, 64)
        if [probe.kind(p) for p in why.peel(frame)][-1] != "question":
            raise Fail("%s: the ping not known in it" % name)
        for i in range(len(frame)):
            box = type("Cut", (), dict(ends=[("a", "eth0", 0)],
                                       frames=[(0, 0, frame[:i])]))
            for one in why.packets(box):
                try:
                    why.Probe("10.0.2.10", 0, 64).kind(one.p)
                except (IndexError, struct.error) as err:
                    raise Fail("%s cut at %d: %s" % (name, i, err))
    # an icmp that quotes the ping, 8 bytes after its ip
    said = ip4("10.0.1.1", "10.0.1.10", 1, struct.pack("!BBHI", 3, 0, 0, 0) +
               ping[:28])
    if [probe.kind(p) for p in why.peel(eth(*m, 0x0800, said))] != ["error"]:
        raise Fail("the icmp that quotes the ping is not known")


def made_world(why, cables, said):
    """A World of {machine: {eth: (its lan, its mac)}}."""
    lines = []
    for name, eths in cables.items():
        lines += ["cloonix cli x add cnt %s eth=%d trixie" % (name, len(eths))]
        lines += ["cloonix cli x plug %s %s %s" % (name, i, lan)
                  for i, (lan, _) in eths.items()]
    world = why.World(lines)
    for name, eths in cables.items():
        world.hear(name, dict(said.get(name, {}), link="\n".join(
            "%d: %s@if9: <UP> mtu 1500 link/ether %s vlan_filtering 1"
            % (nb, i, mac) for nb, (i, (_, mac)) in enumerate(eths.items()))))
    return world


def t_clocks():
    """The frame in before it is out, by the clocks of two captures: a cable
    joins two switches, whose macs are none of the frame."""
    why = the_module()
    macs = ["02:00:00:00:00:%02x" % i for i in range(1, 7)]
    net = {"pc1": {"eth0": ("l1", macs[0])},
           "sw1": {"eth0": ("l1", macs[1]), "eth1": ("l2", macs[2])},
           "sw2": {"eth0": ("l2", macs[3]), "eth1": ("l3", macs[4])},
           "pc2": {"eth0": ("l3", macs[5])}}
    world = made_world(why, net, {})
    road = [("pc1", "eth0", "out"), ("sw1", "eth0", "in"),
            ("sw1", "eth1", "out"), ("sw2", "eth0", "in"),
            ("sw2", "eth1", "out"), ("pc2", "eth0", "in")]
    packet = why.Packet("1.1.1.1", "1.1.1.2", 1, b"", 64, ())
    for times in ((1, 2, 3, 4, 5, 6), (1, 1, 3, 3, 5, 5), (2, 1, 4, 3, 6, 5)):
        hops = why.road(world, sorted(
            why.Seen(t, n, i, macs[0], macs[5], packet)
            for t, (n, i, _) in zip(times, road)), "question", "pc1")
        got = [(h.name, h.itf, h.way) for h in hops]
        if got != road or [h.t for h in hops] != sorted(h.t for h in hops):
            raise Fail("the times %s: %s" % (times, got))


def t_asked_again():
    """The arp sent again each second, that a switch keeps for itself."""
    why = the_module()
    macs = ["02:00:00:00:00:%02x" % i for i in range(1, 7)]
    net = {"red1": {"eth0": ("l1", macs[0])},
           "sw1": {"eth0": ("l1", macs[1]), "eth1": ("l2", macs[2])},
           "sw2": {"eth0": ("l2", macs[3]), "eth1": ("l3", macs[4])},
           "red2": {"eth0": ("l3", macs[5])}}
    packet = why.Packet("10.0.20.1", "10.0.20.2", "arp", b"\0\1", 0, ())
    road = [("red1", "eth0", "out"), ("sw1", "eth0", "in"),
            ("sw1", "eth1", "out"), ("sw2", "eth0", "in")]
    hops = why.road(made_world(why, net, {}), [
        why.Seen(t + i / 100, n, itf, macs[0], "ff:ff:ff:ff:ff:ff", packet)
        for t in range(3) for i, (n, itf, _) in enumerate(road)],
        "question", "red1")
    got = [(h.name, h.itf, h.way) for h in hops]
    if got != road:
        raise Fail("an arp sent three times: %s wanted, got %s" % (road, got))


def t_asked_by_ipv6():
    """A machine asks for itself in ipv6 beside the ping of ipv4: its own
    address before it takes it, a neighbour it had. Not the ping's."""
    why = the_module()
    macs = ["02:00:00:00:00:%02x" % i for i in range(1, 3)]
    world = made_world(why, {"pc1": {"eth0": ("l1", macs[0])},
                             "srv": {"eth0": ("l1", macs[1])}}, {})
    said = object.__new__(why.Why)
    said.world = world

    def asks(src, what, proto=58):
        body = b"\0\1" if proto == "arp" else bytes([135]) + bytes(7) + \
            socket.inet_pton(socket.AF_INET6, what)
        return why.Seen(1, "srv", "eth0", macs[1], "33:33:00:00:00:01",
                        why.Packet(src, what, proto, body, 255, ()))

    for to, seen, want in (
            ("10.0.1.10", [asks("::", "fe80::1"), asks("fe80::1", "fe80::9")],
             None),
            ("10.0.1.10", [asks("fe80::1", "fe80::9"),
                           asks("10.0.1.1", "10.0.1.10", "arp")], "10.0.1.10"),
            ("fd01::10", [asks("::", "fe80::1"), asks("fd01::1", "fd01::10")],
             "fd01::10")):
        said.trip = types.SimpleNamespace(seen=seen)
        facts = {"name": "srv", "to": to, "asks": None}
        said.asked(facts, 0)
        if facts["asks"] != want:
            raise Fail("for %s, srv is told to ask who has %s, %s wanted"
                       % (to, facts["asks"], want))


def t_esp():
    """What two gateways cipher is followed by its place between them."""
    why = the_module()
    mac = ("02:00:00:00:00:%02x" % i for i in range(1, 9)).__next__
    net = {"pc1": {"eth0": ("l1", mac())},
           "gw1": {"eth0": ("l1", mac()), "eth1": ("l2", mac())},
           "isp": {"eth0": ("l2", mac()), "eth1": ("l3", mac())},
           "gw2": {"eth0": ("l3", mac()), "eth1": ("l4", mac())},
           "pc2": {"eth0": ("l4", mac())}}
    world = made_world(why, net, {})
    ping = ip4("10.0.1.10", "10.0.2.10", 1, struct.pack(
        "!BBHHH", 8, 0, 0, 7, 1) + bytes(range(64)))
    shut = ip4("1.1.1.1", "1.1.2.1", 50, b"\0\0\0\1" + bytes(100))
    other = ip4("1.1.2.1", "1.1.1.1", 50, b"\0\0\0\2" + bytes(50))
    ends, frames, t = [], [], 0
    road = [("pc1", "eth0", "gw1", "eth0", ping),
            ("gw1", "eth1", "isp", "eth0", shut),
            ("isp", "eth1", "gw2", "eth0", shut),
            ("gw2", "eth0", "isp", "eth1", other),
            ("gw2", "eth1", "pc2", "eth0", ping)]
    for a, i, b, j, data in road:
        for name, itf in ((a, i), (b, j)):
            t += 1
            ends.append((name, itf, 0))
            frames.append((t, t - 1, eth(net[a][i][1], net[b][j][1], 0x0800,
                                         data)))
    for left, last in ((len(frames), "pc2"), (6, "gw2")):
        seen = why.packets(type("All", (), dict(ends=ends,
                                                frames=frames[:left])))
        probe = why.Probe("10.0.2.10", 0, 64)
        hops = why.veiled(world, why.road(
            world, [s for s in seen if probe.kind(s.p)], "question", "pc1"),
                          seen)
        got = [(h.name, h.itf, h.way) for h in hops]
        want = [x for a, i, b, j, d in road if d != other
                for x in ((a, i, "out"), (b, j, "in"))][:left]
        if got != want or "ciphered, 1.1.1.1 > 1.1.2.1" not in hops[2].text:
            raise Fail("the road of an esp: %s wanted, got %s" % (want, got))


def t_switch():
    """The vlans of the ports of a bridge, as bridge -j says them."""
    why = the_module()
    ports = json.dumps([{"ifname": "eth%d" % i, "master": "br0",
                         "state": "forwarding" if i else "blocking"}
                        for i in range(3)])
    vlans = json.dumps([
        {"ifname": "eth0", "vlans": [{"vlan": 2}, {"vlan": 10}]},
        {"ifname": "eth1", "vlans": [{"vlan": 10, "flags": [
            "PVID", "Egress Untagged"]}]},
        {"ifname": "eth2", "vlans": [{"vlan": 20, "vlanEnd": 25}]}])
    eths = dict(("eth%d" % i, ("l%d" % i, "02:00:00:00:00:0%d" % i))
                for i in range(3))
    for itf, over, state, want in (
            ("eth0", ("vlan 20",), "forwarding", "its port eth0 takes the "
             "vlans 2 10, not 20"),
            ("eth0", ("vlan 10",), "blocking", "its port eth0 is blocking"),
            ("eth2", (), "forwarding", "its port eth2 takes the vlans 20, not "
             "a frame without one"),
            ("eth2", ("vlan 23",), "forwarding", ""),
            ("eth1", (), "forwarding", "")):
        # with no bridge command, its ports by ip and nothing of its vlans
        world = made_world(why, {"sw": eths}, {"sw": {
            "vlans": "sh: bridge: not found", "ports": "sh: not found"}})
        world.said["sw"]["link"] = world.said["sw"]["link"].replace(
            "mtu 1500", "mtu 1500 qdisc noqueue master br0 state UP")
        if set(world.ports("sw")) != set(eths) or why.switch(
                world, "sw", itf, why.Packet("1.1.1.1", "1.1.1.2", 1, b"", 64,
                                             over)):
            raise Fail("a switch with no bridge command: %s"
                       % world.ports("sw"))
        world = made_world(why, {"sw": eths}, {"sw": {
            "vlans": vlans, "ports": ports.replace("blocking", state)}})
        text = why.switch(world, "sw", itf, why.Packet(
            "1.1.1.1", "1.1.1.2", 1, b"", 64, over))
        if bool(text) != bool(want) or not text.startswith(want):
            raise Fail("%s %s: %s wanted, got %s" % (itf, over, want, text))


# {exercise: (what is asked, the end, the cause)}
FIX = {
    "fix_no_answer": ("pc1 srv", "r2 eth1", "r2 it has no route to 10.0.1.10"),
    "fix_going_round": ("pc1 srv", "r[12] - .*turns between r[12] and "
                        "r[12]", "r2 it sends what is for 10.0.2.10 to "
                        "10.0.12.1, and the way is by 10.0.23.2"),
    "fix_lost_half": ("pc1 www2", "r1 eth0", "r1 its route blackhole "
                      "10.0.2.128/25 throws it away"),
    "fix_half_lan": ("pc1 srv", "srv", "srv its mask is wrong"),
    "fix_wrong_door": ("pc1 srv", "pc2 eth0", "pc1 its gateway is 10.0.1.20, "
                       "pc2, no router, and the way is by 10.0.1.1"),
    "fix_wrong_page": ("pc1 srv 80", "pc2", "pc2 10.0.1.20 is the address of "
                       "pc2 and of srv"),
    "fix_red_alone": ("red1 red2", "red1 -", "sw2 its port eth0 takes the "
                      "vlans 2 10, not 20"),
    "fix_closed_port": ("office www 80", "fw eth0", "fw its firewall .*1-1023"),
    "fix_big_page": ("pc1 srv", "r2 eth1", "r2 its eth0 takes 1400"),
    "fix_deaf_router": ("pc1 pc3", "r1 eth0", "r[23] r[23] and it are no "
                        "neighbours of OSPF: area"),
    "fix_idle_session": ("pc web", "site eth0", "site it expects the AS "
                         "65011")}


def exercise(name):
    asked, end, cause = FIX[name]

    def play():
        r = cli("apply", name, "--only", *["--image=self_rootfs"] * (
            CNT_ROOTFS == "self_rootfs"), timeout=300)
        miss = re.search("no image [^;\n]*|.*(not supported|bridge: (command )?"
                         "not found)", r.stderr)
        if miss:
            raise Skip(" ".join(miss[0].split()))
        must(r, "apply " + name)
        time.sleep(3 if "router" in name or "session" in name else 0)
        lost(asked.split(), end, cause)
    return name, play


def sub_why():
    try:
        build()
        steps(t_reached, t_left_as_it_was, t_no_router, t_no_way_back,
              t_no_gateway, t_gateway_of_nobody, t_masks, t_cut, t_a2b,
              t_firewall, t_no_address, t_ports, t_big, t_twice, t_vxlan,
              t_small_ip, t_refused, t_frames, t_clocks, t_asked_again,
              t_asked_by_ipv6, t_esp, t_switch, *map(fault, FAULTS), *map(exercise, sorted(FIX)),
              mend=build)
    finally:
        cli("del", "all")


if __name__ == "__main__":
    run("where a ping stops, and why", sub_why)
