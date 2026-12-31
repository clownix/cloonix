=========================
Services and availability
=========================

.. container:: inshort l2

   **Level 2, use.** Proxies, mail, publish and subscribe, a phone call, video, a video call behind two
   NATs, a gateway that moves, a cluster, a throughput. **Read before:** :doc:`demos`; for the video and
   the call, :doc:`media`.

services/proxy.py
=================

.. image:: /svg/demo_proxy.svg
   :align: center
   :width: 100%

One request, two connections: that of the client ends at haproxy, which opens its own to one of two web servers. One server is stopped, and the time until the health check sees it is counted. Image
*proxy_trixie*::

    cloonix cli nemo demo services/proxy.py
    cloonix cli nemo sniff haproxy eth1 --dump tcp port 80

**History.** A reverse proxy ends the connection of the client and opens its own. Willy Tarreau
started HAProxy in 2000 to spread load between servers; Igor Sysoev wrote nginx from 2002 at
Rambler, in Moscow.

Today: nearly every public site is reached through one; its health check takes a dead server out
with no operator.


services/squid.py
=================

.. image:: /svg/demo_squid.svg
   :align: center
   :width: 100%

The client reaches the web by the proxy only. The first fetch comes from the server. At the second squid asks the server if the page has
changed, and gives the copy it holds. A forbidden name gets a 403. Image *squid_trixie*::

    cloonix cli nemo demo services/squid.py
    cloonix cli nemo ssh px "tail /var/log/squid/access.log"
    cloonix cli nemo sniff px eth0 --dump tcp port 3128

**History.** Squid comes from the cache of the Harvest project, of the early 1990s, and has had its
name since 1996. For years it was how an office got one path to the web, shared, cached and
filtered.


services/smtp.py
================

.. image:: /svg/demo_smtp.svg
   :align: center
   :width: 100%

*alice@a.lab* writes to *bob@b.lab*. *mailA* asks the DNS which host takes the mail of b.lab, then its address, then speaks SMTP to *mailB*. Image *smtp_trixie*::

    cloonix cli nemo demo services/smtp.py
    cloonix cli nemo sniff mailA eth1 --dump "tcp port 25 or udp port 53"
    cloonix cli nemo ssh userA "nc 10.1.0.1 25"
    cloonix cli nemo ssh mailB "cat /var/mail/bob"

The line of *nc* waits for you to speak SMTP: *EHLO me*, *MAIL FROM:<alice@a.lab>*, *RCPT TO:<bob@b.lab>*, *DATA*, a text,
a dot alone on its line, *QUIT*. The last line shows the mailbox of *bob*.

**History.** Jon Postel wrote SMTP in August 1982: a dialogue in text, HELO, MAIL FROM, RCPT TO,
DATA, that still runs unchanged. The MX record, which says which host takes the mail of a domain,
came in 1986. Wietse Venema released Postfix at IBM in December 1998.

Today: every mail crosses the internet by this dialogue, wrapped in TLS and checked by SPF, DKIM and
DMARC.


services/mqtt.py
================

.. image:: /svg/demo_mqtt.svg
   :align: center
   :width: 100%

A sensor publishes once, and the broker sends a copy to each of the two displays. A display that comes late gets the last message, kept by the broker. Image *mqtt_trixie*::

    cloonix cli nemo demo services/mqtt.py
    cloonix cli nemo sniff broker eth1 --dump tcp port 1883

**History.** Andy Stanford-Clark of IBM and Arlen Nipper of Arcom wrote MQTT in 1999 for the sensors
of oil pipelines, over satellite links paid by the byte: a header of two bytes, topics, a broker in
the middle. Roger Light wrote Mosquitto in 2009.

Today: it carries most connected sensors, home automation, and the device gateways of the large
clouds.


services/asterisk.py
====================

.. image:: /svg/demo_asterisk.svg
   :align: center
   :width: 100%

