#!/usr/bin/env python3
"""sub_nr_selftest - the nr helper checks itself on a clock of its own,
each check failing on a warning it did not cause:

  vectors    the kdfs of TS 33.501 annex A (KAUSF, RES*, KSEAF, KAMF, the
             keys of nas and as, KgNB, KgNB*), the suci of profiles A and B
             against the vectors of annex C.4
  tables     the tbs of TS 38.214 for mcs and widths against a second
             implementation, the prbs of a width, the rbgs, the cces, the
             arfcn of a band, the mcs of each cqi, the bsr, the grant and
             the random access response of nr
  rlc        am of 12 bits over a channel clean, then lossy and reordered:
             every sdu whole, in order, cut by si and so and put back; um
             reordered, then lossy
  pdcp       the srbs and the drbs ciphered and checked, the sdap of a drb
  mac        pdus of sdus and ces built and parsed back, the lcids of nr
  register   three ues registered and their pdu session up, pings to the
             server, ue to ue, of 1400 bytes, udp down
  suci       the null scheme and profile b registered too; a ue of the
             supi of another refused
  idle       the release of inactivity, a service request, the paging
  scs        a ping at 30 kHz shorter than at 15 kHz; 50 MHz refused at
             15 kHz, a cell of 106 prb at 20 MHz
  slices     a dn of slice 2 beside one of slice 1, a ue on each; a ue
             asking a slice no dn serves refused, and said
  qos        the second flow of 5qi 1 on a drb of rlc um, both ways, under
             nea2, the default flow beside it
  handover   a ue that moves to the next cell over xn, its pings across
  capture    two cells, three ues of each suci, a ping cut in rlc pieces,
             the second flow, a ping6, a paging, nea2, a handover; every
             kind recorded
  show_max   the show of the largest nr within its answer
  many       3 cells and 28 ues registered and served at once

    ./sub_nr_selftest.py [net] [peer]          defaults: nemo mito
"""
from sublib import *


if __name__ == "__main__":
    run("nr selftest", lambda: selftest_told("lte", "nr"))
