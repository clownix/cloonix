=============================
nr: every setting of the item
=============================

.. container:: inshort l2

   **Level 2, use.** The nr item, the 5G of cloonix: create it, read its state, the slot, the bands, the
   beams, the identity, the slices, the capture, the table of the settings. **Read before:**
   :doc:`fiveg`, which explains the notions, and :doc:`lte`: an nr is the same radio and the same phones,
   and what they share is there.

An *nr* is a whole 5G network in standalone: cells, *gnb1* to *gnb8*, a 5G core, up to 4 data networks and 28
phones.


Create it
=========

On an empty net, which *cloonix cli nemo del all* makes::

    cloonix cli nemo add cnt srv eth=1 trixie
    cloonix cli nemo add cnt pc1 eth=1 trixie
    cloonix cli nemo add cnt pc2 eth=1 trixie
    cloonix cli nemo add nr nr1 gnbs=2 dns=1 ues=2
    cloonix cli nemo plug nr1 dn1 lan_dn
    cloonix cli nemo plug nr1 ue1 lan_ue1
    cloonix cli nemo plug nr1 ue2 lan_ue2
    cloonix cli nemo plug srv eth0 lan_dn
    cloonix cli nemo plug pc1 eth0 lan_ue1
    cloonix cli nemo plug pc2 eth0 lan_ue2

1 to 8 *gnbs*, 1 to 4 *dns*, 1 to 28 *ues*. The cells are 500 m apart, 20 MHz of the band n7 at 30 kHz. The phones register and
open their session by themselves, in 0.1 s. The addresses are those of an lte: 172.16.0.2 for the machine of *ue1*, its gateway
172.16.0.1, the data network at 172.17.0.1::

    cloonix cli nemo cnf srv eth0 ip=172.17.0.2/24
    cloonix cli nemo cnf pc1 eth0 ip=172.16.0.2/24 gw=172.16.0.1
    cloonix cli nemo ssh pc1 "ping -c 3 172.17.0.2"

On the canvas the attachments are *D1* and *U1*.


Read its state
==============

::

    cloonix cli nemo cnf nr1 show

    nr nr1 gnbs=2 dns=1 ues=2 scs=30 sched=pf pf=1 seed=1 pathloss=urban shadow=0 ng_ms=2
      inactivity=30000 inactive=0 cipher=nea0 ho=on a3=3 hyst=0 ttt=480 mcc=001 mnc=01 tac=7
      capture=off lost=0 late=0
    gnb1 power=on x=0 y=0 band=n7 tdd=off bw=20 prb=51 arfcn=531000 tx=46 gain=15 coreset=1 load=0
      ues=1 dl_mbps=0.00 ul_mbps=0.00 dl_tb=189 dl_lost=0 ul_tb=19 ul_lost=2 prach=1 coll=0 ho_in=0
      ho_out=0 pdcch_full=0
    gnb2 power=on x=500 y=0 band=n7 tdd=off bw=20 prb=51 arfcn=531000 tx=46 gain=15 coreset=1 load=0
      ues=1 dl_mbps=0.00 ul_mbps=0.00 dl_tb=189 dl_lost=0 ul_tb=17 ul_lost=0 prach=1 coll=0 ho_in=0
      ho_out=0 pdcch_full=0
    dn1 dnn=internet sst=1 ip=172.17.0.1/24 gw=none pool=172.16.0.0/24 nat=on dns=8.8.8.8 qos=off
      bindings=2 tx_bytes=168 rx_bytes=168 drops=0 ipv6=off
    ue1 power=on connected registered cell=1 rnti=0x46 ip=172.16.0.2 dn=1 session=up x=79.9 y=60.2
      speed=0 heading=0 rsrp=-60.0 sinr=36.6 cqi=15 dl_mbps=0.00 ul_mbps=0.00 tx=2 rx=2 tx_bytes=168
      rx_bytes=168 ho=0 rlf=0 supi=001010000000001 suci=a sst=1
    ue2 power=on connected registered cell=2 rnti=0x46 ip=172.16.0.3 dn=1 session=up x=527.6 y=96.1
      speed=0 heading=0 rsrp=-60.0 sinr=40.4 cqi=15 dl_mbps=0.00 ul_mbps=0.00 tx=2 rx=2 tx_bytes=168
      rx_bytes=168 ho=0 rlf=0 supi=001010000000002 suci=a sst=1

A line each, folded here. The counters are those of an lte, with:

.. code-block:: none

    scs                the spacing of the subcarriers, kHz
    band arfcn bw prb  the band of a cell, its frequency, its width in MHz and in blocks
    tdd                its pattern of slots, off in FDD
    beams              its beams, when more than one; beam and beam_switches of a phone, the
                       one it is on, its changes
    coreset            the symbols of its control region
    session            of a phone: none, asked, up
    supi suci sst      its identity, how it is hidden, the slice it asks for
    dnn sst sd         of a data network: its name, its slice
    qos                its second flow; of a phone: qos=5qi<q>, then b_tx b_rx b_late