Two phones and an exchange, image *asterisk_trixie*. Phone 1 calls the exchange, which plays a tone; then phone 2, through the exchange; then the exchange cuts a call. Each call is read on the wire. *sngrep*, typed in a shell of
*pbx*, draws them; the last line, in another terminal, dials the tone, *100*::

    cloonix cli nemo demo services/asterisk.py
    cloonix cli nemo sniff pbx eth0 --dump udp port 5060
    cloonix cli nemo ssh pbx
    cloonix cli nemo ssh phone1 "sipp -sn uac -m 1 -r 1 -d 6000 -rtp_echo -i 10.0.0.2 -p 5060 -s 100 10.0.0.1:5060"

**History.** SIP, of 1999, sets up a call with messages like those of HTTP, INVITE, 200 OK, ACK,
BYE, and RTP carries the sound. Mark Spencer started Asterisk the same year, in Alabama, because a
telephone exchange cost more than writing one.

Today: SIP carries the telephones of companies and the voice of 4G and 5G; Asterisk runs the
exchanges of small companies and call centres.


services/hls.py
===============

.. image:: /svg/demo_hls.svg
   :align: center
   :width: 100%

A video server, a television, and an a2b between them that changes its rate every 24 s. The player follows, 6 s later, the time of the video it holds. Image *media_trixie*:

.. code-block:: none

    the line          the rendition chosen     the picture, 6 s later
    10 Mbit/s         720p, 2.8 Mbit/s         1280x720
    2 Mbit/s          480p, 1.2 Mbit/s         854x480
    640 kbit/s        240p, 400 kbit/s         426x240
    10 Mbit/s         720p                     1280x720

The *rate=* of an a2b is in kB/s, 1250 for 10 Mbit/s. The GET of each segment, on *tv* eth0, names its rendition::

    cloonix cli nemo demo services/hls.py
    cloonix cli nemo cnf line A2B rate=250
    cloonix cli nemo ssh tv "abrplay http://10.0.0.1/vod/master.m3u8 30"

**History.** The first players of the web kept a connection per viewer, at a rate the server chose.
Move Networks, around 2007, cut the video in small files at several rates, the player choosing the
next one. Apple published HTTP Live Streaming in 2009. Since CMAF, of 2018, the same files serve HLS
and DASH.

Today: most of the traffic that comes down the internet is video, fetched this way from caches.


services/dash.py
================

.. image:: /svg/demo_dash.svg
   :align: center
   :width: 100%

The same video by its DASH manifest, on the ground, then with the delay of a satellite: the first picture comes seconds late, since each step waits for a round trip of 0.56 s and TCP grows slowly. Image
*media_trixie*. With the last line, TCP keeps its speed between two segments::

    cloonix cli nemo demo services/dash.py
    cloonix cli nemo cnf line A2B delay=280
    cloonix cli nemo cnf line B2A delay=280
    cloonix cli nemo ssh srv "sysctl -w net.ipv4.tcp_slow_start_after_idle=0"

**History.** MPEG published DASH in April 2012: a manifest in XML, the segments named by a template.
Under it, TCP grows its window one round trip at a time and starts again after a silence: across a
geostationary satellite, half a second each. The operators split TCP with a proxy at each end of the
hop.

Today: DASH carries the video of most players that are not of Apple.


services/webrtc.py
==================

.. image:: /svg/demo_webrtc.svg
   :align: center
   :width: 100%

Two machines, each behind its box, and a STUN and TURN server between. *pcA* sends a test picture, *pcB* counts what it decodes. Image *media_trixie*:

.. code-block:: none

    the boxes                                     the video
    common ones                                   straight from box to box
    symmetric, a new port for each flow           none: no way is found
    the same, with a relay                        through the relay

::

    cloonix cli nemo demo services/webrtc.py
    cloonix cli nemo ssh natA "nft list ruleset"
    cloonix cli nemo ssh turn "tail -n 20 /var/log/turn.log"

In the webshark of *natA* eth1: *stun* for the checks and the relay, *dtls* for the keys, *rtp* for the video. The notions: :doc:`media`.

