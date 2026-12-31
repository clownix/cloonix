#!/usr/bin/env python3
# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""check_apply - a lab as a file, with no net: the lines wanted for each file,
those of a net that has a part of it, nothing twice, each mistake with its
line, the files of containerlab, dump lab read again as the net it came from.

    ./check_apply.py            exit 0 when all is as wanted
"""
import contextlib
import glob
import io
import os
import re
import shutil
import sys
import tarfile
import tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "cloonix"))
import cloonix_apply as AP
import cloonix_client as CL

CUCU = {"cloonix_ip": "10.7.7.1", "cloonix_port": "45211",
        "cloonix_passwd": "x", "c2c_udp_ip": "10.7.7.1",
        "c2c_udp_port_low": "1", "c2c_udp_port_high": "9"}
AP.load(CL, ("127.0.0.1", 1, "x", "nemo"),
        {"nemo": dict(CUCU, cloonix_ip="127.0.0.1"), "cucu": CUCU})
bad = []


def flat(thing):
    """The lines and what is told of a plan as one list."""
    return thing[0] + ["told " + one for one in thing[1]] \
        if isinstance(thing, tuple) else thing


def check(name, got, want):
    got, want = flat(got), flat(want)
    if got != want:
        bad.append(name)
        print("BAD %s" % name)
        for one in sorted(set(got) - set(want)):
            print("    not wanted : %s" % one)
        for one in sorted(set(want) - set(got)):
            print("    missing    : %s" % one)
        if set(got) == set(want):
            print("    another order:\n        %s" % "\n        ".join(got))


def read(text, files=()):
    """The Lab of a text in the current directory, or its mistakes."""
    for one in ("r1", "r2"):
        shutil.rmtree(one, ignore_errors=True)
    for path, inside in dict(files).items():
        if os.path.dirname(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(inside)
    with open("lab.yml", "w") as f:
        f.write(text)
    said = io.StringIO()
    try:
        with contextlib.redirect_stderr(said):
            return AP.read("lab.yml")
    except SystemExit:
        return [one[len("lab.yml:"):] for one in said.getvalue().splitlines()
                if one.startswith("lab.yml:")]


def plan(lab, net=(), said=(), only=False):
    """(the lines to do, what is told)"""
    if isinstance(lab, list):
        return ["a mistake: " + one for one in lab], []
    got = AP.Plan(lab, ["cloonix cli nemo " + one for one in net],
                  dict(said), only)
    return [AP.shlex.join(w) for w in got.lines()], got.told


def lines(text):
    return [one.strip() for one in text.strip().splitlines()]


def said(sets=(), stamp=None):
    """What a machine answers, its addresses and its stamp."""
    got = AP.Said("")
    got.sets, got.stamp = dict(sets), stamp or {}
    return got


# --- the file of the user book ---

SITES = """\
name: two_sites
about: two offices joined by a slow line

defaults:
    image: frr_trixie

nodes:
    pc1:
    r1: {run: /usr/lib/frr/frrinit.sh start}     # its frr.conf in r1/
    r2: {run: /usr/lib/frr/frrinit.sh start}
    srv: {kvm: trixie.qcow2, ram: 2048, cpu: 2}

links:
    office1: [pc1 10.0.1.10/24 gw 10.0.1.1, r1 10.0.1.1/24]
    wan:     [r1 10.0.0.1/30, r2 10.0.0.2/30, delay=20 A2B rate=1250]
    office2: [r2 10.0.2.1/24, srv 10.0.2.10/24 gw 10.0.2.1, internet]

items:
    internet: nat publish=8080:80

tests:
    - pc1  ping -c 1 -W 1 10.0.2.10  within 60
    - r1   vtysh -c "show ip route"  says "O.*10.0.2.0"
"""
FRR = {"r1/etc/frr/frr.conf": "hostname r1\n", "r1/note.txt": "a note\n",
       "r2/etc/frr/frr.conf": "hostname r2\n"}
SERVER = lines("""
    add cnt pc1 eth=1 frr_trixie
    add cnt r1 eth=2 frr_trixie
    add cnt r2 eth=2 frr_trixie
    add kvm srv ram=2048 cpu=2 eth=1 trixie.qcow2
    add nat internet publish=8080:80
    add a2b wan
    plug pc1 eth0 office1
    plug r1 eth0 office1
    plug wan A wan_a
    plug wan B wan_b
    plug r1 eth1 wan_a
    plug r2 eth0 wan_b
    plug r2 eth1 office2
    plug srv eth0 office2
    plug internet office2
    cnf wan A2B delay=20
    cnf wan B2A delay=20
    cnf wan A2B rate=1250
""")
GUESTS = lines("""
    cnf pc1 eth0 ip=10.0.1.10/24 gw=10.0.1.1
    scp -r r1/etc r1:/
    scp r1/note.txt r1:/note.txt
    cnf r1 eth0 ip=10.0.1.1/24
    cnf r1 eth1 ip=10.0.0.1/30
    ssh r1 '/usr/lib/frr/frrinit.sh start'
    scp -r r2/etc r2:/
    cnf r2 eth0 ip=10.0.0.2/30
    cnf r2 eth1 ip=10.0.2.1/24
    ssh r2 '/usr/lib/frr/frrinit.sh start'
    cnf srv eth0 ip=10.0.2.10/24 gw=10.0.2.1