The events::

    cloonix cli nemo cnf nr1 show events

    # events of nr nr1, 6
    0.006 connected ue1 gnb1 3
    0.006 connected ue2 gnb2 3
    0.058 register ue1 gnb1 0
    0.058 register ue2 gnb2 0
    0.071 session ue1 gnb1 2
    0.071 session ue2 gnb2 3

.. code-block:: none

    connected  ue<k> gnb<c> <cause>   the causes of the lte, and 8, a UE inactive
                                      out of its area
    register   ue<k> gnb<c> 0         registered with the AMF
    session    ue<k> gnb<c> <a>       its PDU session up, the last byte of its
                                      address
    deregister ue<k> gnb<c> 0         switched off, or deregistered by the core
    inactive   ue<k> gnb<c> 0         released with suspend, RRC_INACTIVE
    resume     ue<k> gnb<c> <cause>   resumed at cell c: 2 a paging, 4 data
    ran_paging ue<k> gnb<c> 0         paged by its cell, by its I-RNTI
    reject     ue<k> gnb<c> <n>       refused: the type of the reject of the
                                      AMF, 0x44 its registration, 0x4d its
                                      service request, 0x58 its
                                      authentication; or the 5GSM cause of its
                                      PDU session refused

*idle*, *paging*, *service*, *handover*, *rlf*, *auth_fail* and *ra_fail* are those of an lte (:doc:`lte`).


The slot, the band, the width
=============================

*scs=* is one for the whole nr: 15 or 30 kHz below 7 GHz, 60 or 120 in the millimetre waves. The slot lasts 1, 0.5, 0.25 or 0.125 ms. A new one restarts
every cell, and the phones connect again::

    cloonix cli nemo cnf nr1 scs=15
    cloonix cli nemo cnf nr1 gnb1 band=n1 bw=25

.. code-block:: none

    band     n1 2140 MHz, n3 1842.5, n7 2655, n28 780.5                     FDD
             n78 3550                                                       TDD
             n258 25875, with scs=60 or 120 only                            TDD

    bw       5    10    15    20    25    30    40    50   100   200  MHz: the resource blocks
    15 kHz   25   52    79    106   133
    30 kHz        24    38    51    65    78    106   133
    60 kHz                                            66   132
    120 kHz                                           32   66    132

*n28* has 30 MHz at most, *n78* 10 at least. *scs=120* takes every cell to n258, 100 MHz, 64 beams; *scs=30* brings each back to its band.

**TDD.** *tdd=* is the pattern of a cell on n78 or n258: D slots down, one S or none, U slots up, 10 U at most, for a period of 0.5, 0.625, 1, 1.25, 2, 2.5, 4, 5 or
10 ms::

    cloonix cli nemo cnf nr1 gnb1 band=n78 tdd=DDDDDDDSUU

**The beams.** *beams=* is 1 or a power of 2: 4 at most below 3 GHz, 8 on n78, 64 on n258. They share 360 degrees, or the 120 of a sector given by *az=*. n beams give 10 log n dB
at the centre of one, and the phone takes the strongest::

    cloonix cli nemo cnf nr1 gnb1 band=n78 beams=8

The place of the phones and of the cells, the power, the load, the fading, the walls, the handover: as in an :doc:`lte`. *ng_ms=* is the delay between the cells and the core.


The identity
============

*suci=* says how a phone hides its identity: *null*, not at all; *a*, the default, with X25519; *b*, with P-256. The keys of the home network are those published with the standard:
they are a lesson, not a protection. *supi=*, *k=*, *opc=* and *usim_k=* are the subscription and the key of the SIM; *cipher=* is *nea0* to *nea3*. A phone of another *mcc* and
*mnc* is served as a roaming one::

    cloonix cli nemo cnf nr1 ue1 suci=null
    cloonix cli nemo cnf nr1 ue1 power=off
    cloonix cli nemo cnf nr1 ue1 power=on


A phone at rest
===============

*inactive=* ms with no packet suspend a phone: it wakes by its cell alone. 0, the default, never does it. *inactivity=* releases it to idle, as in an lte::

    cloonix cli nemo cnf nr1 inactive=3000

A phone that wakes on another cell is set up there through the core.


The slices and the flows
========================

A data network has a name, *dnn=*, and a slice: *sst=*, 1 for the phones (eMBB), 2 for the low latency (URLLC), 3 for the sensors (MIoT), 4 for the cars (V2X), and *sd=*, 6 hex digits. A phone
asks for a network, *dn=*, and a slice, *sst=*::

    cloonix cli nemo add nr nr2 gnbs=1 dns=2 ues=2
    cloonix cli nemo cnf nr2 dn2 dnn=urllc sst=2 sd=000001
    cloonix cli nemo cnf nr2 ue2 dn=2 sst=2

