============================
5G: from the radio to the nr
============================

.. container:: inshort l2

   **Level 2, use.** What 5G adds to LTE: the slot, the bands, the two ways in turn, the beams, the
   millimetre waves, the hidden identity, the session, a third state, the slices, the 5G beside an LTE;
   each with its setting and its demo. The settings are all in :doc:`nr`. **Read before:**
   :doc:`cellular`.

5G is the fifth generation of the 3GPP; its radio is called NR. Cells, resource blocks, a core that follows the phone: all
that is LTE. Three things change on the air. Time is counted in slots whose length is chosen. The identity of the phone is
hidden. The phone asks for a network by its name and its slice.

The first standard, Release 15, came in two steps: an NR cell beside an LTE one, the **non-standalone**, in December 2017; NR with a core of its
own, the **standalone**, in June 2018. An **nr** of cloonix is the second, an **lte** with *gnbs=* the first::

    cloonix cli nemo add nr nr1 gnbs=2 dns=2 ues=2
    cloonix cli nemo plug nr1 dn1 lan_dn
    cloonix cli nemo plug nr1 ue1 lan_ue1
    cloonix cli nemo plug nr1 ue2 lan_ue2
    cloonix cli nemo cnf nr1 show


The pieces of a 5G network
==========================

.. image:: /svg/nr_parts.svg
   :align: center
   :width: 100%

.. code-block:: none

    the phone      the UE, its SIM                               ue1 to ue28, a lan each
    the base       the gNB, its cells                            gnb1 to gnb8, inside the item
    the core       the 5GC                                       inside the item
      AMF          the registration, the keys, the moves
      SMF          opens the sessions, gives the addresses
      UPF          the end of the tunnel, the nat, the network
      AUSF, UDM    the subscriptions, the hidden identities
    the network    the DN, named by its DNN, of one slice        dn1 to dn4, a lan each

In a real core each function is a server and they speak HTTP/2; in an nr they are parts of one program. The cells speak NGAP to the AMF, Xn to each
other, and carry the data in GTP-U.


The slot
========

LTE has one spacing between its subcarriers, 15 kHz, and one unit of time, 1 ms. NR has a family: a spacing twice as wide gives symbols, and a **slot** of 14 symbols, twice as short:

.. code-block:: none

    spacing   slot        for                      in an nr
    15 kHz    1 ms        the low bands            scs=15
    30 kHz    0.5 ms      the mid band, n78        scs=30
    60 kHz    0.25 ms     both                     scs=60
    120 kHz   0.125 ms    the millimetre waves     scs=120

A grant, a block, its answer: each takes a slot, so at 30 kHz a ping is about a third faster than at 15. The price is the width: a resource block is always 12 subcarriers, so half as many fit in a
channel, 51 in 20 MHz against 106::

    cloonix cli nemo cnf nr1 scs=15
    cloonix cli nemo cnf nr1 scs=30
    cloonix cli nemo cnf nr1 gnb1 bw=40

Demo: *5g/numerology.py*.


The bands, and the millimetre waves
===================================

**FR1** is below 7.125 GHz: the bands of LTE, n1, n3, n7, n28, and a new one around 3.5 GHz, n78. **FR2** is above 24.25 GHz, the millimetre waves, with channels of hundreds of MHz: n258 is the 26 GHz of
Europe.

The higher the frequency, the shorter the way: 17 dB more are lost at 26 GHz than at 3.5 in the open, and a wall of glass and concrete costs 22 dB instead of 17, a coated glass 42 instead of 31. The beams make up for the street; nothing
makes up for the wall. Such a cell serves a square or a stadium, and a phone that goes indoors returns to the mid band::

    cloonix cli nemo cnf nr1 scs=120
    cloonix cli nemo cnf nr1 gnb1 bw=200
    cloonix cli nemo cnf nr1 ue1 indoor=low

Demo: *5g/mmwave.py*.


TDD: the slots of each way
==========================

n78 and n258 have one channel for both ways, in turn. The **pattern** of a cell is a period of slots: D down, S the change, U up. Each way has the share of its slots, and a packet waits for a slot of its way:

.. code-block:: none

    pattern       period at 30 kHz   down   up    for
    DDDSU         2.5 ms             3+S    1     most networks
    DDDDDDDSUU    5 ms               7+S    2     a network beside a TD-LTE
    DSUUU         2.5 ms             1+S    3     the way up first: cameras

::

    cloonix cli nemo cnf nr1 scs=30
    cloonix cli nemo cnf nr1 gnb1 band=n78
    cloonix cli nemo cnf nr1 gnb1 tdd=DSUUU

Demo: *5g/tdd.py*.


The beams
=========