""")
RUN = ["/usr/lib/frr/frrinit.sh start"]


def sites_said(lab):
    return {"pc1": said({"eth0": ["10.0.1.10/24", "10.0.1.1"]}),
            "r1": said({"eth0": ["10.0.1.1/24"], "eth1": ["10.0.0.1/30"]},
                       {"made": lab.nodes["r1"].made(), "run": RUN}),
            "r2": said({"eth0": ["10.0.0.2/30"], "eth1": ["10.0.2.1/24"]},
                       {"made": lab.nodes["r2"].made(), "run": RUN}),
            "srv": said({"eth0": ["10.0.2.10/24", "10.0.2.1"]})}


def sites():
    lab = read(SITES, FRR)
    check("an empty net", plan(lab)[0],
          SERVER + ["wait pc1 r1 r2 srv"] + GUESTS)
    now = sites_said(lab)
    check("applied twice", plan(lab, SERVER, now), ([], []))
    check("a machine that says nothing", plan(lab, SERVER, dict(
        now, pc1=said()))[0], GUESTS[:1])

    # what a hand has changed since
    def but(*gone, more=()):
        return [one for one in SERVER if one not in gone] + list(more)

    for name, net, want in (
            ("a cable elsewhere", but("plug pc1 eth0 office1", more=[
                "plug pc1 eth0 office2"]),
             ["plug pc1 eth0 office1", GUESTS[0]]),
            ("a cable too many", but(more=["plug r1 eth3 l"]),
             ["unplug r1 eth3"]),
            ("a cable missing", but("plug internet office2"),
             ["plug internet office2"]),
            ("a cable cut", but(more=["cnf pc1 eth0 link=down"]),
             ["cnf pc1 eth0 link=up"]),
            ("a setting too many", but(more=["cnf wan B2A loss=100"]),
             ["cnf wan B2A loss=0"]),
            ("a profile", but(more=["cnf wan B2A profile=/tmp/a"]),
             ["cnf wan B2A profile=off"]),
            ("an address replaced", but(more=[
                "cnf wan B2A replace_ipsrc 1.1.1.1 with 2.2.2.2"]),
             ["cnf wan B2A unreplace_ipsrc"]),
            ("a stp", but(more=["cnf office2 stp=on"]),
             ["cnf office2 stp=off"]),
            ("a cap", but(more=["cnf pc1 cpu=50 ram=0"]), ["cnf pc1 cpu=0"]),
            ("another setting", but("cnf wan A2B delay=20", more=[
                "cnf wan A2B delay=50"]), ["cnf wan A2B delay=20"]),
            ("left alone", but(more=["cnf pc1 eth0 sniff=on",
                                     "cnf pc1 x=10 y=20"]), []),
            ("other ports", but("add nat internet publish=8080:80", more=[
                "add nat internet publish=9090:90 publish=53:53/udp"]),
             ["cnf internet publish=8080:80"])):
        check(name, plan(lab, net, now), (want, []))
    check("an item too many", plan(lab, but(more=["add tap t1"]), now),
          ([], ["not in lab.yml, left as they are: t1; --only deletes them"]))
    check("--only", plan(lab, but(more=["add tap t1"]), now, True),
          (["del t1"], []))
    check("a nat in the place of another", plan(lab, [
        one.replace("internet", "other") for one in SERVER], now, True)[0],
        ["del other", "add nat internet publish=8080:80",
         "plug internet office2"] + [one for one in GUESTS
                                     if "ip=10.0.2." in one])
    check("a machine of another size", plan(lab, but(
        "add cnt pc1 eth=1 frr_trixie", more=["add cnt pc1 eth=2 trixie"]),
        now), (["del pc1", "add cnt pc1 eth=1 frr_trixie",
                "plug pc1 eth0 office1", "wait pc1", GUESTS[0]],
               ["pc1 is made again: eth=2 trixie, eth=1 frr_trixie in the "
                "file"]))
    fast = read(SITES.replace(", delay=20 A2B rate=1250", ""), FRR)
    check("the delay taken out of a link", plan(fast, SERVER, now),
          ["del wan", "plug r1 eth1 wan", "plug r2 eth0 wan"] + [
              one for one in GUESTS if "10.0.0." in one])
    lab = read(SITES, FRR)
    check("a delay put on a link", plan(lab, [
        one for one in SERVER if " wan" not in one] + [
        "plug r1 eth1 wan", "plug r2 eth0 wan"], now),
        ["unplug r1 eth1", "unplug r2 eth0"] + [
            one for one in SERVER if " wan" in one])
    check("a queue of its own", plan(lab, but(more=["cnf wan A2B qsize=9"]),
                                     now)[0],
          ["del wan"] + [one for one in SERVER if " wan " in one + " "])
    with open("r1/note.txt", "a") as f:
        f.write("changed\n")
    again = plan(lab, SERVER, now)
    check("a file changed", again[1],
          ["r1 is made again: its files or its run have changed"])
    check("the lines of a file changed", again[0], ["del r1"] + [
        one for one in SERVER if " r1 " in one] + ["wait r1"] +
        [one for one in GUESTS if " r1 " in one or "r1:" in one])
    check("the tests", [t[0] for t in lab.tests], [22, 23])
    # of a file before this one, that gave it no file and no run
    check("an address of another file", plan(lab, SERVER, dict(now, r1=said(
        {"eth0": ["10.0.1.1/24"], "eth2": ["10.0.9.1/24"]})))[1],
          ["r1 is made again: it has 10.0.9.1/24, of another file"])
    check("its files not put yet", plan(lab, SERVER, dict(now, r1=said(
        {"eth0": ["10.0.9.1/24"]})))[1], [])
    # a machine of that name in another lab, with files there and none here
    bare = read("nodes: {r1: {image: frr_trixie, run: true}}\n")
    for run, want in ((RUN, "r1 is made again: its files or its run have "
                            "changed"), (["true"], "r1: its files are not "
                                         "beside lab.yml, left as it is")):
        check("files of another lab", plan(bare, ["add cnt r1 frr_trixie"], {
            "r1": said({}, {"made": "x", "run": run, "files": ["/a"]})})[1],
              [want])


# --- the other words of the format ---

WORDS = r"""
addresses: 10.9.0.0/16
nodes:
  pc1: {at: -100 50, env: {DEBUG: 1, "WHO": 'me'}}
  pc2: trixie.qcow2
  web: docker:nginx:1.27
  r1:
    image: "trixie"
    eth: 4
    ram: 512
    add: --persistent mac_addr=eth0:02:00:00:00:00:01
    run:
    - sysctl -w net.ipv4.ip_forward=1
    - |
      for i in 1 2; do
        echo "$i: # is no comment"
      done
  w1:
  w2: {image: wifi_trixie}
