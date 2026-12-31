==============
The lte helper
==============

.. container:: inshort l2

   **The processes.** The lte helper, a whole cellular network in C, 4G or
   5G: its part in the main server, the capture of the air, the system, the
   nr, its bounds.
   **Read before:** :doc:`bin-sat`; the chapters on LTE of the user book.

.. image:: /svg/lte_code.svg
   :align: center
   :width: 100%

*cloonix-lte* runs one lte, or one nr, its 5G. Its build, its launch, its taps and its control link are those of the sat
(:doc:`bin-sat`), the *libcrypto* of cloonfs added for AES::

    cloonix-lte [nr] <net> <root> <name> <enbs>[_<gnbs>] <pdns> <ues> <vhost> ...

*nr* first runs an nr, its gNBs, data networks and UEs in the places of the cells, PDNs and UEs. *_<gnbs>* gives an lte its
en-gNBs (see `EN-DC`_). There is one vhost per attachment, the PDNs then the UEs; the cells have none.

The sources, a file for each part of the system, named as the 3GPP names it:

.. code-block:: none

    lte_main.c   main: an lte or an nr; what it shares with a sat, taps,
                 lines of the server, capture, queues, is radio_item.c of
                 sat/src
    lte_core.c   g_lte, the order of a tti, show and the events
    lte_cnf.c    the keys, checked whole then applied
    lte_tab.c    the tables of TS 36.213, the link curves, the random draws
    lte_radio.c  the positions, the path loss, the antennas, the fading, the
                 sinr and the rsrp
    lte_mac.c    the mac pdus, harq, random access, the scheduler of a cell,
                 the decoding of each transport block
    lte_rlc.c    RLC TM, UM and AM
    lte_pdcp.c   PDCP, its cipher and its integrity; the radio bearers
    lte_sec.c    Milenage, the keys of TS 33.401, the ciphers: AES by openssl,
                 SNOW 3G and ZUC written from their specifications
    lte_rrc.c    the RRC of the UE and of the cell, the handover, the radio
                 link failure, the paging; the cell side of S1 and X2
    lte_nas.c    the NAS of the UE and of the MME, the HSS
    lte_epc.c    S1 and X2 delayed by s1_ms, GTP-U, the SGW, the PGW of each
                 PDN and its nat, the modem of each UE
    lte_ip6.c    IPv6: the /64 of each UE, from the PGW to its lan
    lte_sky.c    the capture of the air
    lte_endc.c   EN-DC: the NR leg of each UE, the gnb side of X2
    lte_test.c   the selftest, of the lte and of the nr, in a program of its own
    nr_core.c    the nr: its table g_rat_nr, its defaults, its own keys
    nr_tab.c     the tables of TS 38.101-1, 38.213 and 38.214
    nr_mac.c     the MAC PDU of TS 38.321
    nr_rlc.c     RLC of TS 38.322
    nr_sec.c     the keys of TS 33.501, the SUCI of the profiles A and B
    nr_nas.c     the NAS of TS 24.501, the UE, the AMF, the SMF, the AUSF
                 and the UDM

*cloonix-lte-selftest*, made as that of the sat and delivered no more than it, runs *lte_test.c*, no tap, no root, on a clock
of its own, the server of each PDN and the machine of each UE played by the test:

  * the vectors of Milenage, of the keys, of EEA1 to 3 and EIA1 to 3; the tables; the losses of TR 36.777 and TR 38.901;
  * RLC and PDCP over a channel clean, lossy and reordered; the mac pdus byte for byte; every key set, shown, refused;
  * whole systems: the attach, the modem, pings and udp, idle and the paging, handovers whole and with a message lost, cells
    and UEs switched off, the dedicated bearer, sectors, a UE in flight, IPv6, TDD, a cell behind a satellite, EN-DC and the
    loss of its leg, 28 UEs on three cells, a beat that comes late;
  * the capture, every kind of record read back. *cloonix-lte-selftest <file>* keeps it.

