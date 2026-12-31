===============================
lte: every setting of the item
===============================

.. container:: inshort l2

   **Level 2, use.** The lte item: create it, read its state, the radio, the core, the voice, IPv6, the
   handover, the 5G beside it, the capture, the table of the settings. **Read before:** :doc:`cellular`,
   which explains the notions.

An *lte* is a whole cellular network: cells, a core, phones. Every millisecond each cell sends its blocks, built
byte for byte, and each phone reads them or loses them by the signal of its place.

.. image:: /svg/lte_system.svg
   :align: center
   :width: 100%


Create it
=========

On an empty net, which *cloonix cli nemo del all* makes::

    cloonix cli nemo add cnt srv eth=1 trixie
    cloonix cli nemo add cnt pc1 eth=1 trixie
    cloonix cli nemo add cnt pc2 eth=1 trixie
    cloonix cli nemo add lte lte1 enbs=2 pdns=1 ues=2
    cloonix cli nemo plug lte1 pdn1 lan_pdn
    cloonix cli nemo plug lte1 ue1 lan_ue1
    cloonix cli nemo plug lte1 ue2 lan_ue2
    cloonix cli nemo plug srv eth0 lan_pdn
    cloonix cli nemo plug pc1 eth0 lan_ue1
    cloonix cli nemo plug pc2 eth0 lan_ue2

1 to 8 cells, *enbs*; 1 to 4 networks, *pdns*; 1 to 28 phones, *ues*. The cells stand on a line, 500 m apart, *enb1* at x=0. Each
phone starts 100 m from a cell and attaches by itself, in 0.1 s.

On the lan of a phone, the machine behind it uses the address of the phone: 172.16.0.2 for *ue1*, 172.16.0.3 for *ue2*, and the
gateway 172.16.0.1. On the lan of *pdn1*, the network is at 172.17.0.1, the servers beside it. For *pdn2*: 172.16.1.x and
172.17.1.1::

    cloonix cli nemo cnf srv eth0 ip=172.17.0.2/24
    cloonix cli nemo cnf pc1 eth0 ip=172.16.0.2/24 gw=172.16.0.1
    cloonix cli nemo ssh pc1 "ping -c 3 172.17.0.2"

*dhclient eth0* does it in a guest that has a dhcp client. A packet that leaves with another address is dropped, and counted in
*spoof*. To go further than the lan of the PDN, *gw=* gives the PDN its router. On the canvas the attachments are *P1* and *U1*.


Read its state
==============

::

    cloonix cli nemo cnf lte1 show

    lte lte1 enbs=2 pdns=1 ues=2 sched=pf pf=1 seed=1 pathloss=urban shadow=0 s1_ms=2
      inactivity=30000 cipher=eea0 ho=on a3=3 hyst=0 ttt=480 mcc=001 mnc=01 tac=7 capture=off lost=0
      late=0
    enb1 power=on x=0 y=0 bw=10 prb=50 earfcn=3350 tdd=off tx=46 gain=15 tm=1 cfi=1 load=0 ues=1
      dl_mbps=0.00 ul_mbps=0.00 dl_tb=157 dl_lost=0 ul_tb=13 ul_lost=0 prach=1 coll=0 ho_in=0
      ho_out=0 pdcch_full=0
    enb2 power=on x=500 y=0 bw=10 prb=50 earfcn=3350 tdd=off tx=46 gain=15 tm=1 cfi=1 load=0 ues=1
      dl_mbps=0.00 ul_mbps=0.00 dl_tb=157 dl_lost=0 ul_tb=12 ul_lost=0 prach=1 coll=0 ho_in=0
      ho_out=0 pdcch_full=0
    pdn1 apn=internet ip=172.17.0.1/24 gw=none pool=172.16.0.0/24 nat=on dns=8.8.8.8 bearer=off
      bindings=2 tx_bytes=168 rx_bytes=168 drops=0 ipv6=off
    ue1 power=on connected registered cell=1 rnti=0x46 ip=172.16.0.2 apn=1 x=79.9 y=60.2 speed=0
      heading=0 rsrp=-60.0 sinr=35.8 cqi=15 dl_mbps=0.00 ul_mbps=0.00 tx=1 rx=1 tx_bytes=84
      rx_bytes=84 ho=0 rlf=0 imsi=001010000000001
    ue2 power=on connected registered cell=2 rnti=0x46 ip=172.16.0.3 apn=1 x=527.6 y=96.1 speed=0
      heading=0 rsrp=-60.0 sinr=40.4 cqi=15 dl_mbps=0.00 ul_mbps=0.00 tx=1 rx=1 tx_bytes=84
      rx_bytes=84 ho=0 rlf=0 imsi=001010000000002

