===============================
sat: every setting of the item
===============================

.. container:: inshort l2

   **Level 2, use.** The sat item: create it, read its state, star and mesh, the way down, the way
   up, fades, orbits, on-board switching, the capture, the table of the settings.
   **Read before:** :doc:`satellites`, which explains the notions.

A *sat* is a whole satellite system: gateways, terminals, the satellite between them. It sends the
frames of DVB-S2 (or DVB-S2X) down and the bursts of DVB-RCS2 up, built byte for byte, and loses the
one whose signal is too low for its modcod.

.. image:: /svg/sat_system.svg
   :align: center
   :width: 100%


Create it
=========

On an empty net, which *cloonix cli nemo del all* makes::

    cloonix cli nemo add cnt srv eth=1 trixie
    cloonix cli nemo add cnt pc1 eth=1 trixie
    cloonix cli nemo add cnt pc2 eth=1 trixie
    cloonix cli nemo add sat sat1 gateways=1 terminals=2
    cloonix cli nemo plug sat1 gw1 lan_gw
    cloonix cli nemo plug sat1 st1 lan_st1
    cloonix cli nemo plug sat1 st2 lan_st2
    cloonix cli nemo plug srv eth0 lan_gw
    cloonix cli nemo plug pc1 eth0 lan_st1
    cloonix cli nemo plug pc2 eth0 lan_st2

1 to 4 gateways, 1 to 28 terminals. Each is on a lan of its own; two gateways on one lan are joined by the
ground. The sat carries ethernet frames, so one subnet covers all its lans, as with a switch. The terminals
log on by themselves in half a second. On the canvas the attachments are *G1* and *T1*. An address on each machine, then a ping: half a
second, and a second for the first, which asks for the mac too::

    cloonix cli nemo cnf srv eth0 ip=10.0.0.1/24
    cloonix cli nemo cnf pc1 eth0 ip=10.0.0.11/24
    cloonix cli nemo cnf pc2 eth0 ip=10.0.0.12/24
    cloonix cli nemo ssh pc1 "ping -c 3 10.0.0.1"

A setting is given to the whole sat, or to one gateway or terminal::

    cloonix cli nemo cnf sat1 topology=star
    cloonix cli nemo cnf sat1 st2 fade_down=8


Read its state
==============

::

    cloonix cli nemo cnf sat1 show

    sat sat1 topology=star fwd_ms=10 rtn_ms=26.5 sync=1000 fwd_margin=0 rtn_margin=0 rle_crc=off
      capture=off reassembly_lost=0 isl_delay=0
    gw1 fwd_mode=transparent rtn_mode=transparent cn_up=20.00 cn_down=20.00 delay=125.0 fwd_bw=54000
      fwd_ro=0.35 rtn_bw=48000 rtn_ro=0.2 burst=536 slots=1977 aloha_slots=0 fca=0 isl=off
      fwd_mc=1-28 rtn_wf=3-22 bbframes=42 uplink_lost=0 queued=0 drops=0 tx_bytes=4100 rx_bytes=200
    st1 spot=1 access=dama logged cn_up=20.00 cn_down=20.00 delay=125.0 fwd_cn=16.99
      modcod=32APSK-9/10 rtn_cn=16.99 wf=12:16QAM-5/6 slots=52 fwd_ok=22 fwd_lost=0 rtn_ok=44
      rtn_lost=0 tx=21 rx=22 queued=0 drops=0 tx_bytes=4100 rx_bytes=4200
    st2 spot=1 access=dama logged cn_up=20.00 cn_down=12.00 delay=125.0 fwd_cn=11.36
      modcod=16APSK-4/5 rtn_cn=16.99 wf=12:16QAM-5/6 slots=52 fwd_ok=22 fwd_lost=0 rtn_ok=4
      rtn_lost=0 tx=1 rx=22 queued=0 drops=0 tx_bytes=100 rx_bytes=4200 fade_down=8

