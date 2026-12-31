#!/usr/bin/env python3
"""sub_lte_selftest - the lte helper checks itself on a clock of its own,
each check failing on a warning it did not cause:

  vectors    milenage, KASME, the keys of nas and as, KeNB, KeNB*, EIA2
             and EEA2 against the vectors of TS 35.208 and TS 33.401
  tables     tbs, mcs, cqi, the bsr, the rbgs, the cces, the res of a prb
  rlc        am over a channel clean then losing 20%: every sdu whole, in
             order, cut and put back across pdus of random sizes
  pdcp       the srbs and the drb ciphered and checked, a count that wraps
  mac        pdus of sdus and ces built and parsed back
  keys       every key at its scope, set and shown, every refusal
  attach     arp and dhcp of the modem, pings to the server, ue to ue, the
             gateway, of 1400 bytes, 3000 udp packets down
  rate       the downlink and the uplink at their cqi
  idle       the release of inactivity, a service request, the paging
  page_end   the paging ended by the connection it brings; a ue switching
             off deaf to a paging, the packets of its lan not sent
  handover   a ue that moves to the next cell, its pings across
  ho_lost    a handover whose first uplink at the new cell is lost, done;
             one whose command is lost, the ue released at the old cell
  power      a ue off then on, a cell off
  load       a cell full of the phones of load=, its ue back once it empties
  fading     the gains of a link: made once a tti, moving with time, their
             mean 1, none of a ue without fading
  reset      a cell restarted at each moment of an uplink, a context lost
             under its ue, the random access of its c-rnti
  auth       a usim of another key: the authentication refused
  cipher     the attach and a ping under eea2
  voice      the bearer of qci 1, the voice beside a flood of the default
             one, from idle, across a handover
  ipv6       the /64 of each ue, the modem its router, pings, a source out
             of its /64 refused
  sectors    three sectors of a site, the pattern of TR 36.814, a handover
             between two
  tilt       the vertical pattern of TR 36.814 against the cell untilted
  aerial     a ue in flight, the losses of TR 36.777 against its tables
  show_max   the show of the largest lte within its answer
  capture    two cells, the second of 6 prb: the attach, a ping cut in
             rlc pieces, a paging, eea2, a handover; every kind recorded
  many       3 cells and 28 ues attached and served at once
  late       a beat late up to 200 ms catches up, later its clock starts
             again, one warning
  probe      with LTE_DEBUG only, the rates near the cell

    ./sub_lte_selftest.py [net] [peer]          defaults: nemo mito
"""
from sublib import *


if __name__ == "__main__":
    run("lte selftest", lambda: selftest_told("lte"))