A line each, folded here. The first things to look at, on the line of a phone: *connected registered*; *cell*; *rsrp* and *sinr*, its signal; *cqi*, 15 the highest;
*dl_mbps* and *ul_mbps*; *ho* and *rlf*, its handovers and its lost links.

.. code-block:: none

    lost               packets the lte gave up
    late               times its clock started again: the host is too busy
    prb cfi            of a cell: its resource blocks, the symbols of its control region
    ues                of a cell: the phones connected
    dl_tb dl_lost      blocks sent down, lost after their last copy; ul_ the same up
    prach coll         random accesses heard, collided
    ho_in ho_out       handovers in and out
    pdcch_full         orders that found no room in the control region
    bindings drops     of a pdn: its nat entries, the packets for a phone not there
    off idle connecting connected handover    the radio of a phone
    deregistered authenticating securing accepting registered    its state with the core
    alt climb rsrp_cells    of a phone in flight: its height, its climb, its signal from each cell
    waiting noconn spoof    of the machine behind a phone: packets waiting, dropped with no
                       connection, dropped for a wrong address
    paged page_lost    times it was paged, packets given up with no answer
    b_tx b_rx b_late   its packets on the dedicated bearer, those dropped too old

A setting that is not at its default is added to the line. *Tune lte*, in the menu of the item on the canvas, draws the signal, the
rates, the heights and the losses of the last 3 minutes.

**The events**, the last ones with their time in seconds::

    cloonix cli nemo cnf lte1 show events

    # events of lte lte1, 4
    0.011 connected ue1 enb1 3
    0.011 connected ue2 enb2 3
    0.115 attach ue1 enb1 2
    0.115 attach ue2 enb2 3

.. code-block:: none

    connected ue<k> enb<c> <cause>   an rrc connection, its cause: 2 a paging,
                                     3 signalling, 4 data
    attach    ue<k> enb<c> <a>       registered, the last byte of its address
    detach    ue<k> enb<c> 0         switched off, or detached by the core
    idle      ue<k> enb<c> 0         released, its connection idle
    paging    ue<k> enb0 <n>         paged, n pagings before
    service   ue<k> enb<c> 0         a service request, connected again
    handover  ue<k> enb<c> <from>    handed over into cell c
    rlf       ue<k> enb<c> <why>     a radio link failure: 1 a SINR too low
                                     for 1 s, 2 a random access with no
                                     answer, 3 a handover not completed,
                                     4 the rlc gave up, 5 its cell restarted
    reject    ue<k> enb<c> <msg>     refused by the core
    auth_fail ue<k> enb<c> <cause>   20 the mac of the network is not that of
                                     its sim, 21 a sequence out of range
    ra_fail   ue<k> enb<c> <rrc>     a random access with no answer
    scg_add   ue<k> gnb<c> 0         its secondary cell group up at gnb c
    scg_release ue<k> gnb<c> <why>   its secondary cell group gone: 0
                                     released by the network, 1 t310 of its
                                     NR leg, 2 a random access with no
                                     answer, 3 gnb c never reached, 4 the
                                     rlc gave up


The place of the cells and the phones
=====================================

::

    cloonix cli nemo cnf lte1 ue1 x=1500 y=0
    cloonix cli nemo cnf lte1 ue1 speed=60 heading=180
    cloonix cli nemo cnf lte1 ue1 path=car.txt
    cloonix cli nemo cnf lte1 ue1 alt=120
    cloonix cli nemo cnf lte1 ue1 climb=5
    cloonix cli nemo cnf lte1 ue1 indoor=high

Metres, km/h, degrees from x. A path is a file of seconds and places, *loop* to go round::

    # the file car.txt
    0    0    50
    30   1000 50
    60   0    50
    loop

**With a machine of the map.** *at=<machine>* puts the phone where that machine is on the map of the net (:doc:`radio`) and moves it with it. A
place given by hand ends it::

    cloonix cli nemo cnf pc1 map x=0 y=0 speed=50 heading=0
    cloonix cli nemo cnf lte1 ue1 at=pc1
    cloonix cli nemo dump map


