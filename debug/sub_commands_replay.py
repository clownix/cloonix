#!/usr/bin/env python3
r"""sub_commands_replay - dump commands is the topology: its lines, run
again on an empty net, give back the same topology, every item and every
setting of every kind.

    ./sub_commands_replay.py [net] [peer]          defaults: nemo mito

  built      on the net erased first: two cnt, one with a radio on an air
             of its own, startup_env= with a space, a $ and quotes,
             three vmount=, a line of 500 characters, mac_addr=, its caps
             (a bundle only: a toy has no cgroup) and a place on the map with gps=on, a power, alt= and
             adsb=rx, the other an aircraft of adsb=<icao> climbing; a kvm,
             --no_reboot and mac_addr=, not waited for (in a toy run a cnt
             of mac_addr=);
             a tap;
             a nat with two published ports; an a2b, settings both ways, a
             rewrite, a profile; a sat of 2 gateways and 2 terminals, its
             settings global and per station, sides cabled, its satellite
             and a terminal captured; an lte of 2 cells, a cell placed, a pdn
             routed, an ue following the cnt on the map, its air and a pdn
             captured; an nr at 15 kHz, a cell in n3, a dn of slice 2, a ue
             of suci b, its air and a dn captured; a c2c to the peer with
             mac_mangle=, captured; a lan
             with stp; the air in env=open with a fading, captured; the map
             moved on the earth; places, angles of an eth, of a wlan and of
             a side, notes with a quote; a phy, a macvlan of TESTITALL_PHY
             or its veth stand-in, cabled on a lan of its own and
             captured, on a bundle only
  replayed   the lines of dump commands kept, del all, the net empty and the
             c2c gone from the peer, every line run again as it is written,
             through a shell parse of its quotes; each must be taken; then
             the net erased once more, and all of them given to one client,
             cloonix -
  compared   dump commands once more: the same lines, none missing, none
             more; the line that differs is printed; no KERR of the
             captures made again, their old ones still going
  air gone   its last radio unplugged, the air goes with its settings:
             dump commands names it no more, env, capture and place

The lines are compared as a set: the order of the items of a kind is the
order of the lists of the server.
"""
import os
import shutil
import tempfile
import time
from sublib import *

R1, R2, RK = "tisubRpC1", "tisubRpC2", "tisubRpK"
RT, RN, RA, RS, RE, RR, RX = ("tisubRpT", "tisubRpN", "tisubRpA",
                              "tisubRpS", "tisubRpE", "tisubRpR", "tisubRpX")
LAN, LAN_B = "tisubRpL", "tisubRpLb"
LAN_G, LAN_S, LAN_P, LAN_U = ("tisubRpLg", "tisubRpLs", "tisubRpLp",
                              "tisubRpLu")
# a macvlan takes the mac of the one guest of its lan: a lan of its own
LAN_M = "tisubRpLm"
AIR = "tisubRpAir"
PHY_IF = phy_name("TESTITALL_PHY")
PHY = PHY_IF + "_1"
# the dn of the nr on a lan of its own: its gateway the address of a pdn
LAN_D = "tisubRpLd"
ITEMS = (R1, R2, RK, RT, RN, RA, RS, RE, RR, RX)
PROFILE = """# 0 ms for 2 s, 80 ms for 2 s
0 delay=0
2 delay=0
2 delay=80
4 delay=80
"""


def lines():
    return [l for l in dump_list().splitlines() if l.strip()]


def replay(line):
    """one line of dump commands, as a shell reads it, through this client"""
    words = subprocess.run(["bash", "-c", "printf '%s\\0' " + line], text=True,
                           capture_output=True).stdout.split("\0")[:-1]
    if words[:3] != ["cloonix", "cli", NET]:
        raise Fail("a line of dump commands that is not a cloonix cli %s "
                   "command: %s" % (NET, line))
    r = cli(*words[3:], ack=60)
    if r.returncode:
        raise Fail("the line of dump commands\n  %s\nis refused when run "
                   "again on the empty net: %s"
                   % (line, (r.stdout + r.stderr).strip()))


def cleanup(phy):
    clean(*(ITEMS + ((PHY,) if phy else ())))
    cli("cnf", "map", *MAP_ORIGIN, quiet=True)
    if in_topo(RX, PEER):
        cli("del", RX, net=PEER, quiet=True)
        wait_topo(RX, False, net=PEER, timeout=60)


