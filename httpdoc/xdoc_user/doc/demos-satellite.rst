===================
The satellite demos
===================

.. container:: inshort l2

   **Level 2, use.** One transmission for every home, the internet from three orbits, a storm, a voice served
   first, a carrier of one's own, sensors, two beams. **Read before:** :doc:`satellites`; the settings,
   :doc:`sat`.


satellite/broadcast.py
======================

.. image:: /svg/demo_broadcast.svg
   :align: center
   :width: 100%

A studio and four homes, image *trixie*. Twenty packets sent to all: the gateway takes some 21 000 bytes and each home receives the twenty. Sent home by home, they cost four times as much. A storm of 12 dB over one home slows the transmission for all; one of
25 dB cuts that home alone::

    cloonix cli nemo demo satellite/broadcast.py
    cloonix cli nemo cnf sat1 st4 fade_down=12
    cloonix cli nemo cnf sat1 show
    cloonix cli nemo sniff home1 eth0 --dump icmp

**History.** Arthur C. Clarke proposed in October 1945 three relays 35 786 km up, turning with the
Earth and covering it whole. Early Bird opened the first commercial service across the Atlantic in
1965. The DVB Project wrote DVB-S in 1994, for the dish of each home, and DVB-S2 in 2003.

Today: one transmission per channel reaches every dish of a continent, and software, films and files
go the same way.


satellite/internet.py
=====================

.. image:: /svg/demo_internet.svg
   :align: center
   :width: 100%

A home fetches 1 MB from a web server at the delays of the three orbits, *delay=125*, *30* and *4*. Then, with no slot kept for it, *cra=0*, a ping after a silence waits for its slots; pings that follow one another wait once. Image *proxy_trixie*::

    cloonix cli nemo demo satellite/internet.py
    cloonix cli nemo cnf sat1 delay=4
    cloonix cli nemo cnf sat1 st1 cra=0 rbdc=20000
    cloonix cli nemo sniff home eth0 --dump tcp port 80

**History.** On 22 November 1977 the program of Vint Cerf and Bob Kahn carried its packets across
three networks, one of them a satellite over the Atlantic: TCP had half a second of satellite in its
path from its first test. Satellites in medium orbit came in 2013, those in low orbit from 2019.

Today: ships, aircraft and villages reach the internet this way; a geostationary link answers in 600
ms, a low orbit one in a few tens.


satellite/leo.py
================

.. image:: /svg/demo_leo.svg
   :align: center
   :width: 100%

The pass of a satellite 1200 km up, played in 45 s by a file of delays. The ping goes from 60 ms at the horizon to 40 overhead; then the dish turns to the next satellite and nothing passes for 500 ms. A download crosses that hole, and the demo counts what the server sent again. Image
*proxy_trixie*::

    cloonix cli nemo demo satellite/leo.py
    cloonix cli nemo cnf sat1 gw1 delay=/tmp/cloonix_nemo_pass.txt
    cloonix cli nemo cnf sat1 st1 delay=/tmp/cloonix_nemo_pass.txt
    cloonix cli nemo cnf sat1 st1 fade_up=onoff:500:44500:30 fade_down=onoff:500:44500:30
    cloonix cli nemo sniff web eth0 --dump tcp port 80

**History.** Iridium opened in 1998 with 66 satellites 780 km up. Starlink launched its first sixty,
at 550 km, in 2019; measurements of 2023 found its terminals given another satellite every 15 s,
each change a step of the delay and a burst of losses.

Today: a dish follows a satellite for seconds or minutes, then takes the next one, and TCP pays for
the hole between.


satellite/rain.py
=================

.. image:: /svg/demo_rain.svg
   :align: center
   :width: 100%

Two villages, a storm of 14 dB over one, image *trixie*. The demo prints its signal and its modcod every 2 s. With no margin, frames are lost while the storm deepens; with *fwd_margin=3*, none, and a slower modcod in clear sky. At 25 dB nothing passes::

    cloonix cli nemo demo satellite/rain.py
    cloonix cli nemo cnf sat1 st2 fade_down=tri:20000:14
    cloonix cli nemo cnf sat1 fwd_margin=3
    cloonix cli nemo cnf sat1 show

**History.** Rain takes a few dB from a satellite link at 12 GHz, ten and more at 20. NASA launched
ACTS in 1993 to try these high bands. With DVB-S2, in 2005, each terminal reports its signal and the
gateway sends it the modcod that this signal reads.