The radio
=========

**The loss of the distance**, *pathloss=*:

.. code-block:: none

    urban   a city, the default               TR 36.942
    rural   the country                       TR 36.942
    free    free space
    uma     a city, by the models of 5G       TR 38.901, a mast of 25 m
    rma     the country                       TR 38.901, a mast of 35 m
    umi     a street of small cells           TR 38.901, a mast of 10 m

*shadow=* adds a random part, in dB. *indoor=low* or *high* adds the walls, some 16 and 29 dB at 2.7 GHz. In flight, *alt=*, a phone sees every
mast: its signal rises, and its SINR falls by the load of the others (TR 36.777).

**The cell.** *tx=* its power in dBm, *gain=* its antenna in dBi, *load=* the share of its blocks taken by phones that are not there. *bw=* is 1.4, 3, 5, 10,
15 or 20 MHz. *tm=* is the antennas: 1, 2 for more robustness, 3 for twice the rate when the SINR is over 10 dB::

    cloonix cli nemo cnf lte1 enb1 bw=20 tm=3
    cloonix cli nemo cnf lte1 enb2 load=50

*earfcn=* gives the band, an earfcn of band 40 a cell of TDD, *tdd=* its configuration. A new *bw=*, *tm=*, *earfcn=* or *tdd=* restarts the cell: its phones
lose their link and connect again.

**The sectors.** *az=* turns the antenna toward an azimuth, *tilt=* points it down. Three cells at one place are the three sectors of a mast::

    cloonix cli nemo add lte lte2 enbs=3 pdns=1 ues=1
    cloonix cli nemo cnf lte2 enb1 x=0 y=0 az=0
    cloonix cli nemo cnf lte2 enb2 x=0 y=0 az=120
    cloonix cli nemo cnf lte2 enb3 x=0 y=0 az=240
    cloonix cli nemo cnf lte2 enb1 tilt=8

**The rate** follows the SINR of each block, in dB::

    cqi     1     2     3     4     5     6     7     8     9    10    11    12    13    14    15
    sinr  -6.7  -4.7  -2.3   0.2   2.4   4.3   5.9   8.1  10.3  11.7  14.1  16.3  18.7  21.0  22.7
          QPSK                                16QAM             64QAM

*fading=* moves it, *epa5* a walk, *eva70* a car, *etu300* a train. *sched=pf* shares the blocks by proportional fairness, *pf=* between 0, the highest rate first, and
2, the slow ones favoured; *sched=rr* serves in turn.

**To break it.** *loss=* loses that percent of the blocks of a phone. *rlf=<on ms>:<off ms>* cuts its radio at intervals, a tunnel. *power=off* switches off a phone, or a
cell. Under -8 dB for 1 s, a link fails.


The core
========

*imsi=*, *k=* and *opc=* are the subscription of a phone; *usim_k=* gives its SIM another key, and its attach is refused. *apn=* names the PDN it uses, *ip=* gives it a
fixed address. *mcc=*, *mnc=*, *tac=* are the identity of the network. *cipher=* is *eea0*, none, *eea1* (SNOW 3G), *eea2* (AES) or *eea3* (ZUC), from the next attach.

*s1_ms=* is the delay between the cells and the core, 2 ms, up to a second for a cell behind a satellite.

**Idle.** After *inactivity=* ms with no packet, 30000, a phone is released. A packet for it makes the core page it, twice; with no answer the packet is lost,
*page_lost*. 0 keeps every phone connected. With *nat=on* a server reaches a phone only in answer to it; *nat=off* and a route let it speak first::

    cloonix cli nemo cnf lte1 inactivity=3000
    cloonix cli nemo cnf lte1 pdn1 nat=off
    cloonix cli nemo ssh srv "ip route add 172.16.0.0/24 via 172.17.0.1"
    cloonix cli nemo ssh srv "ping -c 3 172.16.0.2"


The dedicated bearer
====================

*bearer=<qci>:<udp|tcp|any>:<port>-<port>* on a PDN gives each of its phones a second bearer, for the packets of these ports, the phone's or its peer's. It comes at the next
attach::

    cloonix cli nemo cnf lte1 pdn1 bearer=1:udp:10000-20000
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo cnf lte1 ue1 power=on

