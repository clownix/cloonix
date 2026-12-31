==============================
LTE: from the radio to the lte
==============================

.. container:: inshort l2

   **Level 2, use.** The cellular network from zero: cells, resource blocks, the rate and the
   signal, the core and its tunnel, the voice, the attach, the paging, the handover; each with
   its setting and its demo. The settings are all in :doc:`lte`. **Read before:** :doc:`wired`,
   :doc:`radio`.

An operator covers a country with base stations. Behind them, a core knows every subscriber, gives
each phone its IP address and follows it from cell to cell. LTE is the fourth generation of the 3GPP,
the body of the mobile standards. In cloonix an **lte** is such a network in one item::

    cloonix cli nemo add lte lte1 enbs=2 pdns=1 ues=2
    cloonix cli nemo plug lte1 pdn1 lan_pdn
    cloonix cli nemo plug lte1 ue1 lan_ue1
    cloonix cli nemo plug lte1 ue2 lan_ue2
    cloonix cli nemo cnf lte1 show


The pieces of an LTE network
============================

.. image:: /svg/lte_parts.svg
   :align: center
   :width: 100%

.. code-block:: none

    the phone      the UE, user equipment, with its SIM         ue1 to ue28, a lan each: the
                                                                machine behind it uses it as
                                                                a modem
    the base       the eNodeB, one per site, its cells          enb1 to enb8, inside the item
    the core       the EPC                                      inside the item
      MME          the signalling: attach, keys, moves
      HSS          the subscriptions: an identity, a key
      SGW          the end of the tunnel of each phone
      PGW          gives the address, joins the network
    the network    the PDN, named by its APN                    pdn1 to pdn4, a lan each: its
                                                                servers


The radio: cells and resource blocks
====================================

.. image:: /svg/lte_grid.svg
   :align: center
   :width: 100%

The channel is cut in frequency and in time. The unit is the **resource block**, 180 kHz for half a
millisecond: 50 of them side by side in a channel of 10 MHz, 100 in 20 MHz. Every millisecond, a
**TTI**, the cell gives each block to a phone, and says so in the control region at the head of the
subframe, the PDCCH. Upward, a phone sends in the blocks it was granted, 4 ms later::

    cloonix cli nemo cnf lte1 enb1 bw=20
    cloonix cli nemo cnf lte1 sched=rr

Most bands are **FDD**, one channel for each way. A band of **TDD**, band 40, has one channel for both in
turn: D down, U up, S the change between them.

.. code-block:: none

    tdd=   subframes 0 to 9    down   up
    0      DSUUUDSUUU          2+2S   6
    1      DSUUDDSUUD          4+2S   4
    2      DSUDDDSUDD          6+2S   2
    3      DSUUUDDDDD          6+S    3
    4      DSUUDDDDDD          7+S    2
    5      DSUDDDDDDD          8+S    1
    6      DSUUUDSUUD          3+2S   5

::

    cloonix cli nemo cnf lte1 enb1 earfcn=38950 tdd=5


The radio: SINR, CQI, MCS
=========================

The signal falls by about 37 dB for ten times the distance in a city. The phone measures the power of its
cell, the **RSRP**, and its ratio to the noise and to the other cells, the **SINR**. It reports a **CQI**, 1 to
15: the fastest coding it can read. The cell chooses from it the **MCS**, the modulation (QPSK, 16QAM, 64QAM)
and its redundancy, so the rate:

.. code-block:: none

    one cell alone, 10 MHz, in a city: udp down
    at 100 m    rsrp -60 dBm                 cqi 15   64QAM   35.6 Mbit/s
    at 1500 m   rsrp -104 dBm   sinr 19 dB   cqi 13   64QAM   29.6 Mbit/s
    at 2000 m   rsrp -109 dBm   sinr 14 dB   cqi 11   64QAM   21.3 Mbit/s
    two cells 500 m apart, the other at full load
    at 100 m    rsrp -60 dBm    sinr 23 dB   cqi 14   64QAM   35.5 Mbit/s
    at 200 m    rsrp -71 dBm    sinr 7 dB    cqi 7    16QAM    9.4 Mbit/s
    at 250 m    rsrp -75 dBm    sinr 0 dB    cqi 3    QPSK     3.3 Mbit/s

The neighbours use the same frequency: at the edge of a cell, their load counts more than the distance. A phone
that moves also meets **fading**: the reflections of the signal add and cancel, faster as it goes faster. EPA5 is a
walk, EVA70 a car, ETU300 a train::

    cloonix cli nemo cnf lte1 ue1 x=1500 y=0
    cloonix cli nemo cnf lte1 enb2 load=80
    cloonix cli nemo cnf lte1 ue1 fading=eva70

Demos: *cellular/radio.py*, *sectors.py*, *drone.py*.


HARQ: a block sent again
========================