With *LTE_DEBUG* set, it prints the rate of the radio by the distance. In testitall: *sub_lte_selftest.py*; *sub_webshark_lte.py*
gives the capture to webshark, *check_nas.py* its NAS messages to the decoder of Open5GS; *sub_lte_system.py* runs an lte on
containers, then one of 8 cells, 4 PDNs and 28 UEs.

*cloonix-lte-selftest nr* does the same for the nr: the vectors of the SUCI of TS 33.501 annex C.4 and of its KDFs, the tables of TS
38.101-1 and 38.214, the RLC, PDCP and MAC of NR, the registration and its refusals, the spacings, the slices, a second flow, the
handover over Xn, the capture. In testitall: *sub_nr_selftest.py*, *sub_webshark_nr.py*, *sub_nr_system.py*, and *sub_nr_keys.py*, every
key of an nr through the server.


The dedicated bearer
====================

*bearer=* of a PDN names a class, the QCI, and a filter: the protocol, the ports. The MME asks for it
(*mme_ded* of *lte_nas.c*) for a UE registered and connected that has none: after the attach, a service
request, a path switch. So an activation that a release or a handover cut is asked again, with no state to
repair. The cell gives it LCID 4, in RLC UM for the QCI 1, 2, 3 and 7, AM else
(*qci_mode*); a packet older than the delay budget of its QCI is dropped before it is sent, a late voice
being of no use, and counted in *b_late*.

The second bearer rides the fields of the messages of *t_s1*, whose
capture header does not change:

.. code-block:: none

    s1_ctx_setup        v2 the QCI of the dedicated bearer, its uplink TEID
                        after KeNB
    s1_ctx_setup_resp   v2 its downlink TEID
    s1_path_switch      v2 its downlink TEID
    s1_erab_setup       kind 18: v1 the QCI, teid the uplink TEID, the NAS
    s1_erab_setup_resp  kind 19: teid the downlink TEID
    x2_ho_req           v1 the QCI, v2 the uplink TEID
    x2_sn_status        its two counts after those of the default bearer,
                        when AM; UM starts again from 0
    x2_fwd              v1 1 for a packet of the dedicated bearer

The filter is read at the two ends of the way: by the modem up, by the SGW down (*tft_match*). The bearer
is served first, LCID 4 before LCID 3 in a MAC pdu, and a cell serves first the UEs that have data in it.


IPv6
====

With *ipv6=on* on its PDN a UE has a /64 of its own, *fd16:0:<k-1>:<u>::/64*, as an operator gives. The PGW
announces it on the bearer; the modem takes it and announces it again on its lan from *fe80::1*, so the
machines behind it make their addresses alone. A packet that waits for a neighbour of the PDN lan is kept 3 s.


In the main server
==================

*lte.c* holds what is the lte's own, its start and its attachments; the rest is as for a sat (:doc:`bin-sat`): the record
of an a2b, *item.c*, the keys kept for *dump commands*, the number 32 for the capture. What differs:

* Attachment *k-1* is PDN *k*, attachment *LTE_MAX_PDN+k-1* UE *k*, whatever the number of PDNs.
* An nr is an lte with *nr* set. *lte_kind* and *lte_side_word* give its words, *nr*, *dn<k>*, to every line
  that a user reads; the messages to the helper stay those of the lte.
* In the json of the topology both are in the array *lte*, since the wire 81; *nr* came with 85, *gnbs* with 86.


The capture of the air
======================

*item_sky* asks the lte to serve *<snf_dir>/<lte>_32_pcap_sock* (*pcap_fan.c*). A record is made where a
receiver decides (*sky_rec* of *lte_sky.c*), not where a sender sends: the capture says of each block if it was read. It is
of link type 148, a header of 32 bytes, big endian, then the bytes sent:

.. code-block:: none

    0      0x4C, the header of an lte
    1      1, its version
    2      kind: 1 a downlink transport block, 2 an uplink one, 3 a preamble,
           4 the PUCCH, 5 an S1 or X2 message, 6 a GTP-U packet
    3      verdict: 0 decoded, 1 lost after combining, 2 collided, 3 missed,
           not detected or not awaited
    4 5    the cell, the UE, 0 a broadcast
    6      the RNTI
    8 9    the HARQ process, the transmission of it
    10 11  the MCS, the resource blocks
    12     the first resource block
    13     downlink: bit 0 the NDI, bits 1 to 3 the RNTI kind, 0 C-RNTI,
           1 RA-RNTI, 2 P-RNTI, 3 SI-RNTI, 4 TC-RNTI, bit 4 two layers;
           PUCCH: 1 a CQI, 2 a scheduling request; S1: its kind; GTP-U:
           1 downlink
    14     the SINR at the receiver, hundredths of dB, 0x8000 not known
    16 18  the SFN, the subframe
    19     what the receiver deciphers: bit l the PDCP of LCID l, 1 to 3,
           bit 4 the NAS, bit 5 the PDCP of LCID 4; bit 6 LCID 4 in RLC UM
    20     the transport block size, bits
    24     downlink: 1 a HARQ copy of a block decoded before; preamble:
           its number; PUCCH: the CQI; S1: the peer cell; GTP-U: the TEID
    28     the TTI

The dissector is *webshark/epan/dissectors/packet-lte.c*, on the encapsulation USER1. It puts back the SDUs
cut by RLC, per receiver, cell, UE and logical channel, keeps what it found for the next dissections, and
gives them to the ip dissector.

An nr writes the same records on link type 149, USER2, with these changes in the
header:

.. code-block:: none

    0      0x4E, the header of an nr
    3      bits 0 to 3 the verdict, bits 4 to 6 the numerology, 0 15 kHz,
           1 30, 2 60, 3 120
    11 12  the resource blocks and the first of them, their bit 8 in byte 13
    13     bit 5 the bit 8 of the resource blocks, bit 6 that of the first
    13     of a PUCCH, 4 a beam report, its beam in byte 24
    16 18  the SFN, the slot in its frame, 0 to 19 at 30 kHz, to 79 at 120
    19     what the receiver deciphers: bit 1 and 2 the PDCP of SRB1 and
           SRB2, bit 3 the default DRB, bit 4 the NAS, bit 5 the second
           DRB, bit 6 the second DRB in RLC UM
    24     of a cell of beams, the high byte: the beam of the UE plus 1,
           0 none, on DL-SCH, UL-SCH, PRACH and PUCCH
    28     the slot since the start


The kind of byte 2 is that of the lte, 5 an NGAP or XnAP message, and the
first byte of such a message its type: 1 InitialUEMessage, 2 and 3 the
NAS transport down and up, 4 and 5 the initial context setup, 6 to 8 the
release, 9 the paging, 10 and 11 the path switch, 12 to 15 the handover of
Xn, 16 the forwarding of Xn-U, 20 and 21 the PDU session resource setup.
The NAS of a message starts 16 bytes after its type.

Its dissector is *packet-nr.c*, written from *packet-lte.c*. *check_dissectors.py* holds the two to the enums
of the helper.


The system
==========

*lte_core.c* holds *g_lte*: the cells, the PDNs, the UEs and the context
of each UE in the core, *g_lte.emm*. A frame of a lan enters by *lte_rx*:
of a PDN, to its PGW, *pdn_rx*; of a UE, to its modem, *modem_rx*, which
answers arp, dhcp and the ping of its gateway, and puts an ip packet in the
uplink of the UE, or in its queue while it connects. Everything else
happens in *lte_tick*, at each beat of 2 ms, that of the sat (*radio_beat.c*): the
TTIs due, one per millisecond of its clock, none skipped when the beat is
slower at rest, each in this order:

.. code-block:: none

    s1_tick      the S1 and X2 messages due, to the cells, the MME, the SGW
    mme_tick     the paging again, the timers of the NAS of the core
    radio_tick   every 10 ms: the positions, the path loss and the rsrp
    radio_fading each UE that has fading=: its time is noted, its gains are
                 made when a block or a CQI of this TTI asks for them
    ue_rrc_tti   switch off, cell selection, the attach retried, t300, a
                 handover command applied, t310, A3
    ue_mac_tti   the random access, the scheduling request, the buffer
                 status, harq feedback
    ue_tti_tx    the uplink of each UE on its grant
    enb_tti      per cell: the preambles and the pusch heard, the rlc
                 timers, the rrc of each context, the system information,
                 the paging, the random access responses, the load of the
                 phones of load=, then the uplink grants and the downlink
                 of each UE, proportional fair or round robin
    modem_flush  what waited in the modem, once the UE is connected
    pdn_tick     every 100 ms: the nat and the arp of each PGW
    rates        every second: the rates of show

A transport block is built by its sender byte for byte, and decided by its receiver from the SINR of the TTI, its
harq copies added. Four transmissions, then it is given up. What follows came from the measures and the tests:

* The MCS of the uplink of an nr is halfway between the CQI of its SINR and the one above (*nr_mcs_select*):
  7 % of the first transmissions lost in the selftest of TDD, where the CQI above lost 12 %.
* A handover command is applied by the UE at its next TTI, never inside the delivery of the block that brought
  it: a bearer made again is never handed the rest of an old block. For the same reason each RLC entity has an
  epoch, and a delivery that resets its own entity stops there.
* The new cell of a handover grants the uplink before the confirmation: a first block lost there is sent again.
* A handover not confirmed 1 s and three *s1_ms* after its command is released by the old cell as after a radio
  link failure, an event of the radio, no warning: the new cell waits 2 s. A request of X2 has 1 s and two *s1_ms*.
* A packet that comes after a service request waits for the bearer, not paged again.
* A new *bw=*, *tm=* or *earfcn=* switches the cell off and on (*enb_restart*).
* The gains of a fading are made for the few UEs that a TTI concerns, never for all: with 28 UEs that alone would
  take half a cpu.

Where the time of a beat goes is in its test points (:doc:`bin-switch`), one beat in 64::

    tick64:core       the core, its messages, the modems
    tick64:radio      the positions, the losses, the beams
    tick64:fading     the gains asked for
    tick64:ue_rrc  tick64:cell_rrc  tick64:ue_mac  tick64:cell_mac
    tick64:rlc  tick64:pdcp
    tick64:output     the frames to the lans: in their write the kernel takes them up to
                      the socket of who receives them
    tick64:capture    the records of the air
    tick64:schedstat  what a late beat will say, one beat in 17
    tick64:tick       the rest

The steps of a handover are *KTRC* lines, told before a warning of the lte.


The nr
======

One engine runs both items. What differs between LTE and NR is in
*t_rat*, a table of words and functions, *g_rat_lte* in *lte_core.c* and
*g_rat_nr* in *nr_core.c*; *g_rat_item* is the one of the item, set by
*main* from its first word, *g_rat* the one of the cell or of the UE at
work, another only with en-gNBs. The engine calls through it and never asks
which rat it runs:

.. code-block:: none

    words        name cell net ue_net ue_id: lte enb pdn apn imsi, or nr gnb dn
                 dn supi, in show, the events, the keys, the refusals
    capture      linktype magic sky_hdr: 148 0x4C, or 149 0x4E and the
                 numerology and the slot in the header
    radio        cqi_eff cqi_of_sinr mcs_select tb_bits nre_dl nre_ul
                 ul_nprb_ok rbg_size nb_cce arfcn_mhz: the tables of TS
                 36.213, or of TS 38.214 and 38.101-1
    mac          mac_pdu_build mac_pdu_parse bsr_ce bsr_read sib_put rar_put
                 rar_get grant_of grant_dec: the bytes of TS 36.321, or of TS
                 38.321; the engine keeps its codes of the control elements
    rlc          rlc_pending rlc_build rlc_rx rlc_timers sn_mask: TS 36.322,
                 or TS 38.322
    pdcp         pdcp_hdr drb_bearer, one PDCP for the two: TS 36.323, or
                 TS 38.323 and SDAP
    keys         key_alg kenb_of kenb_star: TS 33.401, or TS 33.501
    nas core     nas_* core_*: the UE and the MME of TS 24.301, or the UE,
                 the AMF and the SMF of TS 24.501
    gtpu_hdr     the header of GTP-U, with the PDU session container in an nr
    item         defaults keys ev_word: its defaults, the tables of the keys it
                 has alone, the words of its events