.. code-block:: none

    qci  priority  delay budget  lost packets   of
    1    2         100 ms        lost           the voice, a guaranteed bit rate
    2    4         150 ms        lost           the video of a call, a guaranteed bit rate
    3    3         50 ms         lost           the games, a guaranteed bit rate
    4    5         300 ms        sent again     the video buffered, a guaranteed bit rate
    5    1         100 ms        sent again     the signalling of the IMS
    6    6         300 ms        sent again     the video buffered, tcp
    7    7         100 ms        lost           the voice and the video live
    8    8         300 ms        sent again     tcp
    9    9         300 ms        sent again     tcp, the default bearer

A packet older than its budget is dropped, *b_late*. The guaranteed rate is in the request and is not held by the cell, which serves by priority.


IPv6
====

*ipv6=on* on a PDN gives each phone a /64 beside its IPv4 address, from its next attach. The modem announces it on its lan, and the machines there make their addresses in some two seconds; no
nat. *gw6=* is the ipv6 router of the PDN.

.. code-block:: none

    pdn1    the network at fd17::1/64, the servers beside it; pdn2 at fd17:0:1::1
    ue1     fd16:0:0:1::/64 on pdn1; ue2 fd16:0:0:2::/64

::

    cloonix cli nemo cnf lte1 pdn1 ipv6=on
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo cnf lte1 ue1 power=on
    cloonix cli nemo ssh srv "ip -6 addr add fd17::2/64 dev eth0"
    cloonix cli nemo ssh srv "ip -6 route add fd16::/48 via fd17::1"
    cloonix cli nemo ssh pc1 "sleep 3; ping -6 -c 3 fd17::2"


The handover
============

A phone goes to another cell when its signal there is *a3=* + *hyst=* dB better for *ttt=* ms: 3, 0 and 480. *ho=off* keeps it where it is until its link fails::

    cloonix cli nemo cnf lte1 ue1 speed=120 heading=0
    cloonix cli nemo cnf lte1 a3=6 ttt=1280
    cloonix cli nemo cnf lte1 show events


EN-DC: the 5G beside the LTE
============================

The first 5G: the phone stays on LTE and its core, and gets a second radio on a 5G cell, the en-gNB, for its data (:doc:`fiveg`). *gnbs=* adds 1 to 7 of them, each on the mast of
the eNB of its number, 8 cells in all and 14 phones at most::

    cloonix cli nemo add lte lte3 enbs=1 gnbs=1 pdns=1 ues=1
    cloonix cli nemo cnf lte3 show
    cloonix cli nemo cnf lte3 endc=off
    cloonix cli nemo cnf lte3 endc=on b1=-100
    cloonix cli nemo cnf lte3 gnb1 tx=30 bw=25

A phone that hears an en-gNB over *b1=* dBm gets it: *endc=up* on its line, with *nr_rsrp* and *nr_sinr*. When that leg fails, its data comes back to LTE. *scg_add* and
*scg_lost* count both. An en-gNB takes the keys of the cell of an :doc:`nr`, on the bands below 7 GHz, and is at 15 kHz.


Capture the air
===============

::

    cloonix cli nemo cnf lte1 sniff=on
    cloonix cli nemo sniff lte1 --count
    cloonix cli nemo cnf lte1 sniff=off

Or *Sniff on* in the menu of the item on the canvas. It holds every block of the air at its receiver, read or lost, and every message of the core. *cnf lte1 ue1 sniff=on* captures the
lan of a phone instead. webshark puts the ip packets back whole. The buttons above the list: *Signalling*, *No SI*, *Core*, *HARQ*, *Losses*, and *Ladder*, the messages drawn in time between
the phones, the cells and the core. Filters::

    lte.verdict != 0                    what a receiver lost
    lte.ntx > 1                         the blocks sent again
    lte.rnti_kind == 2                  the pagings
    nas-eps.nas_msg_emm_type == 0x41    the attach requests
    lterrc.type == 35                   the reconfigurations of the radio
    ltes1.kind == 12                    the handover requests over X2
    ltes1.kind == 18                    the requests of the dedicated bearers
    mac-lte.dlsch.lcid == 4             the voice on the air
    rlc-lte.am.fi != 0 && icmp          the pings put back from their pieces
    pdcp-lte.ciphered                   what cipher= hides


The settings
============

*cnf <lte> key=value ...* sets the lte; *cnf <lte> enb<k>*, *gnb<k>*, *pdn<k>* or *ue<k>* one of its parts. One key refused, and none is taken.