links:
  lan1: [pc1, r1,
         pc2]
  lan2:
    - web
    - r1 eth2
  lan3: [r1 192.168.1.1/24 2001:db8::1/64, w1 192.168.1.2/24 2001:db8::2/64 gw 2001:db8::1]
  out: [w1, internet]
  air1: [w1 wlan0 10.8.0.1/24, w2 wlan1 10.8.0.2/24]
  far: [sky gw1, dish B]
items:
  internet: nat
  sky: sat gateways=1 terminals=2
  dish: a2b
  to_cucu: c2c cucu
cnf:
  - w1 note="hello: you"
  - cloonix cli nemo cnf lan1 stp=on
  - map lat=48.1 lon=-1.6
"""
WORDS_LINES = lines(r"""
    add cnt pc1 eth=1 trixie startup_env=DEBUG=1,WHO=me
    add kvm pc2 eth=1 trixie.qcow2
    add cnt web eth=1 nginx_1.27
    add cnt r1 eth=4 trixie --persistent mac_addr=eth0:02:00:00:00:00:01
    add cnt w1 eth=2 trixie wlan=1
    add cnt w2 eth=0 wifi_trixie wlan=2
    add nat internet
    add sat sky gateways=1 terminals=2
    add a2b dish
    add c2c to_cucu cucu
    plug pc1 eth0 lan1
    plug r1 eth0 lan1
    plug pc2 eth0 lan1
    plug web eth0 lan2
    plug r1 eth2 lan2
    plug r1 eth3 lan3
    plug w1 eth0 lan3
    plug w1 eth1 out
    plug internet out
    plug w1 wlan0 air1
    plug w2 wlan1 air1
    plug sky gw1 far
    plug dish B far
    cnf pc1 x=-100 y=50
    cnf r1 ram=512
    cnf w1 'note=hello: you'
    cnf lan1 stp=on
    cnf map lat=48.1 lon=-1.6
    wait pc1 pc2 web r1 w1 w2
    cnf pc1 eth0 ip=10.9.0.1/24 gw=10.9.0.2
    cnf pc2 eth0 ip=10.9.0.3/24 gw=10.9.0.2
    cnf web eth0 ip=10.9.1.1/24 gw=10.9.1.2
    cnf r1 eth0 ip=10.9.0.2/24
    cnf r1 eth2 ip=10.9.1.2/24
    cnf r1 eth3 ip=192.168.1.1/24
    cnf r1 eth3 ip=2001:db8::1/64
    ssh r1 'sysctl -w net.ipv4.ip_forward=1'
""") + ["ssh r1 'for i in 1 2; do\n  echo \"$i: # is no comment\"\ndone'"] + \
    lines("""
    cnf w1 eth0 ip=192.168.1.2/24
    cnf w1 eth0 ip=2001:db8::2/64 gw=2001:db8::1
    cnf w1 wlan0 ip=10.8.0.1/24
    cnf w2 wlan1 ip=10.8.0.2/24
""")

# --- an address by dhcp ---

HOME = """\
nodes:
  a:
  b:
items: {n: nat}
links:
  l1: [a dhcp, b dhcp gw 10.117.0.2, n]
"""
HOME_NET = lines("""
    add cnt a eth=1 trixie
    add cnt b eth=1 trixie
    add nat n
    plug a eth0 l1
    plug b eth0 l1
    plug n l1
