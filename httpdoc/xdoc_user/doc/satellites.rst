===================================
Satellites: from the sky to the sat
===================================

.. container:: inshort l2

   **Level 2, use.** Satellites from zero: orbits, signal and noise, rain, modcods, the way down to every
   dish, the sharing of the way up, star and mesh, the beams; each with its setting and its demo. The
   settings are all in :doc:`sat`. **Read before:** :doc:`wired`, :doc:`radio`.

A satellite is a relay in the sky: what a dish sends it, it sends down to every dish of a region. In cloonix, a
**sat** is such a system in one item::

    cloonix cli nemo add sat sat1 gateways=2 terminals=3
    cloonix cli nemo plug sat1 gw1 lan_gw
    cloonix cli nemo plug sat1 st1 lan_st1
    cloonix cli nemo plug sat1 st2 lan_st2
    cloonix cli nemo cnf sat1 show


Orbits and distance
===================

.. image:: /svg/sky_orbits.svg
   :align: center
   :width: 100%

Light runs 300 000 km a second, and nothing removes that delay:

.. code-block:: none

    orbit            altitude          one crossing    a ping          the satellite in the sky
    geostationary    35 786 km         120 to 140 ms   500 to 600 ms   always at the same place
    medium, MEO      8 062 km (O3b)    27 to 35 ms     120 to 150 ms   a few hours over a place
    low, LEO         550 to 1 200 km   2 to 5 ms       20 to 50 ms     a few minutes, then the next

A **crossing** is the way between the ground and the satellite. A ping from one dish to another and back makes four. The
geostationary orbit turns with the Earth, so the dish is fixed; under a lower orbit the dish follows the satellite, then takes the
next one. *delay=* is the ms of one crossing, or a file for a pass, its lines in :doc:`sat`::

    cloonix cli nemo cnf sat1 delay=30
    cloonix cli nemo cnf sat1 st1 delay=leo.txt

Demos: *satellite/internet.py*, *leo.py*.


The pieces
==========

.. image:: /svg/sky_parts.svg
   :align: center
   :width: 100%

* the **satellite** receives, amplifies, sends again; its antennas cut the region in **beams**;
* the **gateway**, a dish of several metres joined to the internet, runs the network: it admits the terminals and shares the way up;
  *gw1* to *gw4*;
* the **terminals** are small dishes, a VSAT, on a roof, a ship, a plane; *st1* to *st28*.

From the gateway to the terminals is the **forward** link: one carrier, in DVB-S2. From the terminals to the gateway is the **return** link:
bursts in slots, in DVB-RCS2. Up is the **uplink**, down the **downlink**.


Signal and noise: the c/n
=========================

.. image:: /svg/sky_radio.svg
   :align: center
   :width: 100%

A receiver gets the signal, the *carrier*, and the noise of the electronics and of the sky. Their ratio, the **c/n**, says how many bits can go without
errors. In decibels, 10 dB is ten times, 3 dB twice, 20 dB a hundred times.

Most satellites send down what they receive, noise included: the noises of the two ways add. 20 dB up and 20 dB down make 16.99 dB::

    cloonix cli nemo cnf sat1 st2 down=14
    cloonix cli nemo cnf sat1 show


Bands and rain
==============

.. code-block:: none

    band   down / up        what uses it                               in the rain
    L      1.5 / 1.6 GHz    phones, ships, planes, Iridium, Inmarsat   under 0.1 dB
    C      4 / 6 GHz        television to the head ends, the tropics   a fraction of a dB
    Ku     11-12 / 14 GHz   television to the homes, VSAT networks     a few dB
    Ka     20 / 30 GHz      broadband satellites, many beams           10 dB and more

The higher the frequency, the smaller the dish, and the more a drop of rain takes. An operator sells an **availability**: 99.7% is 26 hours without a link in a
year. A fade takes dB off a link: a value, a shape, or a file::

    cloonix cli nemo cnf sat1 st2 fade_down=8
    cloonix cli nemo cnf sat1 st2 fade_down=tri:20000:14
    cloonix cli nemo cnf sat1 st2 fade_down=0


Modulation and coding: the modcod
=================================

.. image:: /svg/sky_modcod.svg
   :align: center
   :width: 100%

A **symbol** is one state of the signal among several: 4 with QPSK, 2 bits; 8 with 8PSK, 3 bits; 16 or 32 with APSK, 4 or 5 bits. More states carry more bits, and
stand closer: it takes a higher c/n to tell them apart. A **code** adds bits that repair errors: 1/4 means that one bit in four is data. The two make a
**modcod**, with its rate and its **threshold**, the c/n under which the frame is lost:

.. code-block:: none

    modcod          threshold   bits a symbol   on a carrier of 40 Msymbol/s
    QPSK-1/4        -2.35 dB    0.49             20 Mbit/s
    QPSK-1/2         1.00 dB    0.99             40 Mbit/s
    8PSK-2/3         6.62 dB    1.98             79 Mbit/s
    16APSK-4/5      11.03 dB    3.17            127 Mbit/s
    32APSK-9/10     16.05 dB    4.45            178 Mbit/s

