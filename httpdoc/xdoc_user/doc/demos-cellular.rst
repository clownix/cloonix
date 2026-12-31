==================
The cellular demos
==================

.. container:: inshort l2

   **Level 2, use.** A phone moved around its cell, the sectors of a mast, a car between two cells, a phone at
   rest, a call, IPv6, a phone that leaves its wifi, a drone. **Read before:** :doc:`cellular`; the settings,
   :doc:`lte`.


cellular/radio.py
=================

.. image:: /svg/demo_radio.svg
   :align: center
   :width: 100%

A phone is moved, and iperf3 sends it more than the air carries: what arrives is the rate of the radio. Image *perf_trixie*:

.. code-block:: none

    place                 rsrp       sinr    cqi     rate
    100 m                 -60 dBm    63 dB   15      about 35 Mbit/s
    1000 m                -98 dBm    26 dB   15      about 35 Mbit/s
    2000 m                -109 dBm   14 dB   11      about 21 Mbit/s
    1000 m, eva70         -98 dBm    26 dB   moving  about 16 Mbit/s
    200 m, enb2 empty     -71 dBm    20 dB   13      about 27 Mbit/s
    200 m, enb2 full      -71 dBm    7 dB    7       about 9 Mbit/s
    100 m, bw=20          -63 dBm            15      about 73 Mbit/s
    100 m, bw=20 tm=3     -63 dBm            15      about 147 Mbit/s

The neighbour cell, *enb2*, is off in the first four lines::

    cloonix cli nemo demo cellular/radio.py
    cloonix cli nemo cnf lte1 ue1 x=2000 y=0
    cloonix cli nemo cnf lte1 ue1 fading=eva70
    cloonix cli nemo cnf lte1 enb2 load=100
    cloonix cli nemo cnf lte1 enb1 bw=20 tm=3
    cloonix cli nemo ssh pc1 "iperf3 -c 172.17.0.2 -u -b 50M -l 1400 -t 4 -R -f m"

**History.** Douglas H. Ring of Bell Labs described in 1947 a network of small cells, each frequency
used again a few cells away. In 2002 the phone began to report the quality of its channel, and the
base station to choose the coding of each transmission. LTE, of 2008, shares blocks of 180 kHz every
millisecond; its first networks opened in Stockholm and Oslo in December 2009.

Today: the rate of a phone follows its place, the load of the cells around and its movement.


cellular/sectors.py
===================

.. image:: /svg/demo_sectors.svg
   :align: center
   :width: 100%

Three cells on one mast, a phone 300 m away, image *perf_trixie*:

.. code-block:: none

    the antennas                      enb2, enb3     the phone
    all around                        full           sinr about -3 dB, a few Mbit/s
    az=0, 120, 240                    full           sinr about 16 dB, about 25 Mbit/s
    az=0, 120, 240                    empty          drives past the mast: a handover near 65
                                                     degrees, no ping lost

::

    cloonix cli nemo demo cellular/sectors.py
    cloonix cli nemo cnf lte1 enb2 x=0 y=0 load=100
    cloonix cli nemo cnf lte1 enb1 az=0
    cloonix cli nemo cnf lte1 enb2 az=120
    cloonix cli nemo cnf lte1 ue1 speed=120 heading=90

**History.** A cell with one antenna all around hears its neighbours from every side. Three antennas
of 120 degrees on one mast make three cells, each hearing only what is in front, as Bell Labs set
out for the first cellular network, opened in Chicago in 1983. LTE uses one band in all three.

Today: a site of 4G or 5G is three sectors, or six; a phone that walks round the mast goes from one
to the next.


cellular/handover.py
====================

.. image:: /svg/demo_handover.svg
   :align: center
   :width: 100%

A car at 120 km/h between two cells 500 m apart, pinging a server five times a second, image *trixie*:

.. code-block:: none

    settings          toward   the event                             pings lost
    a3=3 ttt=480      enb2     a handover near x=290                 0 or 1
    a3=6 ttt=1280     enb1     a late one, near x=150                0 or 1
    ho=off            enb2     the link fails near x=430, then the   3 and more
                               phone connects to enb2

::

    cloonix cli nemo demo cellular/handover.py
    cloonix cli nemo cnf lte1 ue1 speed=120 heading=0
    cloonix cli nemo cnf lte1 a3=6 ttt=1280
    cloonix cli nemo cnf lte1 ho=off
    cloonix cli nemo cnf lte1 show events

**History.** The network of cells of 1947 already passed a call from cell to cell as the car moved.
In GSM a controller decided. LTE has none: the cell decides, on the report of the phone, and speaks
to the next cell over X2.

Today: the offset and the time of this report are the first settings an operator tunes along a
motorway. A handover stops the packets for some tens of milliseconds, a lost link for a second and
more.


cellular/idle.py
================

.. image:: /svg/demo_idle.svg
   :align: center
   :width: 100%

A phone is released after three seconds with no packet, and keeps its address. Its own first ping then takes about 100 ms, the next ones 20. A ping of the server waits for its paging, 0.1 to 1.4 s. Switched off, it answers nothing. Image *trixie*::

    cloonix cli nemo demo cellular/idle.py
    cloonix cli nemo cnf lte1 inactivity=3000
    cloonix cli nemo cnf lte1 pdn1 nat=off
    cloonix cli nemo ssh srv "ip route replace 172.16.0.0/24 via 172.17.0.1"
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo sniff pc1 eth0 --dump icmp

**History.** Alfred J. Gross patented the pager in 1949. A phone at rest is one: it listens at its
moments only, and the network calls it when something comes. LTE lets go the radio of a phone that
has nothing to send, and keeps its address in the core.

Today: a phone spends most of its day so. The first packet after a silence waits a tenth of a second
from the phone, up to a paging cycle from the network.


cellular/backhaul.py
====================

.. image:: /svg/demo_backhaul.svg
   :align: center
   :width: 100%

A village whose core is behind a satellite: *s1_ms=280*. The attach takes 1.7 s more, a ping 600 ms, a paging two or three seconds. A car changes its cell some 20 m further on, with no ping lost. Image *trixie*::

    cloonix cli nemo demo cellular/backhaul.py
    cloonix cli nemo cnf lte1 s1_ms=280
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo cnf lte1 ue1 speed=120 heading=0
    cloonix cli nemo cnf lte1 show events

**History.** Where no fibre goes, a cell reaches its core by satellite. GSM did it with a carrier
for each cell. In LTE an attach, a paging and a handover each cross this link several times. Digicel
took a medium orbit for Papua New Guinea in 2014, 150 ms in place of 600.

Today: the cells of islands, ships and remote villages work this way, their timers set for the
delay.


cellular/bearer.py
==================

.. image:: /svg/demo_bearer.svg
   :align: center
   :width: 100%

A call, 50 small packets a second, beside a download that fills the cell. Image *perf_trixie*:

.. code-block:: none

    the call                               what comes back
    alone                                  all, in some tens of ms
    beside the download, one bearer        two thirds to all, some 150 ms later
    beside the download, its own, QCI 1    all, in the time of the call alone

The bearer comes at the next attach, so the phone is switched off and on::

    cloonix cli nemo demo cellular/bearer.py
    cloonix cli nemo cnf lte1 pdn1 bearer=1:udp:10000-20000
    cloonix cli nemo cnf lte1 ue1 power=off
    cloonix cli nemo cnf lte1 ue1 power=on
    cloonix cli nemo cnf lte1 show

**History.** A cell shares one air between all the packets. LTE gave each kind of traffic a bearer
and a class, the QCI: 1 for the voice, 100 ms of delay at most, 9 for the rest. MetroPCS opened the
first commercial voice over LTE in August 2012, in Dallas.

Today: the voice of a 4G phone has a bearer of its own, opened when the call starts; the web and the
downloads stay on the common one.


