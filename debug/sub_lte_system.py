#!/usr/bin/env python3
"""sub_lte_system - the radio, the core and the capture of an lte, between
containers: a server on the lan of pdn1, a host on the lan of ue1 and one
on the lan of ue2, the ues 100 m from cells 1 and 2, 500 m apart. Packet
by packet:

  attach     both ues registered, their addresses those of the pool of
             pdn1, the attach and the connection in the events
  ping       each ue to the server through the nat of the pdn, ue1 to ue2
             and to the pgw, 10 to 150 ms; the gateway of the modem on the
             lan of ue1, 5 ms at most; 1400 bytes
  stats      the counters of the process, a2b/<lte>.stats: 20 echoes are 40
             frames in and 40 out at least
  idle       inactivity=2000: both idle, then a ping of ue1 from idle, its
             service request in the events; nat=off and a route on the
             server: a ping of the idle ue2 from the server, its paging in
             the events and in its line
  handover   ue1 driven at 150 km/h toward cell 2: on cell 2, a handover in
             its line, in the events, in ho_in of enb2, 2 echoes of 40 lost
             at most; then back toward cell 1: on cell 1, its second
             handover, 2 echoes of 50 lost at most
  at         ue1 at=<the container of its lan> placed on the map: the
             place of the container, its 72 km/h, its stop; the container
             at alt=120: alt=120 in the line of ue1, an rsrp of each cell
             in rsrp_cells=; climb=5: its height growing, climb=5; back to
             the ground: none of them; in dump map and dump commands; a place or
             a height by hand ends it, at=off too
  power      ue2 off: off and deregistered, its detach, no echo; on:
             registered again, echoes
  cell       enb2 off: its ues on enb1, echoes; on again
  radio      loss=100 on ue2: no echo; loss=0 fading=eva70: echoes;
             fading=off
  cipher     cipher=eea1, eea2, eea3, ue2 attached again under each:
             echoes, shown
  sky        cnf sniff=on: capture=on, in dump commands, the lte drawn
             captured; cli sniff of the lte: a pcap of link 148, records
             of the cloonix lte header, transport blocks both ways, the
             uplink control, gtp-u; sniff=off
  web        the air captured from the page, its webshark started, rows of
             link 148 on its websocket, the core rows of gtp-u while
             pinging; sniff off closes its webshark; show events through
             the panel
  gateway    another item plugged in the place of this one, then this one
             again: the server on the lan of the core is told the mac of the
             gateway each time, in 3 s, and asks nothing
  refusals   values out of range, each with what it takes, parts the lte
             has not, a path of no file, at= of no machine or not alone
  full       a second lte of 8 cells, 4 pdns and 28 ues, a helper of 32
             taps: all its parts shown, its 28 ues registered, ue28 at a
             machine, deleted: gone from dump map
  kerr       no KERR of the lte code in the syslog but its refusals, none
             of map.c: a bound crossed or a fault fails the sub

A step that fails is told with its last commands, the lte made again for
the steps after it; every failure listed at the end.

    ./sub_lte_system.py [net] [peer]          defaults: nemo mito
"""
from cellsub import Cells
from sublib import *

REFUSED = (
    (("sched=fair",), 1, "sched=fair: pf or rr"),
    (("ttt=333",), 1, "ttt=333: ms of TS 36.331"),
    (("mnc=1",), 1, "mnc=1: 2 digits"),
    (("enb1", "bw=7"), 1, "bw=7: 1.4, 3, 5, 10, 15 or 20 MHz"),
    (("enb1", "earfcn=5000"), 1, "earfcn=5000: a downlink earfcn of band"),
    (("enb1", "cfi=4"), 1, "cfi=4: auto, 1, 2 or 3"),
    (("pdn1", "nat=maybe"), 1, "nat=maybe: on or off"),
    (("pdn1", "ip=300.1.1.1/24"), 1, "ip=300.1.1.1/24: an address/length"),
    (("ue1", "fading=eva5"), 1, "fading=eva5: off, epa5, eva70 or etu300"),
    (("ue1", "apn=2"), 1, "apn=2: a pdn 1..1"),
    (("ue1", "imsi=0010100"), 1, "imsi=0010100: 15 digits"),
    (("ue1", "speed=600"), 1, "speed=600: a number of km/h 0..500"),
    (("ue1", "rlf=5"), 1, "rlf=5: off or <on ms>:<off ms>"),
    (("enb3", "power=off"), 1, "enb3: no such enb, pdn or ue of the lte"),
    (("ue1", "path=/no/such/path"), 2, "No such file"),
    (("ue3", "at=tisubL1"), 1, "ue3: no such ue, ue1..ue2"),
    (("ue1", "at=tisubLnone"), 1, "tisubLnone: no machine of that name"),
    (("ue1", "at=tisubL1", "power=on"), 1, "at= goes alone after ue<k>"),
)

LTE = Cells("lte", "tisubL", "enb", "pdn", "eea", "detach", 10, 148, 0x4C,
            {"S1AP", "X2AP", "X2-U", "GTP-U"}, REFUSED)


def t_attach():
    for who in ("ue1", "ue2"):
        print("      %s" % LTE.registered(who))
    for who in ("ue1", "ue2"):
        if not LTE.event("attach", who) or not LTE.event("connected", who):
            raise Fail("%s: no attach or no connection in the events\n%s"
                       % (who, LTE.events()))


def sub_lte_system():
    LTE.play(t_attach, LTE.t_ping, LTE.t_stats, LTE.t_idle, LTE.t_handover,
             LTE.t_at, LTE.t_power, LTE.t_cell, LTE.t_radio, LTE.t_cipher,
             LTE.t_sky, LTE.t_web, LTE.t_gateway)


if __name__ == "__main__":
    run("lte, the system between containers", sub_lte_system)
