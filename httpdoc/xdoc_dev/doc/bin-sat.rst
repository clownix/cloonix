==============
The sat helper
==============

.. container:: inshort l2

   **The processes.** The sat helper, a whole satellite system in C: its
   part in the main server, the capture of the satellite, the system, its
   bounds. **Read before:** :doc:`bin-switch`; the chapters on satellites
   of the user book.

.. image:: /svg/sat_code.svg
   :align: center
   :width: 100%

*cloonix-sat* runs one sat. *make* builds it from *sat/src* and from files of
*glob_include* that other helpers use too:

* *intf_flags.c*, its taps;
* *item_warn.c*, its *warn_bound*, shared with the lte and the bt;
* *radio_beat.c*, its clock, shared with the lte;
* *pcap_fan.c*, the server of its capture, shared with the lte, the bt and the
  air of the wifi.

*layout_cloonfs* installs it. *suid_power* spawns it, as it spawns the a2b;
*cloonix-sat* is in its list of binaries::

    cloonix-sat <net> <root> <name> <gateways> <terminals> <vhost> ...

one vhost per attachment, the gateways then the terminals. Each attachment
gets a tap, opened in the namespace of the net and read by the helper itself
(*tap_open_frames* of *tap_big.c*), which keeps no root once they are open. The control link of *ctrl_link.c* is the
one of an a2b, *type_hop_a2b*, in */var/lib/cloonix/<net>/a2b/c<name>*;
*get_item_kind* and *get_item_name* name the helper in its lines.

The sources, each a part of the system:

.. code-block:: none

    sat_main.c   main
    radio_item.c what a sat, an lte and a bt do alike: the process, its taps,
                 the control link, the lines of the server, the capture, the
                 queues, the hops; lte/src and bt_air/src take it from here
    sat_core.c   g_sat, sat_rx, sat_tick, the hops, the regeneration, show
    sat_cnf.c    the keys, checked whole then applied
    sat_tab.c    the tables of modcods and waveforms, the fifos, the qos
    sat_gse.c    GSE, RLE, the BBHEADER, crc8 and crc32
    sat_fwd.c    the forward scheduling of a carrier
    sat_rtn.c    the dama of the gateway, the agent of a terminal, Slotted
                 Aloha
    sat_sim.c    the simulated terminals, the events of the dama
    sat_sky.c    the capture of the satellite
    sat_test.c   the selftest, in a program of its own
    radio_check.c  what it shares with those of the lte and the bt

*cloonix-sat-selftest* is not delivered: *make selftest* links the objects of *cloonix-sat* but its *main* with *sat_test.c*
and *radio_check.c*, whose functions stand before *item_tx*, *warn_bound* and the capture (*--wrap* of the linker,
*selftest.mk*), so the delivered program knows nothing of it. No tap, no root, on a clock of its own:

  * the crc vectors, a GSE packet and an RLE ppdu byte for byte; pdus cut at random in BBFrames and bursts, and put back
    whole; the faults of GSE and RLE told from the losses;
  * every key set, shown, refused; the tables and their files; each bound crossed;
  * the forward scheduler, DAMA, CRDSA and DSA; then whole systems: the logon, the delays, the fades and the modcods, aloha
    and its backoffs, scpc, vcm, the carrier groups, the qos classes, a star and a mesh, the regeneration on board, two
    gateways on one lan, the inter satellite link, 4 gateways and 28 terminals;
  * the capture, every kind of transmission read back. *cloonix-sat-selftest <file>* keeps it.

In testitall: *sub_sat_selftest.py*; *sub_webshark_sat.py* gives the capture to webshark; *sub_sat_system.py* and
*sub_sat_link.py* run sats on containers.


In the main server
==================

*sat.c* holds what is the sat's own, *item.c* its settings and its capture, shared with the lte and the bt. A sat is
kept in the record of an a2b (*a2b.c*), whose plugs, del, sniff, pid and heartbeat serve it over 32 attachments at
most (*SAT_MAX_SIDE*).

* Attachment *k-1* is gateway *k*, attachment *SAT_MAX_GW+k-1* terminal *k*, whatever the number of gateways: the
  client turns *gw<k>* and *st<k>* into a number without the topology.
* *item_cnf* sends a *cnf* whole to the helper, a file after its first line, under *MAX_SAT_CNF_LEN*: the server knows no key
  of a sat. The answer is that of the helper, ok, or ko and why; *show* is the text behind its ok.
* The keys taken are kept, one per attachment and key, the newest last, a key for all taking out the same key for one:
  *dump commands* writes them.
* In the json of the topology the sats are in the array *sat* since the wire 80.
* *snf_add* with no attachment named, or *SAT_SKY_NUM* (32), is the capture of the satellite; an attachment is captured
  as the side of an a2b.


The capture of the satellite
============================

*item_sky* asks the sat to serve *<snf_dir>/<sat>_32_pcap_sock* (*pcap_fan.c*), and answers the client when it does, a ko
after 10 s. A record is made where each receiver decides (*sky_rx* of *sat_sky.c*), so a transmission gives one per
receiver, on the link type 147: a header of 32 bytes, big endian, then the bytes sent:

.. code-block:: none

    0      0xC5, the header of a sat
    1      1, its version
    2      kind: 1 BBFrame, 2 DVB-RCS2 burst, 3 Slotted Aloha replica,
           4 scpc BBFrame, 5 signalling
    3      link: 1 forward, 2 return, 3 mesh, 4 on board to a terminal,
           5 feeder to the gateway, 6 the uplink at the satellite
    4      verdict: 0 decoded, 1 lost under its threshold, 2 lost on the
           uplink, 3 collided
    5      the spot
    6 7    the sender, the destination: 0 the gateway, k st<k>, 31 all,
           32 the satellite
    8      the modcod, the waveform, or the type of the signalling: 1 logon
           request, 2 logon response, 3 TTP, 4 SAC, 5 SA ack, 6 CNI,
           7 logoff
    9      the receiver
    10 12  the c/n at the receiver and the threshold, hundredths of dB,
           0x8000 not known
    14     the superframe
    16     the number of the transmission, one for its copies to each
           receiver
    20     its delay, us
    24     its destinations, a bit per terminal, 31 all
    28 30  the slot, the replicas of an aloha packet
    31     1 a part of vcm=, 2 built on board

The dissector is *webshark/epan/dissectors/packet-sat.c*, on the encapsulation USER0. It puts a frame cut in fragments
back together per receiver, sender and fragment id, keeps it on the record of its last fragment for the next
dissections, and gives it to the ethernet dissector.


The system
==========

*sat_core.c* holds the spots, one per gateway, and the terminals. A spot learns the macs of the lans of its stations. A frame of
a lan goes in a fifo of its station: *sat_rx* does no more. The rest happens in *sat_tick*, every 2 ms, or every 20 ms once
no frame has crossed the sat for 2 s, the next one bringing its clock to now first:

.. code-block:: none

    per spot     the forward ticks due: fsch_run over the fifos of the gateway
                 the superframes due: dama_ctrl, a TTP to each terminal with
                 slots, then the bursts of each terminal that has a TTP, or
                 its Slotted Aloha frame
                 the Slotted Aloha frame collected and due: sa_process
    per terminal the logon again after 2 s and 4 delays with no answer, the
                 SAC due, the scpc tick due, the CNI to an scpc terminal
    the hops     every item due, in turn: the uplink of a gateway, the isl,
                 the downlink of a terminal, the uplink of a terminal, the
                 isl back, the downlink of a gateway; until none is due

Its test points say where the time of a beat goes, one beat in 64 (:doc:`bin-switch`): *tick64:forward*, *tick64:return*,
*tick64:terminals*, *tick64:hops*, *tick64:output*, the frames to the lans, and *tick64:capture*.

* **A hop** is a queue: an item is due when it entered plus the delay of its station then, never before the one ahead.
* **The satellite decides once.** The c/n of the uplink is stamped there; transparent, the receiver adds that of the
  downlink; regenerating, a frame under its threshold is dropped there. With *ip* the frames are decoded on board and put in a
  fifo of the spot of their destination.
* **No loop through the satellite.** Two gateways on one lan learn the terminals of each other behind themselves: a frame
  sent down to the other gateway would come back up. *mac_any* looks behind the terminals first.
* **One copy.** A BBFrame is one buffer that the terminals of a spot share by reference. The carriers of a spot share one count of
  GSE fragment ids: a terminal hears them all.
* The c/n of every burst of a terminal, its logon and its SACs too, is kept by the gateway: the dama turns it into its
  waveform.

Where a pdu goes once decoded:

.. code-block:: none

    gw_pdu       a pdu the gateway decoded: for a mac behind a terminal, back
                 to it in a star (gw_relay, the source terminal kept), nowhere
                 when heard in a mesh; for a mac of its lan, to its lan; for
                 all or for a mac not known, to its lan and, in a star, back
                 to every terminal of the spot
    deliver_st   a pdu of the forward link: its terminal leaves out the pdus
                 of which it is the source
    mesh_pdu     a pdu of a burst of a mesh: for all, for a mac of its lan, or
                 for a mac not known


Bounds and their KERR
=====================

.. code-block:: none

    the fifos          1000 3000 1000 2000 6000 frames, NM EF SIG AF BE,
                       fifo= of the station; the on-board fifos the sizes
                       of the gateway
    the capture        4 MB of records waiting for the reader
    the simulated      1000 terminals a gateway
    the events         512 a gateway, the last 200 shown
    a hop              200000 items
    the tap of a lan   4096 frames waiting for the sat, then dropped
    the macs of a spot 256, the oldest replaced
    a Slotted Aloha    3 x 4096 replicas in a frame
    late ticks         20 periods, then started again from now

Each one is a *warn_bound*: a KERR WARNING by *say_due* per bound and
station, with the count so far. A cnf refused is a KERR WARNING with its
reason, the reason going back to the client; a default branch of a switch
is a KERR ERROR.

Faults and losses: *g_sat_lost* counts what the emulation loses, a frame
under its threshold, a queue full, a terminal reset, an aloha packet given
up, a key that moves a pdu from a receiver to another (*moves* of
*sat_cnf.c*). A GSE pdu keeps the count at its first fragment, an RLE frag
id at its last end: a pdu put back wrong while the count did not move is a
fault of the code, a *warn_bound*; otherwise a loss, counted in
*reassembly_lost* alone. A packet it cannot read is a fault too.
*sat_reset_st* flushes every receiver of the bursts of the terminal, the
gateway, on board and its mesh peers, and its rle starts at sequence 0: its
first alpdu is taken whatever its number.

A terminal keeps its aloha packets out within 64 ids of the oldest, the
window of the gateway. A hole there waits until its packet comes or the
terminal gives it up (*sa_gw_gone*), backoffs included: nothing acked is
lost on the way to the lan.

The selftest keeps its warnings instead of logging them, as that of the lte. *sub_sat_system.py* and *sub_sat_link.py* fail on any
KERR of the sat code but its refusals (*item_kerr_none* of *sublib.py*).
