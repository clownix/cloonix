============
The 5G demos
============

.. container:: inshort l2

   **Level 2, use.** The hidden identity, the slot, slices, the two ways in turn, beams, millimetre waves, the
   handover, a third state, the 5G beside an LTE. **Read before:** :doc:`fiveg`; the settings, :doc:`nr`.


5g/registration.py
==================

.. image:: /svg/demo_registration.svg
   :align: center
   :width: 100%

One subscription in an lte and in an nr, image *trixie*. The demo reads on the air the first message of the phone:

.. code-block:: none

    lte              the IMSI 001010000000001, in clear
    nr, suci=a       the network 00101, a key of 32 bytes, the number ciphered; other bytes at each
                     registration
    nr, suci=null    the network 00101 and the number 0000000001, in clear
    nr, suci=b       as a, with a key of 33 bytes

::

    cloonix cli nemo demo 5g/registration.py
    cloonix cli nemo cnf nr1 sniff=on
    cloonix cli nemo cnf nr1 ue1 suci=null
    cloonix cli nemo cnf nr1 ue1 power=off
    cloonix cli nemo cnf nr1 ue1 power=on

In webshark: *nas-5gs.mm.message_type == 0x41* on *nr1*, *nas-eps.nas_msg_emm_type == 0x41* on *lte1*.

**History.** Before 5G a phone answered the first question of the network, who are you, with the
identity of its SIM in clear. The IMSI catchers, false base stations, have asked it of every phone
around since the 1990s. 5G closed that door in 2018: the identity is ciphered with the public key of
the home network, another way each time.

Today: a phone of a standalone 5G sends its SUCI, and only its home network opens it; the clear form
stays for tests and emergency calls.


5g/numerology.py
================

.. image:: /svg/demo_numerology.svg
   :align: center
   :width: 100%

One phone, one server, and the slot that changes, image *trixie*:

.. code-block:: none

    scs      bw        resource blocks    slot       a ping
    30 kHz   20 MHz    51                 0.5 ms     about 13 ms
    15 kHz   20 MHz    106                1 ms       about 21 ms
    30 kHz   40 MHz    106                0.5 ms     about 13 ms

::

    cloonix cli nemo demo 5g/numerology.py
    cloonix cli nemo cnf nr1 scs=15
    cloonix cli nemo cnf nr1 scs=30
    cloonix cli nemo cnf nr1 gnb1 bw=40
    cloonix cli nemo cnf nr1 show

In webshark: *nr.mu == 0* for the blocks of 15 kHz, *nr.mu == 1* for those of 30.

**History.** LTE, in 2008, had one spacing of its subcarriers, 15 kHz, and one unit of time, 1 ms.
5G, in 2018, made the spacing a choice, 15, 30, 60 or 120 kHz, and its slot is shorter by as much.

Today: the mid band runs at 30 kHz, slots of 0.5 ms; the millimetre waves at 120 kHz, 0.125 ms; the
low bands at 15 kHz, as LTE.


5g/slicing.py
=============

.. image:: /svg/demo_slicing.svg
   :align: center
   :width: 100%

Two phones of one cell, each in its slice, with its network, its addresses and a server. The second slice has a flow for the voice. The demo reads the slice of each on the air. Image *trixie*:

.. code-block:: none

    ue1   sst 1                internet   172.16.0.2   flow 1, 5qi 9
    ue2   sst 2, sd 000001     urllc      172.16.1.3   flow 1, 5qi 9; flow 2, 5qi 1

A phone that asks for a slice nobody has is refused, and the syslog says why, the last three lines::

    cloonix cli nemo demo 5g/slicing.py
    cloonix cli nemo cnf nr1 dn2 dnn=urllc sst=2 sd=000001
    cloonix cli nemo cnf nr1 dn2 qos=1:udp:10000-20000
    cloonix cli nemo cnf nr1 ue2 dn=2 sst=2
    cloonix cli nemo cnf nr1 ue1 sst=3
    cloonix cli nemo cnf nr1 ue1 power=off
    cloonix cli nemo cnf nr1 ue1 power=on

In webshark: *nas-5gs.mm.sst == 2*.