def empty(net):
    end = time.time() + 120
    while "(no objects)" not in ti.topo(net):
        if time.time() > end:
            raise Fail("del all left objects on %s:\n%s" % (net, ti.topo(net)))
        time.sleep(0.2)


def build(radio, phy, mount_seen, prof):
    """every kind, every setting"""
    port1, port2 = host_port_free(), host_port_free()
    # what a shell would run or drop when not quoted
    extra = ["startup_env=TI_A=1 TI_B=$HOME`id`'\"",
             "vmount=" + " ".join("%s:/mnt/%s" % (mount_seen, d) for d in
                                  ("rp", "p" * 150, "q" * 150)),
             "mac_addr=eth1:02:5e:12:34:56:01"]
    if radio:
        extra.append("wlan=1")
    add_cnt(R1, "ss", tuple(extra))
    add_cnt(R2, "s")
    if KVM_ROOTFS:
        must(cli("add", "kvm", RK, "ram=1024", "cpu=1", "eth=2", KVM_ROOTFS,
                 "--no_reboot", "mac_addr=eth1:02:5e:12:34:56:02"), "add kvm")
    else:
        print("      %s is a cnt: %s" % (RK, NO_KVM))
        add_cnt(RK, "vv", ("mac_addr=eth1:02:5e:12:34:56:02",))
    must(cli("add", "tap", RT), "add tap")
    must(cli("add", "nat", RN, "publish=%d:80" % port1,
             "publish=%d:53/udp" % port2), "add nat")
    must(cli("add", "a2b", RA), "add a2b")
    must(cli("add", "sat", RS, "gateways=2", "terminals=2"), "add sat")
    must(cli("add", "lte", RE, "enbs=2", "pdns=1", "ues=2"), "add lte")
    must(cli("add", "nr", RR, "gnbs=2", "dns=1", "ues=2"), "add nr")
    must(cli("add", "c2c", RX, PEER), "add c2c")
    end = time.time() + 60
    while not (in_topo(RX, PEER) and ti.c2c_peered(RX, NET)):
        if time.time() > end:
            raise Fail("the c2c is not peered in 60 s\n" + ti.c2c_evidence(RX))
        time.sleep(0.2)

    for args in ((R1, "eth0", LAN), (R2, "eth0", LAN), (RK, "eth0", LAN),
                 (RT, LAN_B), (RN, LAN_B), (R1, "eth1", LAN_B),
                 (RA, "A", LAN), (RA, "B", LAN_B), (RX, LAN),
                 (RS, "gw1", LAN_G), (RS, "st1", LAN_S), (RS, "st2", LAN_B),
                 (RE, "pdn1", LAN_P), (RE, "ue2", LAN_U), (RR, "dn1", LAN_D)):
        must(cli("plug", *args), "plug %s" % " ".join(args))
    if radio:
        must(cli("plug", R1, "wlan0", AIR), "plug the radio onto an air")

    settings = [
        (RK, "eth1", "sniff=on"), (RT, "sniff=on"), (RN, "sniff=on"),
        (RA, "A", "sniff=on"), (RX, "sniff=on"), (RX, "mac_mangle=02:C2:00:00:00:07"),
        (RA, "A2B", "delay=50"), (RA, "A2B", "loss=100"), (RA, "A2B", "jitter=5"),
        (RA, "B2A", "rate=1000"), (RA, "B2A", "qsize=64"),
        (RA, "B2A", "replace_ipdst", "10.9.0.1", "with", "10.9.0.2"),
        (RA, "A2B", "profile=%s" % prof),
        (RS, "topology=mesh"), (RS, "delay=125"), (RS, "st1", "delay=130"),
        (RS, "gw1", "fca=256"), (RS, "st1", "cra=100", "rbdc=2000"),
        (RS, "sniff=on"), (RS, "st2", "sniff=on"),
        (RE, "sched=rr"), (RE, "enb2", "x=600", "y=0"), (RE, "pdn1", "nat=off"),
        (RE, "sniff=on"), (RE, "pdn1", "sniff=on"),
        (RR, "scs=15"), (RR, "gnb1", "band=n3"), (RR, "dn1", "sst=2"),
        (RR, "dn1", "dnn=urllc"), (RR, "ue1", "suci=b"), (RR, "sniff=on"),
        (RR, "dn1", "sniff=on"),
        (LAN, "stp=on"),
        ("map", "lat=48.85", "lon=2.35"),
        (R1, "map", "x=10", "y=20", "alt=40", "power=17", "gps=on",
         "adsb=rx"),
        (R2, "map", "x=500", "y=0", "alt=1200", "climb=5", "adsb=3c6586"),
        (RE, "ue2", "at=%s" % R1),
        (R1, "x=100", "y=-50"), (R1, "eth0", "angle=90"),
        (RA, "B", "angle=270"), (LAN, "x=0", "y=120"),
        (R2, "note=it's the second"), (LAN, "note=the lan"),
    ]
    if radio:
        settings += [(AIR, "env=open", "fading=3"), (AIR, "sniff=on"),
                     (R1, "wlan0", "angle=180"), (AIR, "x=200", "y=200")]
    if not TOY:
        settings.append((R1, "cpu=30", "ram=300"))
    if phy:
        must(cli("add", "phy", PHY_IF, "--macvlan"), "add phy")
        wait_topo(PHY, True)
        must(cli("plug", PHY, LAN_M), "plug the phy")
        settings += [(PHY, "sniff=on"), (PHY, "note=a macvlan")]
    for args in settings:
        must(cli("cnf", *args, ack=60), "cnf %s" % " ".join(args))
    return phy