.. code-block:: none

    key          of        default        range
    sched        the lte   pf             pf rr
    pf           the lte   1              0 to 2
    seed         the lte   1              0 to 4294967295, the random draws
    pathloss     the lte   urban          urban rural free uma rma umi
    shadow       the lte   0              0 to 20 dB
    s1_ms        the lte   2              0 to 1000 ms
    inactivity   the lte   30000          0 to 3600000 ms, 0 never
    cipher       the lte   eea0           eea0 eea1 eea2 eea3
    ho           the lte   on             on off
    a3           the lte   3              -15 to 15 dB
    hyst         the lte   0              0 to 15 dB
    ttt          the lte   480            0 40 64 80 100 128 160 256 320 480 512
                                          640 1024 1280 2560 5120 ms
    mcc          the lte   001            3 digits
    mnc          the lte   01             2 digits
    tac          the lte   7              0 to 65535
    endc         the lte   on             on off, with gnbs= only
    b1           the lte   -110           -140 to -44 dBm, with gnbs= only
    sniff        the lte   off            off on, its air captured
    power        a cell    on             on off
    x y          a cell    (k-1)*500 0    -100000 to 100000 m
    tx           a cell    46             0 to 60 dBm
    gain         a cell    15             0 to 30 dBi
    az           a cell    off            off, 0 to 359 degrees, 0 toward x
    tilt         a cell    off            off, 0 to 30 degrees down
    bw           a cell    10             1.4 3 5 10 15 20 MHz
    earfcn       a cell    3350           a downlink earfcn of band 1, 3, 7, 8,
                                          20 or 28 of FDD, 40 of TDD
    tdd          a cell    2              0 to 6, the configuration of a cell
                                          of band 40
    tm           a cell    1              1 2 3
    cfi          a cell    auto           auto 1 2 3
    load         a cell    0              0 to 100 %
    band         a gnb     n78            n1 n3 n7 n28 of FDD, n78 of TDD
    tdd          a gnb     DDDSU          D, S and U slots, on n78
    bw           a gnb     20             5 to 25 MHz
    beams        a gnb     1              1, 4 below 3 GHz, 8 on n78
    coreset      a gnb     auto           auto, 1 to 3 symbols
    apn          a pdn     internet ims mms iot   1 to 31 letters, digits, dots
                                          and dashes
    ip           a pdn     172.17.<k-1>.1/24      an address/length
    gw           a pdn     none           an address or none
    dns          a pdn     8.8.8.8        an address
    pool         a pdn     172.16.<k-1>.0/24      an address/length
    nat          a pdn     on             on off
    bearer       a pdn     off            off, <qci 1-9>:<udp|tcp|any>:<port>-<port>
    ipv6         a pdn     off            on off, from the next attach of its ues
    gw6          a pdn     none           an ipv6 address or none
    power        a ue      on             on off
    x y          a ue      100 m from a cell      -100000 to 100000 m
    speed        a ue      0              0 to 500 km/h
    heading      a ue      0              0 to 360 degrees, 0 toward x
    alt          a ue      0              0 to 15000 m above the ground
    climb        a ue      0              -100 to 100 m/s, up or down
    path         a ue      off            off, a file
    at           a ue      off            off, a cnt or a kvm of the net
    loss         a ue      0              0 to 100 %
    indoor       a ue      off            off low high
    fading       a ue      off            off epa5 eva70 etu300
    rlf          a ue      off            off, <on ms>:<off ms>
    apn          a ue      1              a pdn 1 to pdns
    ip           a ue      dynamic        dynamic, an address
    imsi         a ue      <mcc><mnc><k>  15 digits
    k opc        a ue      00112233445566778899aabbccddeeff
                           63bfa50ee6523365ff14c1f45f88737d   32 hex digits
    usim_k       a ue      same           same, 32 hex digits

*Tune lte* on the canvas takes the same words, *ue1 speed=50 heading=0*, and *File* gives the file of a path.

The demos that play them: :doc:`demos-cellular`.

Not in an lte:

* carrier aggregation: one carrier per cell
* a second dedicated bearer for a phone, or one opened by a call
* the guaranteed bit rate of a bearer: it is asked for, not held; the cell serves the bearer by its priority
* a bearer split between LTE and 5G: it goes by one of them
* a PDN of IPv6 alone, a DNS server given in IPv6, the delegation of a prefix