""")


def by_dhcp():
    lab = read(HOME)
    check("dhcp in a link", plan(lab), HOME_NET + [
        "wait a b", "cnf a eth0 ip=dhcp",
        "cnf b eth0 ip=dhcp gw=10.117.0.2"])
    check("an address got, one of another file", plan(lab, HOME_NET, {
        "a": said({"eth0": ["10.117.0.10/24", "10.117.0.1"]},
                  {"made": lab.nodes["a"].made(),
                   "dhcp": {"eth0": "10.117.0.10/24"}}),
        "b": said({"eth0": ["10.0.0.1/24"]})}),
        ["cnf b eth0 ip=dhcp gw=10.117.0.2"])


# --- the mistakes, each with its line ---

TWO = "nodes: {pc1: , r1: {eth: 2}}\n"
MISTAKES = (
    ("nodes:\n  pc1: {image: trixie eth: 2}\n", "2: the image of pc1 is one "
     "word, not trixie eth: 2: a comma or a colon is missing"),
    ("nodes:\n  pc1:\n    image trixie\n", "3: the image of pc1 is one word, "
     "not image trixie: a comma or a colon is missing"),
    ("nodes:\n  pc1: {image: trixie\nlinks:\n", "2: its { is not closed"),
    ("nodes:\n  pc1: {, image: trixie}\n", "2: nothing before a comma"),
    ("nodes:\n  pc1: {eth: two}\n", "2: eth: the number of its interfaces, "
     "not two"),
    ("nodes:\n  pc1:\n    image: trixie\n   eth: 2\n",
     "4: not lined up with the lines above it"),
    ("nodes:\n  pc1: {image: [a, b]}\n", "2: image: one text wanted"),
    ("nodes:\n  pc1: {add: --persistent\"}\n", "2: --persistent\": no closing "
     "quotation"),
    (TWO + "links:\n  l1: [pc1 10.0.0.1/24 gw, r1]\n", "3: pc1 10.0.0.1/24 "
     "gw: an address after gw"),
    (TWO + "links:\n  l1: [pc1, r1 A]\n", "3: r1 A: a machine has eth0, eth1 "
     "or wlan0"),
    (TWO + "links:\n  pc1: [pc1, r1]\n", "3: pc1 is a node or an item too"),
    (TWO + "items:\n  net:\n", "3: net: what is typed after add, as nat or "
     "a2b"),
    (TWO + "items:\n  net: tap\nlinks:\n  l1: [pc1, net 10.0.0.1/24]\n",
     "5: net 10.0.0.1/24: 10.0.0.1/24 is for a machine"),
    (TWO + "items:\n  pc1: nat\n", "1: pc1 is an item too"),
    (TWO + "cnf:\n  - pc1 eth0 cpu=10\n", "3: an interface is named for ip="),
    (TWO + "cnf:\n  - pc1 eth0 note=x\n", "3: note= comes alone, right "),
    ("pc1:\n  image: trixie\n", "1: pc1 is not a word of a lab; they are: "
     "name about defaults addresses nodes links items cnf tests try"),
    ("nodes:\n  pc1:\n  pc1:\n", "3: pc1 is there twice, first line 2"),
    ("nodes:\n\tpc1:\n", "2: a tab at its beginning, spaces are wanted"),
    ("nodes:\n    pc1:\n  pc2:\n",
     "3: not lined up with the lines above it"),
    ("nodes:\n  pc1:\nlinks:\n  l1: [pc1,\n  l2: x\n",
     "4: its [ is not closed"),
    ("nodes:\n  pc1: {run: echo a, b}\n",
     "2: a name and its colon wanted at b}; a text with a comma goes between "
     "quotes"),
    ("nodes:\n  pc1\n", "2: nodes: names wanted, each with its colon, as "
     "pc1:"),
    ("name:t\nnodes:\n  a:\n", "1: a space is wanted after the colon of "
     "name:t"),
    ("nodes:\n  a:\nlinks:\n  l1:[a]\n  l2: [a]\n", "4: a space is wanted "
     "after the colon of l1:[a]"),
    ("nodes:\n  a:\nlinks:\n  - l1: [a]\n", "4: links: names wanted, each with "
     "its colon and no dash, as lan1:"),
    ("nodes:\npc1:\nlinks:\n  l1: [pc1]\n", "2: pc1: some spaces are wanted "
     "before it, it is one of nodes:"),
    ("name: t\n", "1: no machine in it: a line nodes:, then pc1: under it"),
    ("nodes: !all\n", "1: the ! of yaml is not read here"),
    ("nodes: *all\n", "1: *all: no &all above it"),
    ("nodes: &all {a: *all}\n", "1: *all: no &all above it"),
    ("nodes:\n  a: &x {cpu: 1}\n  b: *x cpu\n", "3: cpu is not read after *x"),
    ("nodes:\n  a: &x cpu: 1\n", "2: cpu: 1 is not read after &x"),
    ("nodes:\n  a: &x trixie\n  b: {<<: *x}\n", "2: <<: names wanted"),
    ("name: &a [x, x, x, x, x, x, x, x, x, x]\n" + "".join(
        "l%d: &%s [%s]\n" % (n, new, ", ".join(["*" + old] * 10))
        for n, (old, new) in enumerate(zip("abcdefgh", "bcdefghi"))),
     "5: *d: more than 100000 values in the file"),
    ("name: t\ntry:\n  - outge a 10.0.0.1 cut a eth0\n",
     "3: outge is no verb of cloonix cli, outage meant?"),
    ("node:\n  pc1:\n",
     "1: node is not a word of a lab, nodes meant?; they are: "
     + " ".join(AP.TOP_KEYS)),
    ("nodes:\n  pc1: {imag: trixie}\n",
     "2: imag is not a word of a node, image meant?; they are: "
     + " ".join(AP.NODE_KEYS)),
    ("nodes:\n  router1:\nlinks:\n  l1: [router2, router1]\n",
     "4: router2 is no node and no item of the file, router1 meant?"),
    ("nodes:\n  a/b:\n", "2: a/b cannot be a name: letters, digits, _ - . "
     "and 63 of them at most, not all, bulk, cloonix, lan nor map"),
    ("nodes:\n  a:\nlinks:\n  lan: [a]\n", "4: lan cannot be a name: "),
    ("nodes:\n  a:\n  b:\nlinks:\n  l1:\n    - a 10.0.0.1/24\n"
     "    - b 10.0.0.1/24\n", "3: 10.0.0.1 is the address of a and of b"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1]\n",
     "4: 10.0.0.1 of a: has no mask, as 10.0.0.1/24"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.0/24]\n",
     "4: 10.0.0.0/24 of a: is the network, not a machine of it, as "
     "10.0.0.1/24"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.300/24]\n",
     "4: 10.0.0.300/24 of a: is not an address with its mask, as "
     "10.0.0.1/24"),
    ("nodes:\n  a:\nlinks:\n  l1: [a dhpc]\n", "4: dhpc of a: is not an "
     "address with its mask, as 10.0.0.1/24, dhcp meant?"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1/24 dhcp]\n",
     "4: eth0 of a has two of that kind, 10.0.0.1/24 and dhcp: one here, the "
     "other by its run"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1/24 gw 10.0.1.1]\n",
     "2: the gw 10.0.1.1 of a is not in the network of its eth0, "
     "10.0.0.0/24"),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1/24 10.0.0.2/24]\n",
     "4: eth0 of a has two of that kind, 10.0.0.1/24 and 10.0.0.2/24: one "
     "here, the other by its run"),
    ("nodes:\n  a:\nlinks:\n  l1: [a eth0]\n  l2: [a eth0]\n",
     "5: eth0 of a is on two links"),
    ("nodes:\n  a:\n  b:\n  c:\nlinks:\n  l1: [a, b, c, delay=10]\n",
     "6: l1: a link with delay=10 has two ends, it has 3; a lan of more, "
     "with an a2b of items: before it"),
    ("nodes:\n  a:\n  b:\nlinks:\n  l1: [a, b, delai=10]\n",
     "5: delai=10 is no setting of a link, delay meant?; they are: delay "),
    ("nodes:\n  a:\nitems:\n  n: natt\n",
     "4: n: natt is no item, nat meant?; they are: tap nat a2b sat lte nr bt "
     "c2c phy"),
    ("nodes:\n  a:\nitems:\n  n: nat publish=80\n",
     "4: publish=80: expected [address:]hostport:guestport, the way"),
    ("nodes:\n  a:\nitems:\n  s: sat gateways=1 terminals=1\nlinks:\n"
     "  l: [a, s]\n", "6: s: its interface too, as s gw1"),
    ("nodes:\n  a:\ncnf:\n  - a speed=3\n", "4: cnf a speed=3: a setting of "
     "map or ue1, that comes before it"),
    ("nodes:\n  pc1:\ntests:\n  - pc true\n",
     "4: pc is no node of the file, pc1 meant?"),
    ("nodes:\n  a:\ntests:\n  - a true within\n",
     "4: within wants a value: a true within"),
    ("nodes:\n  a:\ntests:\n  - {a: true}\n",
     "4: tests: a line of text wanted, between quotes when it holds a colon "
     "and a space"),
    # it would set the title of the terminal, or more
    ("name: x\nabout: a\033]0;b\007\nnodes:\n  a:\n",
     "2: a control character, '\\x1b'"),
    ("nodes:\n  a: {at: here}\n",
     "2: at: its place on the canvas, as at: 100 -50"),
    ("nodes:\n  a: {env: {A: x y}}\n",
     "2: env of a: no space and no comma in A=x y"),
    ("nodes:\n  a: {kvm: t.qcow2, add: --no_qemu_ga, run: ls}\n",
     "2: a: with --no_qemu_ga nothing in it answers, no address, no file and "
     "no run can be given"),
    ("addresses: 10.0.0.0/25\nnodes:\n  a:\n",
     "1: addresses: a network of 24 bits or less, as 10.0.0.0/16"),
    ("nodes:\n  a: {ram: lots, kvm: t.qcow2}\n",
     "2: ram=lots: megabytes, or a number followed by M or G"),
)


def anchors():
    """& * and << give what the same lines written out give."""
    short = read("""\