def same(first, how):
    again = lines()
    missing = sorted(set(first) - set(again))
    more = sorted(set(again) - set(first))
    if missing or more or len(first) != len(again):
        raise Fail("dump commands of the topology made again from its own "
                   "lines, %s, differs:\n  missing:\n    %s\n  more:\n    %s"
                   % (how, "\n    ".join(missing) or "(none)",
                      "\n    ".join(more) or "(none)"))
    print("      del all, the %d lines run again %s: the same %d lines"
          % (len(first), how, len(again)))


def sub_commands_replay():
    radio = module_loaded()
    phy = bool(spare_if("TESTITALL_PHY", "the phy"))
    if TOY:
        print("      (a toy: no cpu= ram= cap, a toy has no cgroup)")
    cleanup(phy)
    erase(NET)
    mount = tempfile.mkdtemp(prefix="sub_replay_", dir=BULK if TOY else None)
    mount_seen = ti.shared_file(os.path.basename(mount))[1]
    tmp = tempfile.mkdtemp(prefix="sub_replay_prof_")
    prof = os.path.join(tmp, "step.prof")
    with open(prof, "w") as f:
        f.write(PROFILE)
    try:
        made_phy = build(radio, phy, mount_seen, prof)
        first = lines()
        print("      %d lines of dump commands for %d items of every kind"
              % (len(first), len(ITEMS) + (1 if made_phy else 0)))
        mark = ti.syslog_mark()
        must(cli("del", "all"), "del all")
        empty(NET)
        wait_topo(RX, False, net=PEER, timeout=60)
        for line in first:
            replay(line)
        same(first, "one by one")
        must(cli("del", "all"), "del all")
        empty(NET)
        wait_topo(RX, False, net=PEER, timeout=60)
        show("cloonix cli %s dump commands | cloonix -" % NET)
        r = subprocess.run(CLOONIX + ["-"], input="\n".join(first), text=True,
                           capture_output=True)
        if r.returncode:
            raise Fail("cloonix -: exit %d\n%s" % (r.returncode,
                                                  (r.stdout + r.stderr)[-1500:]))
        same(first, "in one client")
        if radio:
            # the air goes with its last radio, its settings with it
            must(cli("unplug", R1, "wlan0", AIR), "unplug the last radio")
            end = time.time() + 15
            while [l for l in lines() if " %s " % AIR in l + " "]:
                if time.time() > end:
                    raise Fail("the air %s left by its last radio, dump "
                               "commands still names it:\n  %s" % (AIR,
                               "\n  ".join(l for l in lines()
                                            if " %s " % AIR in l + " ")))
                time.sleep(0.2)
            print("      the last radio unplugged: the air, its env, its "
                  "capture, its place gone from dump commands")
        item_kerr_none(mark, "the captures made again", "snf")
    finally:
        cleanup(phy)
        shutil.rmtree(mount, ignore_errors=True)
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    run("dump commands replayed", sub_commands_replay)