A cell of LTE sends the same power everywhere. A cell of NR can sweep **beams**: the phone measures them, stays on the strongest, reports it as it moves, and gets its data there. n beams put 10 log n dB more where the phone is. The gain
counts most at the edge of a cell, since the beams of the neighbours point to their own phones::

    cloonix cli nemo cnf nr1 gnb1 band=n78 beams=8

Demo: *5g/beams.py*.


The hidden identity: SUPI and SUCI
==================================

The identity of a subscriber is the **SUPI**, the IMSI of LTE. LTE sends it in clear at the first attach, and a false base station, an IMSI catcher, asks every phone around for it. 5G sends a **SUCI**: the country and the network in clear, the
subscriber ciphered with the public key of the home network. The phone draws a new key each time: two SUCIs of one phone are not alike, and only the home network can open them:

.. code-block:: none

    suci=null    in clear: test networks, emergency calls
    suci=a       profile A: X25519, then AES-128 and a check of 8 bytes
    suci=b       profile B: the same on the curve P-256

::

    cloonix cli nemo cnf nr1 ue1 suci=null
    cloonix cli nemo cnf nr1 ue1 power=off
    cloonix cli nemo cnf nr1 ue1 power=on

The SIM and the network then prove themselves to each other as in LTE, **5G AKA**, with a longer chain of keys. Demo: *5g/registration.py*.


The registration and the session
================================

A phone first **registers**: its SUCI, the keys, a temporary identity, the slices it may use. It has no address yet. Then it asks for a **PDU session** in a data network, and gets its address. LTE did both at once. *cnf nr1 show events* gives the
steps:

.. code-block:: none

    0.006 connected ue1 gnb1 3        connected to its cell
    0.058 register ue1 gnb1 0         registered
    0.071 session ue1 gnb1 2          the session is up, 172.16.0.2

The handover is the one of LTE, the two cells agreeing over **Xn**. Demo: *5g/xn.py*.


A third state: RRC_INACTIVE
===========================

An idle phone wakes slowly: its first packet waits for the cell, then the core, then the keys. In **RRC_INACTIVE** the cell keeps all that it knows of the phone, and gives it a number, the **I-RNTI**. The phone sleeps the same way, and comes back in one exchange
with its cell; the core is not asked. A packet for it is held by the cell, which pages it alone::

    cloonix cli nemo cnf nr1 inactive=3000
    cloonix cli nemo cnf nr1 show events

Demo: *5g/inactive.py*.


The slices and the flows
========================

A **slice** is a network of its own inside one 5G network: its data network, its addresses, its quality. Its name, the **S-NSSAI**, is a type, SST: 1 for the phones, 2 for the low latency, 3 for the sensors, 4 for the cars; and a number, SD, to tell two
slices of one type apart. Operators sell them: the cameras of a stadium, the terminals of a port::

    cloonix cli nemo cnf nr1 dn2 dnn=urllc sst=2 sd=000001
    cloonix cli nemo cnf nr1 ue2 dn=2 sst=2

Inside a session the packets travel in **flows**, marked by a number, the **QFI**. The class of a flow is its **5QI**, the QCI of LTE: 9 the default, 1 the voice::

    cloonix cli nemo cnf nr1 dn2 qos=1:udp:10000-20000

Demo: *5g/slicing.py*.


The first 5G: EN-DC
===================

The networks of 2019 kept the core of LTE. An NR cell, the **en-gNB**, stands beside an LTE one. The phone is connected to LTE; when it hears the NR cell over a threshold, the event **B1**, it reports it, and its cell gives it a second radio there. Its data goes on NR, its
signalling stays on LTE. When the NR leg fails, the data comes back to LTE and the call goes on. In cloonix, the en-gNBs are cells of an :doc:`lte`::

    cloonix cli nemo add lte lte1 enbs=1 gnbs=1 pdns=1 ues=1
    cloonix cli nemo cnf lte1 endc=on b1=-110

Demo: *5g/nsa.py*.


What is real in an nr
=====================

.. code-block:: none

    the bytes of MAC, RLC, PDCP,       as the standards write them
    SDAP, NAS, GTP-U
    the RRC, NGAP, XnAP                their messages in their order, in an encoding of cloonix
    the SUCI, the keys, the ciphers    real, the keys of the home network those published with the
                                       standard
    the radio wave                     not computed: a SINR per block, as in an lte
    a beam                             a gain by its angle; no antenna, no reflection
    a slice                            a data network, its addresses, its flows; not a share of the
                                       radio


The words of 5G
===============

Those above are in bold where they are explained. The others that *show* and webshark use:

.. code-block:: none

    ECIES        the encryption of the SUCI, by a key of the home network
    SDAP         the layer that marks the flows, above PDCP
    SSB          the signal that a phone looks for, swept on the beams