The clock of an nr counts slots, 1000 >> *g_lte.mu* us each; the timers of the NAS stay in microseconds, the
same at every spacing. *scs=* restarts the cells. Across FR1 and FR2 the band, the width and the beams of each
cell are put aside, and come back with the old spacing (*fr2_in*, *fr2_out*). At 60 and 120 kHz the RLC of the data has no
t-StatusProhibit: its window of 512 SDUs at 50 ms would cap a UE at some 110 Mbit/s.

A **beam** is a gain: 10 log n at its centre, 12 (delta / width)^2 dB less off it, 30 at most, the beams sharing 360
degrees or the 120 of *az=* (*beam_loss()*, *beam_best()*). The RSRP of a cell is that of its best beam. A connected UE keeps its beam and
takes the strongest every 20 ms, a change written in the capture. The interference of the other cells takes no gain.

A cell of TDD, of an nr on n78 or of an lte in band 40, has its pattern
in *tdd[]*, the same letter at a slot for every cell and every UE of its period. *slot_has* says what a
slot holds: the downlink in D and S, the uplink control in U, and in S for an nr, the uplink in U. In FDD every slot
holds the three, and every timing below is that of the lte; in TDD each is moved to the first slot of its kind
(*slot_next*):

.. code-block:: none

    a grant            from a slot of downlink, for each U slot from t+4
                       to the last that the next slot of downlink cannot
                       reach: t+4 alone in FDD, every U slot in TDD
    the harq feedback  of a downlink block in the first S or U slot from
                       t+4; its retransmission decided 4 slots after
    a retransmission   up, the first U slot from t+8 its process does not
                       hold, kept by the cell in the process, rtx, read by
                       the UE: both agree; past the ring of 64 slots of
                       the grants, given up with a warning
    msg3               the first U slot from t+6 of its random access
                       response
    the cqi and the sr their occasions moved to the next S or U slot
    the prach          subframe 1 of a frame, its first U slot
    the sib1, the si   subframes 5 and 0, their first slot of downlink;
    the paging         subframe 9, the same
    an S slot          10 of its 14 symbols for the downlink: its
                       resource elements *nre_of_slot*

The downlink has 16 harq processes, a configuration 5 of LTE waiting up to 16 subframes for its feedback, the
uplink 8.

**The keys** are tables of *lte_cnf.c*, a line each: its bounds, where it goes, what its refusal says. Those that an
lte or an nr has alone are looked at first, so *earfcn* is unknown to an nr. Keys given together are checked against
each other (*cnf_peer*), and a TDD pattern set on a cell of FDD is kept until the cell goes to n78: a line of *dump
commands* is never refused for the order of its keys.

The SUCI holds the PLMN of the SUPI of its UE, its home network: the AMF
rebuilds the SUPI from it, TS 23.003 2.2B, so that a change of *mcc=* or
*mnc=* of the network does not refuse every registration. The UDM opens a
SUCI with the private keys of the test data of TS 33.501 annex C.4, its
two profiles.

The AMF, the SMF, the AUSF and the UDM are in *nr_nas.c*; the UPF is the PGW and the SGW of *lte_epc.c*. NGAP and
XnAP are the messages of S1 and X2 and two more, the PDU session resource setup, due *ng_ms* after they left.