nodes:
  r1: &router
    image: frr_trixie
    env: {A: &a b}
    run:
      - sysctl -qw net.ipv4.ip_forward=1
  r2: *router
  r3: {<<: *router, env: {C: *a}}
  r4:
    <<: [*router, {cpu: 2}]
    image: &t trixie
  p: *t
links:
  l1: &ends [r1, r2]
  l2: *ends
""")
    whole = read("""\
nodes:
  r1: {image: frr_trixie, env: {A: b}, run: [sysctl -qw net.ipv4.ip_forward=1]}
  r2: {image: frr_trixie, env: {A: b}, run: [sysctl -qw net.ipv4.ip_forward=1]}
  r3: {image: frr_trixie, env: {C: b}, run: [sysctl -qw net.ipv4.ip_forward=1]}
  r4: {image: trixie, cpu: 2, env: {A: b}, run: [sysctl -qw net.ipv4.ip_forward=1]}
  p: trixie
links:
  l1: [r1, r2]
  l2: [r1, r2]
""")
    check("the anchors of yaml", plan(short), plan(whole))


def two_homes():
    """The same address on two links is told, not refused."""
    lab = read("nodes:\n  a:\n  b:\nlinks:\n  l1: [a 10.0.0.1/24]\n"
               "  l2: [b 10.0.0.1/24]\n")
    check("the same address behind two boxes", lab.told,
          ["on two links, the same address: 10.0.0.1 of a and of b"])


def default_image():
    """The common image is not that of a router, unless it is one of frr."""
    lab = """\