The phone answers each block with yes or no, 4 ms later. A block lost is sent again, and the phone adds the copies
before it decodes: two bad copies can make a good one. After four, the layer above, RLC, takes over. In the capture:
*lte.ntx > 1*.


The layers of the radio
=======================

.. image:: /svg/lte_stack.svg
   :align: center
   :width: 100%

.. code-block:: none

    MAC     one block a TTI: the data of the bearers, and controls          mac-lte.
    RLC     cuts the packets to the size of the blocks, joins them,         rlc-lte.
            sends again what was lost
    PDCP    numbers, ciphers and checks the packets                         pdcp-lte.
    RRC     the signalling with the cell: connection, handover              lterrc.
    NAS     the signalling with the core: attach, keys, paging              nas-eps.

The last column begins the filters of webshark.


The core: the bearer and its tunnel
===================================

.. image:: /svg/lte_bearer.svg
   :align: center
   :width: 100%

A packet of a phone goes up its radio bearer to the eNodeB, then in a tunnel over UDP, **GTP-U**, to the SGW and the PGW,
which sends it on its network. When the phone moves, the core moves the end of the tunnel, and the address stays. The PGW
hides the phones behind its own address, a nat, as a box at home. In IPv6 there is no nat: each phone gets a /64 of its own,
shared by the machines behind it::

    cloonix cli nemo cnf lte1 pdn1 nat=off
    cloonix cli nemo cnf lte1 pdn1 ipv6=on

Demo: *cellular/dualstack.py*.


The voice: a bearer of its own
==============================

.. image:: /svg/lte_dedicated.svg
   :align: center
   :width: 100%

The default bearer sends again what was lost, as late as it takes. A voice wants the opposite: on time or not at all. The
network gives the phone a second bearer, of class **QCI 1**: served first, each packet sent once, dropped when older than 100
ms. A filter of ports, the **TFT**, says which packets take it::

    cloonix cli nemo cnf lte1 pdn1 bearer=1:udp:10000-20000
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo cnf lte1 ue1 power=on

Demo: *cellular/bearer.py*.


The attach and its keys
=======================

.. image:: /svg/lte_attach.svg
   :align: center
   :width: 100%

The SIM and the HSS share a secret key. When the phone is switched on it gives its identity, the **IMSI**. The core sends a random
number and a token that proves it knows the key; the SIM checks the token and answers with a number that only the key can give. Both
then have the keys that cipher and check the session. The accept brings the address and a temporary identity, the **GUTI**, so the
IMSI does not travel again.

With another key in the SIM, the phone finds the token wrong and stops, *auth_fail*::

    cloonix cli nemo cnf lte1 ue2 usim_k=000102030405060708090a0b0c0d0e0f
    cloonix cli nemo cnf lte1 ue2 power=off
    cloonix cli nemo cnf lte1 ue2 power=on
    cloonix cli nemo cnf lte1 show events


Idle and paging
===============

A radio always on empties a battery. After *inactivity=* ms with nothing to send, 30 s by default, the cell releases the phone: it
is **idle**, keeps its address, and listens once every 1.28 s. A packet for it waits in the core, which **pages** it in every cell; it answers and is connected
again in some tens of ms::

    cloonix cli nemo cnf lte1 inactivity=3000
    cloonix cli nemo cnf lte1 show events

Demos: *cellular/idle.py*, *backhaul.py*, the core behind a satellite.


The handover
============

.. image:: /svg/lte_handover.svg
   :align: center
   :width: 100%

A connected phone measures the cells around. When one has been stronger than its own by some dB for some time, the event **A3**, it reports it.
Its cell prepares the other, sends the phone the order to go, and forwards the packets it holds. The phone keeps its address and loses no
packet. When the handover comes too late the signal falls too low, a **radio link failure**: the phone looks for a cell and connects again, a second
or more without packets::

    cloonix cli nemo cnf lte1 ue1 speed=120 heading=0
    cloonix cli nemo cnf lte1 a3=6

Demos: *cellular/handover.py*; *cellular/phone.py*, from the wifi of a home to the cell.


What is real in an lte
======================

.. code-block:: none

    the bytes of MAC, RLC, PDCP,       as the standards write them
    NAS, GTP-U
    the RRC, S1, X2                    their messages in their order, in an encoding of cloonix
    the SIM, the keys, the ciphers     real
    the radio wave                     not computed: a SINR per block, from the distances, the loads
                                       and the fading
    thousands of phones                28, and load= for the others

To watch it: *cnf lte1 show*, *show events*, *Tune lte* on the canvas, and the capture of the air, *cnf lte1 sniff=on*, where *Ladder* draws the
attach, the paging and the handover message by message.


The words of LTE
================

Those above are in bold where they are explained. The others that *show* and webshark use:

.. code-block:: none

    PRB       a resource block
    RNTI      the identity of a phone on the radio of a cell
    UM AM     RLC sending once, RLC sending again what is lost