**RRC_INACTIVE** is in *lte_rrc.c*. The cell gives the context its I-RNTI, 0x80000000, the cell in bits 8 to 15, the UE in
0 to 7, and keeps it out of the scheduler, its bearers as they were (*enb_suspend*). A packet for it pages it in that cell
alone for 2.56 s; unanswered, the context is released toward the core, and the AMF pages next. A resume on the cell
that has the context is one exchange (*enb_resume*); on any other the cell answers a setup, and the UE falls back to a
service request.


EN-DC
=====

The en-gNBs are the last cells of the lte (*cell_gnb*). Each phone has a **leg**, a second UE in the same table with its own
C-RNTI, MAC, RLC and PDCP: the MAC, the scheduler and the radio serve it with no case of their own. That is
why 14 UEs at most go with en-gNBs.

One process runs both radios on one clock: the en-gNBs are at 15 kHz, a slot of 1 ms as a subframe. *g_rat* is
switched around what is done for a cell or a UE (*rat_cell*, *rat_ue*, *rat_item*): the bytes of each layer are those of
its radio. The capture writes the air of an en-gNB with the magic of the nr; X2 and S1 stay records of the lte, an
en-gNB 0x80|k in them.

.. code-block:: none

    B1           the threshold goes to the UE in a reconfiguration; it reports
                 an en-gNB over it plus hyst for ttt, again each 1024 ms
    addition     X2 asks the gnb with the S-KgNB of TS 33.401 E.2.4; the UE
                 makes its random access there on a preamble of its own; the
                 MME then turns the default bearer to the gnb
    the bearer   down by the gnb alone, option 3a; up by the leg while it is up
    failure      the leg says it to the enb on LTE; the bearer comes back, and
                 the gnb forwards over X2 what it still holds
    the rest     idle, a handover, a release of the enb, endc=off: the leg is
                 released with them

The keys of an en-gNB are those of a cell of an nr: *lte_cnf.c* names
it *gnb<k>*, the cell *nb_enb-nb_gnb+k*, and takes the keys of an nr under
*rat_cell*; FR2 is refused, an en-gNB is at 15 kHz. *endc=* and
*b1=* are keys of the lte when it has en-gNBs, *endc_set* sending each
connected UE its threshold or its removal.


Bounds and their KERR
=====================

.. code-block:: none

    an rlc queue       512 sdus a bearer, LTE_RLC_Q
    the modem          1000 packets of a UE waiting for its connection
    the paging         100 packets of a UE waiting at the SGW
    the tap of a lan   4096 frames waiting for the lte, then dropped
    s1 and x2          200000 messages in flight
    the capture        4 MB of records waiting for the reader
    the events         512, the last 200 shown
    the nat of a pdn   4096 bindings
    the arp of a pdn   64 addresses, the oldest replaced; 64 packets waiting
                       for an answer
    a transport block  18900 bytes, two layers of 20 MHz
    late ticks         200 TTI caught up (a sat: 20 forward frames, 200 ms
                       by default), then started again from now; said with
                       how late, the ms of the gap on a cpu, waiting for one
                       and asleep, and its major faults

Each one is a *warn_bound*: a KERR WARNING by *say_due* per bound and part, with the count so far, the part named by
*who_word*. The common channels of a cell, the system information, the paging and the random access responses, take
their resource blocks before the phones of *load=*.

*lte_lost* counts what the emulation loses: a transport block lost after
its 4 transmissions, an RLC pdu sent its most times, a queue full, a packet
for a UE of no bearer, the packets of a UE that answered no paging; each
but the radio ones a *warn_bound*, the radio ones in *dl_lost* and
*ul_lost* of show. A PDCP pdu that fails its integrity, an RLC pdu of a bad
header, a message of a type not known at the UE or at the cell are faults,
each a *warn_bound*.

The selftest keeps each warning instead of logging it, and its KERR go to a socket of its own (*CLOONIX_LOG_SOCKET*): a
check takes those it causes (*warn_taken*, *kerr_taken*), and a test fails on any left. *sub_lte_system.py* fails on any
KERR of an lte but its refusals.
