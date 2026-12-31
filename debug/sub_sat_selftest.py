#!/usr/bin/env python3
"""sub_sat_selftest - the sat helper checks itself on a clock of its own,
each check failing on a warning it did not cause:

  faults     a GSE or RLE pdu put back wrong, a fault when nothing was lost
             since, a loss of the emulation otherwise; packets it cannot
             read
  keys       every key set at a scope it takes and shown; every refusal;
             the lines of the control link and their answers
  bounds     the mac table, the fifos of a gateway, of a terminal and on
             board, 1000 simulated terminals, the events ring, the frame
             lengths, the cra over its carrier, aloha of no band, a trace
             of unknown terminals, periods late, show cut
  sky fifo   the capture in its fifo read, not read and read again, its
             reader gone, its file full
  holes      aloha under load: packets given up, the window of the gateway
             over them, each backoff, an ack after its timeout, replicas
             at a carrier gone; a hole waiting for every retry of its
             terminal, none lost, packets on their way at a reset;
             regeneration of each link and its losses
  bytes      crc32 and crc8 vectors, a GSE packet and an RLE ppdu byte for
             byte, 300 pdus through BBFrames of 3 modcods and 200 through
             bursts of 4 payloads, cut at random and put back whole
  tables     the modcod a c/n carries in DVB-S2 and DVB-S2X, the waveform
             of DVB-RCS2, payloads and data fields, tables of a file
  schedulers the forward frames of 100 ticks, the slots of cra and rbdc
             shared fairly, the rbdc request, CRDSA against DSA
  system     logon, a frame each way in its time, a broadcast a faded
             terminal loses; the return at its cra, the forward at its
             modcod then at the modcod of a fade; aloha, scpc, a narrow
             scpc carrier, bbframe regeneration, a spot behind an inter
             satellite link, star and mesh; the qos classes by pcp and
             dscp, ip regeneration and its on-board switch between
             terminals and spots, vcm, two carriers cutting frames in GSE
             fragments at once, carrier groups, simulated terminals and
             their trace, logoff, a constant c/n, the access of each fifo,
             rbdc injected, an isl delay of a file
  sky        a run of every kind of transmission captured, read back

    ./sub_sat_selftest.py [net] [peer]          defaults: nemo mito
"""
from sublib import *


if __name__ == "__main__":
    run("sat selftest", lambda: selftest_told("sat"))