A line each, folded here. The first things to look at: *logged*; *fwd_cn* and *modcod*, the signal and the rate toward the terminal;
*rtn_cn* and *wf*, the same from it; *fwd_lost* and *rtn_lost*, the frames too weak to be read; *drops*, the
frames a full queue refused.

.. code-block:: none

    cn_up cn_down      the c/n of the two links of the station now, fade included, dB
    delay              ms from the station to the satellite now
    slots              gw: the slots of a superframe; st: those it got last
    queued drops       frames waiting, frames dropped at a full queue
    tx_bytes rx_bytes  bytes taken from its lan, given to its lan
    bbframes           BBFrames the gateway sent
    uplink_lost        its BBFrames lost on the way up, when the satellite decodes
    logged logon off   the state of the terminal
    scpc_modcod        the modcod of its own carrier
    sa_ok sa_coll sa_drop   aloha packets acked, timed out, given up
    mesh_ok mesh_lost  bursts of the other terminals, read and lost
    reassembly_lost    frames that could not be put back whole
    simulated          the terminals of dama_simu logged on

A fade, a queue, a group, a *vcm=* that is not at its default is added to the line. *cloonix cli nemo dump commands* gives
every setting you made. *Tune sat*, in the menu of the item on the canvas, draws the signal, the rates and the losses of
the last 3 minutes.


Star and mesh
=============

.. image:: /svg/sat_topology.svg
   :align: center
   :width: 100%

::

    cloonix cli nemo cnf sat1 st2 fade_down=0
    cloonix cli nemo cnf sat1 topology=mesh
    cloonix cli nemo ssh pc1 "ping -c 3 10.0.0.12"
    cloonix cli nemo cnf sat1 topology=star

**star**, the default: all that a terminal sends goes to the gateway. From *pc1* to *pc2* the packet crosses four
times, 500 ms, and a ping takes 1 s. **mesh**: the satellite sends the burst down to the other terminals of the beam
too, two crossings, 250 ms. A fade of the terminal that receives can lose there a burst that the gateway reads:
*mesh_lost*. Aloha and scpc still go by the gateway. Demo: *cloonix/sat.py*.


The way down: the signal and the modcod
=======================================

Each station has a c/n toward the satellite, *up*, and from it, *down*, 20 dB each. The two add their noise: 20 and
20 make 16.99 dB. For each terminal the gateway takes the fastest modcod that its last report allows, less
*fwd_margin*::

    clear sky, 20 dB up and 20 dB down     16.99 dB   32APSK-9/10   about 178 Mbit/s
    fade_down=8                            11.36 dB   16APSK-4/5    about 127 Mbit/s
    under -2.35 dB                                    nothing decoded

.. image:: /svg/sat_acm.svg
   :align: center
   :width: 100%

A terminal reports every *sync* ms, and the report takes 250 ms: when a fade deepens fast, frames are lost, unless a
margin is kept::

    cloonix cli nemo cnf sat1 fwd_margin=3

*fwd_mc* is the list of the modcods allowed, 1 to 28 for DVB-S2, 29 to 66 for DVB-S2X. A file changes the efficiency
or the threshold of some, *default* puts the standard back; *waveforms=* does it for the way up, for a burst of 22 to
640 bytes. *min_cn* gives a station one threshold for all of them::

    # modcods.txt: QPSK-1/4 and QPSK-1/2 a dB harder
    1 0.490 -1.35
    4 0.989  2.00

    cloonix cli nemo cnf sat1 modcods=modcods.txt
    cloonix cli nemo cnf sat1 gw1 fwd_mc=1-11 rtn_wf=3-7


The way down: the priorities
============================

A station has five queues, served in this order. A frame goes in one by the priority of its 802.1Q tag, or, with
*dscp=on*, by the dscp of its ip packet:

.. code-block:: none

    NM    pcp 7          1000 frames
    EF    pcp 5          3000             voice
    SIG   pcp 6          1000
    AF    pcp 4 3 2      2000
    BE    pcp 1 0        6000             the rest, a frame with no tag

::

    cloonix cli nemo cnf sat1 gw1 dscp=on fifo=1000,3000,1000,2000,6000
    cloonix cli nemo cnf sat1 st1 pcp_map=be,be,af,af,af,ef,sig,nm default_pcp=2

A full queue drops, and the syslog says so.

*vcm* gives a class a part of the carrier at a fixed modcod, so that a slow and strong one carries the voice through a fade:
here the modcod 4 and 30 % for EF. *fwd_groups* and *rtn_groups* cut the carriers in up to 4 groups of terminals::

    cloonix cli nemo cnf sat1 gw1 vcm=4:30:ef,8:20:sig
    cloonix cli nemo cnf sat1 gw1 vcm=off
    cloonix cli nemo cnf sat1 gw1 fwd_groups=60,40 rtn_groups=50,50
    cloonix cli nemo cnf sat1 st2 group=2


The way up: slots on demand
===========================

.. image:: /svg/sat_timeline.svg
   :align: center
   :width: 100%

The band of the way up is cut in slots, given again every superframe of 26.5 ms: 1977 of them, 114 Mbit/s in clear
sky, by default. The gateway serves, in this order:

* *cra*: a rate kept for the terminal, whether it uses it or not; 3000 kb/s by default;
* *rbdc*: a rate the terminal asks for, up to this bound, as its traffic comes; shared in proportion when they do not
  all fit;
* *vbdc*: a volume it asks for once;
* *fca*: what is left, given to all.

::

    cloonix cli nemo cnf sat1 st1 cra=512 rbdc=8000
    cloonix cli nemo cnf sat1 gw1 fca=256

With *cra=0*, the first packet after a silence waits for its request to go and come back.

.. image:: /svg/sat_dama.svg
   :align: center
   :width: 100%

*msl=* is the number of superframes over which a terminal asks to empty its queue. *fifo_access=* says how each of the five queues asks: *rbdc*, *vbdc*, *cra* or *aloha*. *rbdc_inject* asks once in place of
the terminal, as a performance enhancing proxy does.


The way up: at random, or a carrier of one's own
================================================

::

    cloonix cli nemo cnf sat1 gw1 aloha_bw=4000
    cloonix cli nemo cnf sat1 st1 access=aloha
    cloonix cli nemo cnf sat1 st2 access=scpc scpc_bw=2000

**aloha**, for sensors that send little: each packet goes in *replicas* slots drawn at random, with nothing asked. Two in
one slot are lost. *aloha=crdsa*, the default, uses the packets read to find those under them; *aloha=dsa* does not. A
packet with no answer after *sa_timeout=* frames is sent again, *sa_retry=* times at most, after a wait that grows
(*backoff=*, *cw_max=*, *cw_mult=*). A frame lasts *sa_frame=* superframes, and a terminal sends *sa_max=* packets in each at
most. *aloha_simu=* adds packets of terminals that do not exist. When an answer comes after its
packet was given up, the syslog says that *sa_timeout* is too short.

**scpc**: the terminal has a carrier for itself, of *scpc_bw=* kHz, and sends a frame every *scpc_ms=*.


Beams, and what the satellite does
==================================

Each gateway has its beam, *spot=* of a terminal says which. By default the satellite is a mirror. *fwd_mode* and
*rtn_mode*, per gateway, change that::

    cloonix cli nemo cnf sat1 gw1 fwd_mode=ip rtn_mode=ip
    cloonix cli nemo add sat sat2 gateways=2 terminals=2
    cloonix cli nemo cnf sat2 st2 spot=2
    cloonix cli nemo cnf sat2 gw2 isl=on
    cloonix cli nemo cnf sat2 isl_delay=20