**History.** The films of a city and the commands of a factory do not ask the same of a network, and
4G served them with separate ones. The operators named the answer in 2015, the network slice: one
network cut in several, each with its addresses and its rules. 5G gave the slices a name on the air
in 2018.

Today: operators sell slices to companies, for the cameras of a stadium or the terminals of a port.


5g/tdd.py
=========

.. image:: /svg/demo_tdd.svg
   :align: center
   :width: 100%

A cell on n78, and three patterns of its slots, image *perf_trixie*:

.. code-block:: none

    pattern       period    down             up             ping
    DDDSU         2.5 ms    most of it       a fifth        short
    DDDDDDDSUU    5 ms      as DDDSU         as DDDSU       longer
    DSUUU         2.5 ms    about halved     multiplied     as DDDSU

A packet waits for a slot of its way: the longer the period, the longer the wait. The last line, a pattern of 3 ms, is refused::

    cloonix cli nemo demo 5g/tdd.py
    cloonix cli nemo cnf nr1 gnb1 band=n78
    cloonix cli nemo cnf nr1 gnb1 tdd=DDDDDDDSUU
    cloonix cli nemo cnf nr1 gnb1 tdd=DSUUU
    cloonix cli nemo cnf nr1 gnb1 tdd=DDDSUU

In webshark: *nrrrc.tdd.slots*.

**History.** A channel carries one way at a time, or a second one is needed. The first networks took
two. China Mobile ran its 3G on one from 2009, and LTE wrote seven fixed patterns for it. 5G lets
the operator choose, slot by slot; its first networks opened in South Korea on 3 April 2019, at 3.5
GHz, this way.

Today: all the networks of a region keep one pattern at the same instant, so that no mast sends
while its neighbour listens.


5g/beams.py
===========

.. image:: /svg/demo_beams.svg
   :align: center
   :width: 100%

A phone at the edge of its cell, the neighbour cell full, image *perf_trixie*:

.. code-block:: none

    beams=1               a sinr of about 5 dB, a few Mbit/s
    beams=8               some 8 dB more, about three times the rate
    a car at 108 km/h     its beam changes every few seconds, no ping lost

::

    cloonix cli nemo demo 5g/beams.py
    cloonix cli nemo cnf nr1 gnb1 beams=8
    cloonix cli nemo cnf nr1 gnb2 beams=8
    cloonix cli nemo cnf nr1 ue1 x=-300 y=150 speed=108 heading=0

In webshark: *nr.beam*, and *nr.pucch == 4* for the reports of the phone.

**History.** Karl Ferdinand Braun sent waves one way with three antennas in 1905. Thomas Marzetta of
Bell Labs showed in 2010 that a mast of many antennas can serve many phones at once, each on its
beam. In 5G even the signals that find the cell are sent on beams, and the phone tells the
strongest.

Today: the masts at 3.5 GHz have 32 or 64 transmitters; a phone at the edge of a cell gains the
most.


5g/mmwave.py
============

.. image:: /svg/demo_mmwave.svg
   :align: center
   :width: 100%

A phone 150 m from the mast of a street, image *perf_trixie*:

.. code-block:: none

    the cell                    the phone       a ping           the rate
    n78, 50 MHz                 outdoors        about 23 ms      about 100 Mbit/s
    n258, 100 MHz, 64 beams     outdoors        about a third    about four times
    n258                        behind glass    some 3 ms more   lower, some 20 dB lost
    n258                        behind          none             none
                                concrete
    n78, 50 MHz                 behind          about 25 ms      lower, some 30 dB lost
                                concrete

::

    cloonix cli nemo demo 5g/mmwave.py
    cloonix cli nemo cnf nr1 scs=120
    cloonix cli nemo cnf nr1 ue1 indoor=high
    cloonix cli nemo cnf nr1 scs=30

**History.** Jagadish Chandra Bose made waves of a few millimetres in Calcutta in the 1890s. For a
century they served radars and links between masts, since rain and walls stop them. Theodore
Rappaport measured them in the streets of New York in 2012 and wrote that a cellular network would
work. Verizon opened one on 3 April 2019.

Today: they carry the crowds of stadiums and stations; a phone that goes indoors returns to the mid
band.


5g/xn.py
========