**ACM**: each terminal reports its c/n and the gateway sends it the fastest modcod that this c/n reads. The report is late by a quarter of a second, so a **margin** is
kept for the fades. A frame for all goes at the modcod of the weakest: a storm over one dish slows the whole beam. **VCM** gives a part of the carrier a fixed modcod::

    cloonix cli nemo cnf sat1 fwd_margin=3
    cloonix cli nemo cnf sat1 gw1 fwd_mc=1-11
    cloonix cli nemo cnf sat1 gw1 vcm=4:30:ef

Demo: *satellite/rain.py*.


The way down: one carrier, every dish
=====================================

The gateway sends one continuous stream of **BBFrames**. Every terminal receives them all, and keeps what is for it. The ip frames ride inside in **GSE** packets, cut when they do not fit. So
a broadcast leaves once and reaches everybody: a satellite multiplies nothing.

The rate is the width of the carrier times the bits of the modcod: 54 MHz give 40 Msymbol/s::

    cloonix cli nemo cnf sat1 gw1 fwd_bw=36000

Demos: *satellite/broadcast.py*; *priorities.py*, a voice served before a download.


The way up: sharing
===================

.. image:: /svg/sky_sharing.svg
   :align: center
   :width: 100%

The terminals share one band, cut in **slots** every **superframe** of 26.5 ms. A terminal sends a **burst** in a slot. Three ways to share:

**On demand, DAMA.** Every second the terminal says what it needs; the gateway answers with the slots it gives.

.. code-block:: none

    cra    a rate kept, nothing asked
    rbdc   a rate asked, as the traffic comes
    vbdc   a volume asked once
    fca    what is left, given to all

Asking costs time: the first packet after a silence waits half a second to a second and a half more. Internet by satellite works this way. A sat keeps 3000 kb/s for each terminal by default,
which hides this wait; *cra=0* shows it.

**At random, Slotted Aloha.** The terminal sends when it has something, in slots drawn at random, each packet twice. Two packets in one slot are lost and sent again. With **CRDSA** the gateway removes the
copies of what it read, which frees others. For sensors and short messages.

**Alone, SCPC.** The terminal has a carrier of its own. For the trunks of the mobile networks, the trucks of television::

    cloonix cli nemo cnf sat1 st1 cra=512 rbdc=8000
    cloonix cli nemo cnf sat1 gw1 aloha_bw=4000
    cloonix cli nemo cnf sat1 st2 access=aloha
    cloonix cli nemo cnf sat1 st3 access=scpc scpc_bw=2000

Demos: *satellite/internet.py*, *sensors.py*, *scpc.py*.


Star and mesh
=============

.. image:: /svg/sat_topology.svg
   :align: center
   :width: 100%

In a **star**, two terminals speak through the gateway: four crossings, a second for a ping. In a **mesh**, a terminal hears the bursts of the others: two crossings, half a second. The gateway still gives the slots::

    cloonix cli nemo cnf sat1 topology=mesh
    cloonix cli nemo cnf sat1 topology=star

Demo: *cloonix/sat.py*.


Beams, and what the satellite does
==================================

.. image:: /svg/sky_payload.svg
   :align: center
   :width: 100%

A **transparent** satellite amplifies: most are. A **regenerative** one decodes and codes again, and each way is judged by its own c/n. One that **switches on board** sends each frame into the beam of its destination, with
no gateway on the way. A satellite of many beams uses its frequencies again from beam to beam, with a gateway for each. An **inter satellite link** carries the frames to another satellite::

    cloonix cli nemo cnf sat1 fwd_mode=bbframe rtn_mode=bbframe
    cloonix cli nemo cnf sat1 gw1 fwd_mode=ip rtn_mode=ip
    cloonix cli nemo cnf sat1 st2 spot=2
    cloonix cli nemo cnf sat1 gw2 isl=on
    cloonix cli nemo cnf sat1 isl_delay=40

Demo: *satellite/regions.py*.


Watch it
========

*cnf sat1 show* gives the state of each station, *Tune sat* on the canvas draws the signal, the rates and the losses, and the capture of the satellite shows every frame at each receiver that it is for, read or lost::

    cloonix cli nemo cnf sat1 sniff=on

To test a program over the delay and the fades of one link, an **a2b** is enough: :doc:`a2b`.


The words of the satellites
===========================

Those above are in bold where they are explained. The others that *show* and webshark use:

.. code-block:: none

    DVB-S2       the standard of the forward link, 2005; DVB-S2X its extension
    DVB-RCS2     the standard of the return link, 2012
    feeder link  between the gateway and the satellite
    RLE          the packets inside a burst
    SAC          the report of a terminal: its c/n, its requests
    TTP          the slots given to each terminal
    waveform     the modulation and the code of a burst