.. code-block:: none

    transparent   it sends down what it receives, noise included
    bbframe       it decodes and codes again: each link is judged by its own c/n
    ip            it switches the frames itself: from a terminal to one of any beam in two
                  crossings, with no gateway

*isl=on* puts a gateway behind a link between two satellites, of *isl_delay* ms. With *ip*, *show* adds the modcods and the
counts of the links of the satellite, *up_modcod*, *feeder_modcod*, *obp_frames*, *obp_drops*.


Fades and delays
================

::

    cloonix cli nemo cnf sat1 st1 fade_down=6                     # 6 dB
    cloonix cli nemo cnf sat1 st1 fade_down=onoff:2000:8000:12    # 12 dB for 2 s, none for 8 s
    cloonix cli nemo cnf sat1 st1 fade_down=tri:20000:14          # 0 to 14 dB and back in 20 s
    cloonix cli nemo cnf sat1 st1 fade_down=rain.txt              # a file
    cloonix cli nemo cnf sat1 st1 fade_down=0                     # no fade
    cloonix cli nemo cnf sat1 delay=280                           # every station, 280 ms
    cloonix cli nemo cnf sat1 gw1 delay=leo.txt                   # a file

A file has lines of seconds and dB, or ms for a delay; the value goes in a straight line from one to the next. *loop* on the
last line starts it again::

    # rain.txt: 0 dB, up to 9 dB at 60 s, back at 120 s, again
    0 0
    60 9
    120 0
    loop

40000 bytes at most. A delay that shrinks lets no frame pass the one before it. *power=off* on a terminal logs it off.


More terminals than you have
============================

*dama_simu* loads a gateway with terminals that ask for slots and send nothing:
*<n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude>*, 1 to 1000 of them, or a file. *show events* gives the last 200 logons and requests, in
the form of such a file::

    cloonix cli nemo cnf sat1 gw1 dama_simu=20:100:2000:0:1500:500
    cloonix cli nemo cnf sat1 show events
    cloonix cli nemo cnf sat1 gw1 dama_simu=trace.txt
    cloonix cli nemo cnf sat1 gw1 dama_simu=off

::

    # trace.txt: superframes; rt is the cra; type 1 an rbdc in kb/s, type 0 a vbdc in kb
    SF0 LOGON st100 rt=100 rbdc=2000 vbdc=0
    SF1 CR st100 cr=1500 type=1
    SF1 CR st100 cr=200 type=0
    SF400 LOGOFF st100


Capture the satellite
=====================

.. image:: /svg/sat_frames.svg
   :align: center
   :width: 100%

::

    cloonix cli nemo cnf sat1 sniff=on
    cloonix cli nemo sniff sat1 --count
    cloonix cli nemo cnf sat1 sniff=off

Or *Sniff on* in the menu of the item on the canvas. The capture holds every reception, at each receiver that the frame is for,
decoded or lost, with its c/n and its threshold. *cnf sat1 st1 sniff=on* captures the lan of an attachment instead.

webshark shows the header, the BBFrame, its GSE packets (TS 102 606), the bursts and their RLE packets (TS 103 179), and puts the ip
frames back whole. The buttons above the list: *Signalling*, *No TTP*, *Data*, *Losses*, and *Ladder*, the frames drawn in time
between the gateways, the satellite and the terminals. Filters::

    sat.verdict != 0                 what a receiver lost
    sat.link == 4                    switched on board
    sat.vcm                          on a carrier of vcm=
    satsig.type == 4                 the reports of the terminals
    sat.dst == 2 && icmp             the pings to st2

The names of webshark: *dvb-s2_bb.*, *dvb-s2_gse.*, *rle.*, *sat.*, *satsig.*. *rle_crc=on* ends each frame cut in pieces with a CRC-32
in place of a sequence number.


The settings
============

*cnf <sat> key=value ...* sets it for all that it concerns, *cnf <sat> gw<k>* or *st<k>* for one. One key refused, and none is taken.