cellular/dualstack.py
=====================

.. image:: /svg/demo_dualstack.svg
   :align: center
   :width: 100%

Two phones, first with IPv4 only: no IPv6 leaves their lans. Then with *ipv6=on*: each gets a /64, its laptop makes an address in it, reaches the server, and the server reaches the laptop, with no NAT; a laptop reaches the other. Image *trixie*::

    cloonix cli nemo demo cellular/dualstack.py
    cloonix cli nemo cnf lte1 pdn1 ipv6=on
    cloonix cli nemo ssh srv "ip -6 route replace fd16::/48 via fd17::1"
    cloonix cli nemo ssh pc1 "ip -6 addr show dev eth0 scope global"
    cloonix cli nemo sniff pc1 eth0 --dump icmp6

**History.** LTE gives a phone both kinds of address in one attach: one of IPv4, and a whole /64 of
IPv6 announced by the network. RFC 7278, of 2014, has the phone share it with the machines behind
it. Reliance Jio, in India, brought over 200 million subscribers to IPv6 in nine months, to June
2017.

Today: a laptop tethered to a phone has an IPv6 address of its own, with no NAT.


cellular/phone.py
=================

.. image:: /svg/demo_phone.svg
   :align: center
   :width: 100%

A phone on the wifi of a home and on a cell walks away at 18 km/h, and loses the wifi near 130 m. Image *perf_trixie*; on the host, *sudo modprobe mac80211_hwsim radios=0*:

.. code-block:: none

    the transfer         what carries it
    Multipath TCP        the wifi, then the cell to the end
    plain TCP            the wifi, then nothing

*mptcpize* makes the transfer of iperf3 one of Multipath TCP; the second address is given to the kernel::

    cloonix cli nemo demo cellular/phone.py
    cloonix cli nemo ssh phone "ip mptcp endpoint flush"
    cloonix cli nemo ssh phone "ip mptcp endpoint add 172.16.0.2 dev eth0 subflow"
    cloonix cli nemo ssh phone "mptcpize run iperf3 -c 172.17.0.2 -t 50 -b 4M"
    cloonix cli nemo cnf phone map speed=18 heading=0
    cloonix cli nemo ssh phone "ss -tn state established dport = :5201"

**History.** Olivier Bonaventure and his team at Louvain wrote Multipath TCP for linux from 2009; it
is RFC 6824 in 2013, RFC 8684 in 2020, and in the linux kernel since 5.6. The iPhone carried Siri
over it in 2013, on its wifi and its cell at once.

Today: a connection of Multipath TCP goes on when the phone leaves its wifi; a plain TCP is bound to
its first address and dies with it.


cellular/drone.py
=================

The copter of *wifi/cnt_drone.py* with a modem in place of its wifi, above three cells full of other phones. Image *drone_trixie*:

.. code-block:: none

    the copter                    its cell                               its sinr
    up to 15 m                    enb1                                   some 28 dB
    600 m east at 15 m            enb1, then enb2                        some 18 dB
    up to 120 m                   enb2, 13 dB stronger, every mast in    some 9 dB
                                  sight
    back home, landed             enb2, then enb1                        some 18 dB

Above the roofs its cell is stronger, and the others too: they are interference. The copter takes its orders from a file, *east north height* or *rtl*::

    cloonix cli nemo demo cellular/drone.py
    cloonix cli nemo ssh gcs "echo 600 0 120 > /tmp/gcs.go"
    cloonix cli nemo cnf lte1 show
    cloonix cli nemo cnf lte1 pathloss=rural
    cloonix cli nemo sniff gcs eth0 --dump udp port 14550

**History.** The first drones with an LTE modem, in 2016, showed that above the roofs a copter hears
every mast, and every mast hears it. 3GPP studied it in 2017, TR 36.777: in line of sight of the
masts above 100 m over a city.

Today: drones fly over 4G and 5G beyond the sight of their pilot.