**History.** Google bought Global IP Solutions in 2010 and opened its code as WebRTC in 2011: a call
between two browsers, with no plugin. The IETF wrote how it crosses the network: ICE, STUN, TURN,
DTLS, SRTP. The W3C made it a standard in January 2021.

Today: the video calls of the web run on it; those that no direct way joins go through a relay.


services/live.py
================

.. image:: /svg/demo_live.svg
   :align: center
   :width: 100%

A camera encoded in real time, cut in segments of 6 s, then of 1 s. A segment is in the playlist once it is closed: its first picture has waited its whole length. Image *media_trixie*:

.. code-block:: none

    segments   listed after their first picture   a player 3 segments behind
    6 s        about 6.2 s                        about 24 s
    1 s        about 1.3 s                        about 4 s

The playlist holds the last six segments, and the file of an old one is erased: a late viewer gets a 404::

    cloonix cli nemo demo services/live.py
    cloonix cli nemo ssh tv "curl -s http://10.0.0.1/live/live.m3u8"
    cloonix cli nemo cnf line A2B delay=300

**History.** A server lists a segment once it is closed, and a player starts three segments behind
the end: with those of 10 s that Apple first advised in 2009, a viewer was half a minute late. Apple
advised 6 s in 2016, and gave a low latency HLS in 2019, with parts of a fraction of a second.

Today: the live channels have segments of 2 to 6 s, and the low latency forms where seconds count.


availability/vrrp.py
====================

.. image:: /svg/demo_vrrp.svg
   :align: center
   :width: 100%

Two routers share the gateway address of two lans, image *vrrp_trixie*. The cables of the first are cut during a ping. The second hears three announcements missing, takes the address, and tells the lan by an ARP that nobody asked for. The ping counts the
hole; with the cables mended, the first takes the address back::

    cloonix cli nemo demo availability/vrrp.py
    cloonix cli nemo cnf rt1 eth0 link=down
    cloonix cli nemo sniff client eth0 --dump ip proto 112

**History.** Cisco had two routers share one address by HSRP in 1994; the IETF wrote the open form,
VRRP, in 1998. The master tells every second that it lives; when the others stop hearing it, the one
of highest priority takes the address and tells the lan. Alexandre Cassen wrote Keepalived in 2000.

Today: the gateway of most racks of data centres is such an address, and that of many pairs of load
balancers.


availability/cluster.py
=======================

.. image:: /svg/demo_cluster.svg
   :align: center
   :width: 100%

The address of a service lives on one of two machines. The machine that has it is put in standby, and the address goes to the other. The machines talk on udp 5405. Image *cluster_trixie*::

    cloonix cli nemo demo availability/cluster.py
    cloonix cli nemo ssh nodeA "crm_mon -1"
    cloonix cli nemo sniff nodeA eth0 --dump udp port 5405

**History.** Corosync tells every machine who is in the cluster. Pacemaker, led for years by Andrew
Beekhof, decides where each service runs, and moves it when a machine leaves.

Today: the two are the high availability of Red Hat, SUSE and Debian, behind databases and file
servers. Production adds fencing, which cuts the power of a machine in doubt.


watching/perf.py
================

.. image:: /svg/demo_perf.svg
   :align: center
   :width: 100%

The throughput of TCP over one cable, an a2b: as it is, with a delay, with losses, with both, then with a rate that two flows share. Image *perf_trixie*::

    cloonix cli nemo demo watching/perf.py
    cloonix cli nemo ssh receiver "iperf3 -s -D"
    cloonix cli nemo ssh sender "iperf3 -c 10.0.2.10 -t 5"
    cloonix cli nemo ssh sender "mtr -r -c 5 10.0.2.10"

**History.** Van Jacobson wrote the congestion control of TCP in 1988, after the collapses of 1986:
the throughput of a flow is its window divided by its round trip. iperf3 is of the ESnet group at
Berkeley, 2014; mtr, by Matt Kimball in 1997, is traceroute and ping on one screen.

Today: they are the first two tools before a slow path, and the reason a TCP across an ocean needs
large windows.