.. code-block:: none

    key          of           default         range
    topology     the sat      star            star mesh
    fwd_ms       the sat      10              1 to 100 ms
    rtn_ms       the sat      26.5            5 to 100 ms
    sync         the sat      1000            100 to 10000 ms
    fwd_margin   the sat      0               0 to 10 dB
    rtn_margin   the sat      0               0 to 10 dB
    isl_delay    the sat      0               0 to 1000 ms, or a file
    rle_crc      the sat      off             off on
    modcods      the sat      default         a file
    waveforms    the sat      default         a file
    sniff        the sat      off             off on, its satellite captured
    up down      a station    20              -20 to 60 dB, clear sky
    fade_up      a station    0               0 to 60 dB, onoff:, tri:, a file
    fade_down    a station    0               the same
    delay        a station    125             0 to 1000 ms, or a file
    min_cn       a station    acm             acm, -10 to 40 dB
    pcp_map      a station    be,be,af,af,af,ef,sig,nm   the class of pcp 0 to 7
    default_pcp  a station    0               0 to 7, of a frame with no tag
    dscp         a station    off             off on
    fifo         a station    1000,3000,1000,2000,6000   1 to 100000 frames
    fwd_mode     a gateway    transparent     transparent bbframe ip
    rtn_mode     a gateway    transparent     transparent bbframe ip
    fwd_bw       a gateway    54000           1000 to 500000 kHz
    fwd_ro       a gateway    0.35            0.05 to 0.35
    rtn_bw       a gateway    48000           100 to 500000 kHz
    rtn_ro       a gateway    0.2             0.05 to 0.35
    burst        a gateway    536             536 1616 symbols
    fca          a gateway    0               0 to 1000000 kb/s
    fwd_mc       a gateway    1-28            ids 1 to 66, as 1-11,13
    rtn_wf       a gateway    3-22            ids 3 to 22
    vcm          a gateway    off             up to 4 <modcod>:<percent>:<class>
    fwd_groups   a gateway    100             up to 4 percents, 100 at most in all
    rtn_groups   a gateway    100             the same
    dama_simu    a gateway    off             <n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude>,
                                              a trace file
    aloha_bw     a gateway    0               0 to 500000 kHz, less than rtn_bw
    aloha        a gateway    crdsa           crdsa dsa
    aloha_simu   a gateway    0               0 to 1000 packets a frame[:replicas]
    sa_frame     a gateway    3               1 to 10 superframes
    isl          a gateway    off             off on
    spot         a terminal   1               1 to its gateways
    access       a terminal   dama            dama aloha scpc
    group        a terminal   1               1 to 4
    power        a terminal   on              off on
    cra          a terminal   3000            0 to 1000000 kb/s
    rbdc         a terminal   0               0 to 1000000 kb/s
    vbdc         a terminal   0               0 to 1000000 kb
    rbdc_inject  a terminal   0               0 to 1000000 kb/s, once
    fifo_access  a terminal   rbdc,rbdc,rbdc,rbdc,rbdc   rbdc vbdc cra aloha
    msl          a terminal   23              1 to 1000 superframes
    scpc_bw      a terminal   2000            100 to 100000 kHz
    scpc_ms      a terminal   5               1 to 100 ms
    replicas     a terminal   2               1 to 3
    sa_max       a terminal   3               1 to 64 packets a frame
    sa_timeout   a terminal   10              1 to 100 frames
    sa_retry     a terminal   5               0 to 20
    backoff      a terminal   beb             beb eied mimd
    cw_max       a terminal   64              1 to 1024 frames
    cw_mult      a terminal   2               2 to 16

*Tune sat* on the canvas takes the same words, *st1 fade_down=3*, and *File* gives the file of a key.

The demos that play them: :doc:`demos-satellite`.

Not in a sat: the non terrestrial networks of the 3GPP, the private return links of the operators.