Today: the broadband satellites work so. A terminal under a storm goes slower, its neighbours do
not, and the operators sell an availability, the share of the year a link stays up.


satellite/priorities.py
=======================

.. image:: /svg/demo_priorities.svg
   :align: center
   :width: 100%

A download fills a carrier of 2 MHz, and two pings cross it, one plain, one marked EF as a voice. At first both wait seconds. With *dscp=on* the marked one passes in some 530 ms. Then *vcm=* gives EF a tenth of the carrier in a slow and strong modcod: in the fades some of the plain pings are lost, none of the marked ones. Image
*proxy_trixie*::

    cloonix cli nemo demo satellite/priorities.py
    cloonix cli nemo cnf sat1 gw1 fwd_bw=2000
    cloonix cli nemo cnf sat1 gw1 dscp=on
    cloonix cli nemo cnf sat1 gw1 fwd_bw=54000 vcm=4:10:ef
    cloonix cli nemo cnf sat1 st1 fade_down=onoff:3000:3000:14
    cloonix cli nemo sniff web eth0 --dump icmp

**History.** IP had a byte for the type of service in 1981. The Differentiated Services of 1998 gave
it six bits, and Expedited Forwarding, EF, a queue served before the others, for the voice. DVB-S2
added VCM: a part of the carrier at a fixed modcod, beside the one that follows each terminal.

Today: the operators serve the voice first by its mark; VCM carries what must be read in all
weathers.


satellite/scpc.py
=================

.. image:: /svg/demo_scpc.svg
   :align: center
   :width: 100%

A news truck and a home, image *trixie*. On the shared slots, a ping of the truck every 4 s takes one to two seconds. On a carrier of its own, 520 ms. The home shares what is left::

    cloonix cli nemo demo satellite/scpc.py
    cloonix cli nemo cnf sat1 st1 cra=0 rbdc=20000
    cloonix cli nemo cnf sat1 st1 access=scpc scpc_bw=2000
    cloonix cli nemo cnf sat1 show

**History.** For small stations COMSAT designed SPADE in the early 1970s: each call took a carrier
of its own, single channel per carrier, SCPC. The trucks of television news send their pictures this
way.

Today: SCPC carries what must never wait, a truck at an event, the trunk of a cellular site; the
homes share slots, at a lower price.


satellite/sensors.py
====================

.. image:: /svg/demo_sensors.svg
   :align: center
   :width: 100%

Four wells publish their readings by MQTT, on slots drawn at random, among 60 packets a frame of terminals that do not exist. The demo counts the tries that collided with *aloha=dsa*, then with *aloha=crdsa*, fewer. Image *mqtt_trixie*::

    cloonix cli nemo demo satellite/sensors.py
    cloonix cli nemo cnf sat1 gw1 aloha=dsa aloha_simu=60
    cloonix cli nemo cnf sat1 show
    cloonix cli nemo sniff control eth0 --dump tcp port 1883

**History.** Norman Abramson linked the islands of Hawaii by radio in 1971: a terminal of ALOHAnet
sent when it had something, and again when no answer came. Slots doubled what it carries, in 1972.
At the European Space Agency, CRDSA, of 2007, sends each packet twice and uses the ones read to find
the others.

Today: the logon of every satellite terminal and the short messages of sensors, buoys and trucks go
at random.


satellite/regions.py
====================

.. image:: /svg/demo_regions.svg
   :align: center
   :width: 100%

Two beams, a gateway for each, the two gateways on one lan, image *trixie*. From north to south a ping takes a second, by the ground. When the satellite switches the frames itself, half a second, and nothing on the ground. Then the gateway of the south is put behind a link between two satellites, 80 ms
more::

    cloonix cli nemo demo satellite/regions.py
    cloonix cli nemo cnf sat1 fwd_mode=ip rtn_mode=ip
    cloonix cli nemo cnf sat1 gw2 isl=on
    cloonix cli nemo cnf sat1 isl_delay=40
    cloonix cli nemo sniff south eth0 --dump icmp

**History.** A call of Iridium, in 1998, went from satellite to satellite down to a gateway anywhere
on Earth. Spaceway 3, in 2007, was the first commercial geostationary satellite to read its packets
and switch them between its beams. The low constellations have carried laser links since 2021.

Today: a satellite covers a continent with tens or hundreds of beams, each with its gateway on the
ground; a few switch on board.