defaults: {image: %s}
nodes:
  pc1:
  r1: {frr: ospfd}
  r2: {frr: ospfd, image: mine}
"""
    for common, router in (("nft_trixie", "frr_trixie"),
                           ("my_frr", "my_frr")):
        check("frr beside a common image %s" % common,
              [w for w in plan(read(lab % common))[0] if w[:3] == "add"],
              ["add cnt pc1 eth=0 " + common, "add cnt r1 eth=0 " + router,
               "add cnt r2 eth=0 mine"])


# what is meant is taken: a wrong habit, the lines it is the same as
MEANT = (
    ("\ufeffnodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1/24 gw 10.0.0.9]\n",
     "the mark of a windows editor"),
    ("nodes:\n  a:\nlinks:\n  l1: [a ip=10.0.0.1/24 gw=10.0.0.9]\n",
     "ip= and gw="),
    ("nodes:\n  a:\nlinks:\n  l1: [a 10.0.0.1/24 gw 10.0.0.9/24]\n",
     "a gateway with a mask"),
    ("nodes:\n  a:\nlinks:\n  l1: ['a:eth0 10.0.0.1/24 gw 10.0.0.9']\n",
     "a:eth0, of containerlab"))


def meant():
    want = plan(read(MEANT[0][0][1:]))[0]
    for text, what in MEANT:
        got = read(text)
        check("taken as it is meant: " + what, got if isinstance(got, list)
              else plan(got)[0], want)
    want = plan(read("nodes:\n  a:\nitems:\n  n: nat publish=1:2\nlinks:\n"
                     "  l1: [a dhcp, n]\n"))[0]
    for one in ("nat publish=1:2", "{kind: nat publish=1:2}"):
        got = read("nodes:\n  a:\n  n: %s\nlinks:\n  l1: [a dhcp, n]\n" % one)
        check("a nat among the nodes: " + one, got if isinstance(got, list)
              else plan(got)[0], want)
    check("within 5s", AP.LAB.check_of("a true within 5s")[3], {"within": 5.0})


def mistakes():
    for text, want in MISTAKES:
        got = read(text)
        if not isinstance(got, list):
            got = ["read with no mistake"]
        got = [one if not one.startswith(want) else want for one in got]
        # the line of the yaml that python or the client words is cut there
        check("a mistake, %s" % want[:50], sorted(set(got)), [want])
    check("two networks on a link", plan(read(
        TWO + "links:\n  a: [pc1 10.0.0.1/24, r1 10.0.9.1/24]\n"))[1],
        ["on one link, in two networks: pc1 in 10.0.0.0/24, r1 in "
         "10.0.9.0/24"])
    many = read("nodes:\n  a: {ran: 1}\n  b: {ran: 1}\nlinks:\n  l: [c]\n")
    check("all the mistakes at once", [one[:2] for one in many],
          ["2:", "3:", "5:"])


# --- the files of containerlab ---

CLAB = """\
name: clos
mgmt: {network: x}
topology:
  kinds:
    linux: {image: 'alpine:${ALPINE_OF_CHECK:=3.20}'}
  groups:
    routers: {kind: frr, daemons: [ospfd]}
  nodes:
    srl: {kind: nokia_srlinux, image: ghcr.io/nokia/srlinux, type: ixrd3}
    r1:
      group: routers
      image: quay.io/frrouting/frr:10.7
      startup-config: r1/frr.conf
    pc1:
      kind: linux
      binds: ["daemons:/etc/daemons:ro"]
      env: {A: b}
      exec:
        - ip addr add 10.0.0.2/24 dev eth1
    br: {kind: bridge}
  links:
    - endpoints: ["srl:e1-1", "r1:eth1"]
    - endpoints: ["srl:ethernet-1/2", "br:eth1"]
    - endpoints: ["pc1:eth1", "br:eth2"]
    - type: veth
      endpoints:
        - {node: pc1, interface: eth2}
        - node: r1
          interface: eth2
      ipv4: [10.1.0.1/30, 10.1.0.2/30]