A slice that no data network has is refused at the registration; a network of another slice than the one asked, at the session. The syslog says why.

*qos=<5qi>:<udp|tcp|any>:<port>-<port>* on a data network gives a second flow to these ports, at the next session of each phone. The classes are those of the table of the dedicated bearer of
:doc:`lte`::

    cloonix cli nemo cnf nr2 dn2 qos=1:udp:10000-20000
    cloonix cli nemo cnf nr2 ue2 power=off
    cloonix cli nemo cnf nr2 ue2 power=on

*ipv6=on* works as on a PDN of an lte.


Capture the air
===============

::

    cloonix cli nemo cnf nr1 sniff=on
    cloonix cli nemo sniff nr1 --count
    cloonix cli nemo cnf nr1 sniff=off

As for an lte, with the same buttons, *Ladder* among them. Filters::

    nr.verdict != 0                       what a receiver lost
    nr.ntx > 1                            the blocks sent again
    nr.beam == 3                          the blocks of beam 3
    nr.pucch == 4                         the beam reports
    nrrrc.irnti                           the suspends, resumes and pagings of RRC_INACTIVE
    nrrrc.tdd.slots                       the pattern of a cell of TDD
    nas-5gs.mm.message_type == 0x41       the registration requests
    nas-5gs.mm.suci.scheme_id == 1        the SUCIs of the profile A
    nas-5gs.mm.sst == 2                   the slices of URLLC
    nas-5gs.sm.5qi == 1                   the flows of the voice
    nrng.kind == 20                       the sessions given to a cell
    nrng.kind == 12                       the handover requests over Xn
    pdcp-nr.sdap.qfi == 2                 the packets of the second flow
    gtp.ext_hdr.pdu_ses_cont.qos_flow_id  the flow of each packet in the core


The settings
============

*cnf <nr> key=value ...* sets the nr; *cnf <nr> gnb<k>*, *dn<k>* or *ue<k>* one of its parts. One key refused, and none is taken. *as the lte* means the same values and the same default.

.. code-block:: none

    key          of        default        range
    scs          the nr    30             15 30 kHz of FR1, 60 120 of FR2
    inactive     the nr    0              0 to 3600000 ms, 0 never
    ng_ms        the nr    2              0 to 1000 ms, N2, N3 and Xn
    cipher       the nr    nea0           nea0 nea1 nea2 nea3
    sched pf seed pathloss shadow inactivity ho a3 hyst ttt mcc mnc tac sniff
                 the nr                   as the lte
    band         a gnb     n7             n1 n3 n7 n28 of FDD, n78 of TDD,
                                          n258 of FR2
    tdd          a gnb     DDDSU          D slots, one S or none, U slots, a
                                          period of 0.5 0.625 1 1.25 2 2.5 4
                                          5 10 ms, on n78 and n258
    bw           a gnb     20             5 to 25 MHz at 15 kHz, 10 to 50 at
                                          30 kHz, n28 30 at most, n78 10 at
                                          least; 50 100 at 60, 50 100 200 at
                                          120
    beams        a gnb     1              1, 4 below 3 GHz, 8 on n78, 64 on
                                          n258, a power of 2
    coreset      a gnb     auto           auto 1 2 3
    power x y tx gain az tilt load
                 a gnb                    as a cell of the lte
    dnn          a dn      internet ims mms iot   1 to 31 letters, digits,
                                          dots and dashes
    sst          a dn      1              1 to 255
    sd           a dn      none           none, 6 hex digits
    qos          a dn      off            off, <5qi 1-9>:<udp|tcp|any>:<port>-<port>
    ip gw dns pool nat ipv6 gw6
                 a dn                     as a pdn of the lte
    suci         a ue      a              null a b
    sst          a ue      1              1 to 255
    dn           a ue      1              a dn 1 to dns
    supi         a ue      <mcc><mnc><k>  15 digits
    power x y speed heading alt climb path at loss fading rlf ip k opc usim_k
                 a ue                     as a ue of the lte

The words of LTE that an nr does not know: for *s1_ms* say *ng_ms*, for *earfcn* *band*, for *cfi* *coreset*, for
*apn* *dnn* or *dn*, for *bearer* *qos*, for *imsi* *supi*.

The demos that play them: :doc:`demos-5g`.

Not in an nr:

* a second PDU session for a phone
* MIMO: one layer
* 100 MHz at 30 kHz, and 400 MHz: 133 resource blocks are the most
* a millimetre band other than n258
* a spacing for each cell: *scs=* is that of the item
* a second pattern in a cell, or slots chosen one by one
* a return from *inactive* in another cell without the core: the area is one cell
* a slice with a share of the radio of its own
* the 5G beside an LTE, EN-DC: it is in an :doc:`lte`