.. image:: /svg/demo_xn.svg
   :align: center
   :width: 100%

A car at 120 km/h goes from one cell to the other, then back on the millimetre waves, with no ping lost. The demo shows the messages, image *trixie*:

.. code-block:: none

    HandoverRequest                gnb1 to gnb2       take this phone
    HandoverRequestAcknowledge     gnb2 to gnb1       a number and a preamble for it
    SNStatusTransfer               gnb1 to gnb2       where its packets are counted
    Data forwarding                gnb1 to gnb2       the packets gnb1 still held
    PathSwitchRequest              gnb2 to the AMF    move its tunnel to gnb2
    PathSwitchRequestAcknowledge   the AMF to gnb2    done, with the next keys
    UEContextRelease               gnb2 to gnb1       forget it

::

    cloonix cli nemo demo 5g/xn.py
    cloonix cli nemo cnf nr1 sniff=on
    cloonix cli nemo cnf nr1 ue1 speed=120 heading=0
    cloonix cli nemo cnf nr1 a3=6 ttt=1280

In webshark: *nrng*.

**History.** In LTE the cells hand a phone over between themselves, by X2, and tell the core after.
5G kept this and named the link Xn. In 2020 it added an order given in advance, which the phone
carries out when it must.

Today: a phone in a train changes its cell every few tens of seconds; between cells with no Xn the
core passes the messages.


5g/inactive.py
==============

.. image:: /svg/demo_inactive.svg
   :align: center
   :width: 100%

A phone falls asleep, then pings. The core is 20 ms away, *ng_ms=20*. Image *trixie*:

.. code-block:: none

    asleep as             the first reply   what came before it
    idle                  about 130 ms      the cell, then the core, then the keys
    inactive              about 70 ms       one exchange with the cell
    inactive, called by   under 1.3 s       a paging of its cell alone
    the server
    inactive, carried to  --                it tells the new cell, which asks the core
    another cell

::

    cloonix cli nemo demo 5g/inactive.py
    cloonix cli nemo cnf nr1 ng_ms=20
    cloonix cli nemo cnf nr1 inactive=3000
    cloonix cli nemo cnf nr1 show events

In webshark: *nrrrc.irnti*.

**History.** 3G kept a phone at rest in states between connected and idle, a quick way back. LTE had
two only, and every return went through the core. 5G brought the third back in 2018, RRC_INACTIVE:
the cell keeps what it knows of the phone, which returns in one exchange.

Today: it spares the battery of phones that send a little often, messages, sensors, watches.


5g/nsa.py
=========

.. image:: /svg/demo_nsa.svg
   :align: center
   :width: 100%

A phone on LTE alone, then with a 5G cell beside, then the 5G lost and found again, image *perf_trixie*. The download goes by the 5G cell alone, on 20 MHz against the 10 of the LTE one. The messages:

.. code-block:: none

    SgNBAdditionRequest              enb1 to gnb1      take this phone too
    SgNBAdditionRequestAcknowledge   gnb1 to enb1      a number and a preamble for it
    SgNBReconfigurationComplete      enb1 to gnb1      the phone has it
    E-RABModificationIndication      enb1 to the MME   send its data to gnb1
    E-RABModificationConfirm         the MME to enb1   done

When the signal of the 5G cell is lost for a second, the phone tells its LTE cell, and the data comes back to it. The lines after the
first weaken that cell, move the phone away and show it::

    cloonix cli nemo demo 5g/nsa.py
    cloonix cli nemo cnf lte1 endc=on b1=-110
    cloonix cli nemo cnf lte1 gnb1 tx=0 gain=0
    cloonix cli nemo cnf lte1 ue1 x=300 y=0
    cloonix cli nemo cnf lte1 show events

In webshark: *lterrc.reconf.scg == 1*, and *ltes1.kind >= 22 && ltes1.kind <= 28*.

**History.** 5G came in two steps. In December 2017, its cells beside those of LTE, the phone on
both at once and the core that of LTE: EN-DC. In June 2018, 5G alone. The first networks open to
phones, in Korea and the United States in April 2019, were of the first kind.

Today: most 5G phones of the world still reach it through an LTE cell; the 5G sign goes away when
the second radio is lost, and the call goes on.