"""


def beyond():
    """What a lab made by another takes of this machine is told."""
    lab = read("nodes:\n  r1:\n    add: vmount=/etc:/x,in:/y\n  r2:\n",
               {"r1/ok": "x\n", "in/f": "y\n"})
    check("a directory of the host asked by a lab", lab.told,
          ["r1 is given /etc of this machine"])
    os.symlink("/etc/passwd", "r1/key")
    lab = AP.read("lab.yml")
    check("a file of the host behind a link of a lab", lab.told,
          ["r1 is given /etc, /etc/passwd of this machine"])


def clab():
    lab = read(CLAB, {"r1/frr.conf": "x\n", "daemons": "y\n"})
    here = os.path.join(os.path.realpath("."), "daemons")
    check("a file of containerlab", plan(lab), (lines(r"""
        add cnt srl eth=2 srlinux
        add cnt r1 eth=3 frr_10.7
        add cnt pc1 eth=3 alpine_3.20 startup_env=A=b vmount=%s:/etc/daemons
        plug srl eth0 srl-r1
        plug r1 eth1 srl-r1
        plug srl eth1 br
        plug pc1 eth1 br
        plug pc1 eth2 pc1-r1
        plug r1 eth2 pc1-r1
        wait srl r1 pc1
        scp r1/frr.conf r1:/etc/frr/frr.conf
        cnf r1 eth2 ip=10.1.0.2/30
        """ % here) + ["ssh r1 " + AP.shlex.quote(
            AP.frr_run(["ospfd"]))] + lines("""
        cnf pc1 eth2 ip=10.1.0.1/30
        ssh pc1 'ip addr add 10.0.0.2/24 dev eth1'
        """), ["lab.yml: not used here: type"]))
    check("a kind with no image", read(
        "topology:\n  nodes:\n    x: {kind: cisco_xrv}\n"),
        ["3: x: its kind cisco_xrv has no image for cloonix; read are: linux "
         "frr bridge nokia_srlinux srl arista_ceos ceos"])


# --- dump lab ---

def dump():
    """The text of a net, read again, asks nothing of this net."""
    words = read(WORDS)
    lab = read(SITES, FRR)
    now = sites_said(lab)
    for name, net, has, files in (
            ("the two sites", SERVER, now, FRR),
            ("the other words",
             [one for one in WORDS_LINES if one.split()[0] in
              ("add", "plug", "cnf") and "ip=" not in one],
             {"w1": said({"eth0": ["192.168.1.2/24", "2001:db8::2/64"],
                          "wlan0": ["10.8.0.1/24"]}),
              "r1": said(stamp={"made": words.nodes["r1"].made(),
                                "run": words.nodes["r1"].run}),
              "pc1": said()}, ())):
        text = AP.lab_text("nemo", ["cloonix cli nemo " + n for n in net], has)
        again = read(text, files)
        check("dump lab of " + name, plan(again, net, has), ([], []))
        if again != [] and plan(again, net, has)[0]:
            print(text)
        if net is SERVER:
            check("its links in the order of the eths, none named", [
                l for l in text.splitlines() if ": [" in l and "eth" in l],
                [])
    with contextlib.redirect_stderr(io.StringIO()) as told:
        text = AP.lab_text("nemo", ["# cloonix cli cucu add c2c far nemo",
                                    "cloonix cli nemo add cnt a eth=1 trixie",
                                    "cloonix cli nemo plug a eth0 l",
                                    "cloonix cli nemo plug far l"], {})
    check("the far end of a c2c", [text.count("far"), told.getvalue()],
          [0, "cloonix: made by another net, not in the file: far\n"])
    check("a link with a delay is one line", [
        one.strip() for one in AP.lab_text("nemo", [
            # the server says the last made first
            "cloonix cli nemo " + n for n in SERVER[5::-1] + SERVER[6:]],
            now).splitlines()
        if "wan" in one], ["wan: [r1 10.0.0.1/30, r2 10.0.0.2/30, delay=20 "
                           "A2B rate=1250]"])


def packed():
    """A lab in one file: its directory in a tar, a text by a pipe, and what
    a tar must not hold."""
    def lab(path, data=None):
        said, keep = io.StringIO(), sys.stdin
        if data is not None:
            sys.stdin = io.TextIOWrapper(io.BytesIO(data))
        try:
            with contextlib.redirect_stderr(said), AP.lab_at(path) as got:
                return [got.path, got.name] + sorted(got.nodes) + \
                    [there for _, there in got.nodes["r1"].puts] \
                    if "r1" in got.nodes else [got.path, got.name]
        except SystemExit:
            return said.getvalue().splitlines()[:2]
        finally:
            sys.stdin = keep

    place = os.getcwd()
    read(SITES, FRR)
    want = ["lab.yml", "two_sites", "pc1", "r1", "r2", "srv", "/",
            "/note.txt"]
    with tarfile.open("flat.tar", "w") as t:
        for one in ("lab.yml", "r1", "r2"):
            t.add(one)
    with tarfile.open("deep.tar.gz", "w:gz") as t:
        t.add("lab.yml", "sites/lab.yml")
        t.add("r1", "sites/r1")
    check("a tar of a lab", lab("flat.tar"), want)
    check("a tar of its directory", lab("deep.tar.gz"), want)
    check("a directory", lab("."), ["./lab.yml"] + want[1:])
    with open("deep.tar.gz", "rb") as f:
        data = f.read()
    check("a tar by a pipe", lab("-", data), want)
    check("a text by a pipe", lab("-", SITES.encode())[:2], want[:2])
    for name, member in (("../out", None), ("/abs", None), ("ln", "/etc")):
        with tarfile.open("bad.tar", "w") as t:
            one = tarfile.TarInfo(name)
            if member:
                one.type, one.linkname = tarfile.SYMTYPE, member
            t.addfile(one)
        check("a tar that holds %s" % name, lab("bad.tar"),
              ["cloonix: bad.tar cannot be read",
               "  reason: %s: a link, or out of it" % name])
    with open("cut.tar.gz", "wb") as f:
        f.write(data[:len(data) // 2])
    check("a tar cut", lab("cut.tar.gz")[:1],
          ["cloonix: cut.tar.gz cannot be read"])
    with tarfile.open("none.tar", "w") as t:
        t.add("r1")
    check("a tar with no lab.yml", lab("none.tar")[:1],
          ["cloonix: no lab.yml in ."])
    check("our directory after all of them", [os.getcwd()], [place])


def routers():
    """frr: is a router whose FRR is up, and comes back as such a line."""
    lab = read("name: t\nnodes:\n    r: {frr: ospfd bfdd}\n    b: {frr: bgpd, "
               "image: other, run: ls}\n    p:\n")
    run = AP.frr_run(["ospfd", "bfdd"])
    check("frr: is an image and a run", [
        (n.name, str(n.asked), n.run) for n in lab.nodes.values()], [
        ("r", "frr_trixie", [run]),
        ("b", "other", [AP.frr_run(["bgpd"]), "ls"]), ("p", "trixie", [])])
    check("the daemons of a run", [AP.frr_of(run), AP.frr_of("ls")],
          ["ospfd bfdd", None])
    node = lab.nodes["r"]
    text = AP.lab_text("nemo", ["cloonix cli nemo add cnt r frr_trixie",
                                "cloonix cli nemo add cnt p trixie"],
                       {"r": said(stamp={"made": node.made(),
                                         "run": node.run}), "p": said()})
    check("dump lab says frr:", [one.strip() for one in text.splitlines()
                                 if "frr:" in one], ["r: {frr: ospfd bfdd}"])


def tries():
    """try: is said when the file is the net, for a shell or for the page."""
    lab = read("name: t\ntry:\n  'one: more': sniff a eth0 icmp\n  \"two\":\n"
               "  - cloonix cli mito cnf a eth0 link=down\n  - dump lab\n")
    alone = read("name: t\ntry: [dump lab, wait all]\n")
    for page, one, want in (
            ("0", lab, "# one: more:\ncloonix cli nemo sniff a eth0 icmp\n"
             "# two:\ncloonix cli nemo cnf a eth0 link=down\n"
             "cloonix cli nemo dump lab\n"),
            ("1", alone, "#story# 1. to try\n#story# cloonix cli nemo dump "
             "lab\n#story# cloonix cli nemo wait all\n")):
        os.environ["CLOONIX_DEMO_STORY"] = page
        with contextlib.redirect_stdout(io.StringIO()) as told:
            AP.to_try(one)
        check("what to try, page %s" % page, told.getvalue(), want)
    del os.environ["CLOONIX_DEMO_STORY"]


# the programs that not all images have, and the package that brings each
PACKAGE = {
    "nft": "nftables", "nc": "netcat-openbsd", "mtr": "mtr-tiny",
    "curl": "curl", "python3": "python3|frr-pythontools", "iperf3": "iperf3",
    "socat": "socat", "conntrack": "conntrack", "ipset": "ipset",
    "ethtool": "ethtool", "busybox": "busybox", "dhcpcd": "dhcpcd-base",
    "dnsmasq": "dnsmasq-base", "vtysh": "frr", "killall": "psmisc",
    "fuser": "psmisc", "tracepath": "iputils-tracepath", "wget": "wget",
    "traceroute": "traceroute", "dig": "bind9-dnsutils",
    "swanctl": "strongswan"}


def typed_in(lab):
    """{machine: all that the lab has done in it}."""
    lines = [str(t) for _, t in lab.tests] + [
        one.removeprefix("ssh ") for _, some in lab.tries for one in some]
    out = {n: "\n".join(node.run + [t for t in lines if t.split()[0] == n])
           for n, node in lab.nodes.items()}
    for name, node in lab.nodes.items():
        for here, there in AP.files_of(node):
            with open(here, encoding="utf-8") as f:
                text = f.read()
            if there == "/answer":
                for guest, line in re.findall(r"^ +(\w+)# (.+)$", text, re.M):
                    out[guest] += "\n" + line
            elif there.endswith(".sh"):
                out[name] += "\n" + text
    return out


def programs(lab):
    """Each program is of a package of the recipe of the image it is run in."""
    lacks = []
    for name, text in typed_in(lab).items():
        image = lab.nodes[name].image
        with open(glob.glob(os.path.join(HERE, "../vm_create/*/cnt_%s.sh" % (
                image)))[0], encoding="utf-8") as f:
            has = " ".join(re.findall("^(?:LIST|EXTRA).*", f.read(), re.M))
        for one, package in PACKAGE.items():
            used = r"(?<![\w/.-])(?<!busybox )%s(?![\w/.-])" % one
            if re.search(used, text) and not re.search(
                    r"(?<![\w-])(%s)(?![\w-])" % package, has):
                lacks.append("%s: no %s in %s" % (name, one, image))
    return lacks


def shipped():
    """The labs that come with cloonix, taken by their name."""
    AP.LABS = os.path.join(HERE, "..", "demos", "labs")
    for name in AP.labs():
        with AP.lab_at(name) as lab:
            check("the lab %s" % name, [lab.name, bool(lab.about),
                                        bool(lab.tests)], [name, True, True])
            there = set(d for d in os.listdir(".") if os.path.isdir(d))
            check("the directories of %s" % name,
                  sorted(there - set(lab.nodes)), [])
            check("the programs of %s" % name, programs(lab), [])
    check("a name that is none of them", [bool(AP.labs())], [True])


def main():
    start = os.getcwd()
    with tempfile.TemporaryDirectory() as place:
        os.chdir(place)
        sites()
        got = read(WORDS)
        check("the other words", plan(got)[0], WORDS_LINES)
        by_dhcp()
        mistakes()
        meant()
        two_homes()
        default_image()
        anchors()
        dump()
        beyond()
        clab()
        packed()
        routers()
        tries()
        os.chdir(start)
    shipped()
    print("check_apply: %s" % ("%d BAD" % len(bad) if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
