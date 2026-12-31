===========================================
Video and calls: from the segment to WebRTC
===========================================

.. container:: inshort l2

   **Level 2, use.** How a video and a call cross the internet: renditions, segments, HLS and DASH, the player and
   TCP; RTP, the NATs, STUN, TURN, ICE, the keys; each with a demo. **Read before:** :doc:`wired`.

A video can wait, a call cannot:

.. code-block:: none

                        a video                   a call
    transport           TCP, HTTP                 UDP, RTP
    delay accepted      seconds                   150 ms or so one way
    a lost packet       sent again                lost, hidden by the codec
    who adapts          the player, segment by    the sender, its encoder,
                        segment                   picture by picture
    the server          a web server and caches   none, or a relay


The video: renditions and segments
==================================

A codec, H.264, VP8, H.265, AV1, sends most pictures as their difference with the ones before, and a whole one, a **key frame**, from time to
time: a **GOP** is a key frame and what follows from it. The server encodes the film several times, its **renditions**:

.. code-block:: none

    rendition   picture     rate          in the demos
    240p        426x240     400 kbit/s    chunk-stream0
    480p        854x480     1.2 Mbit/s    chunk-stream1
    720p        1280x720    2.8 Mbit/s    chunk-stream2

Each is cut in **segments** of a few seconds that start on a key frame, so the player can change its rendition from one to the next. The files are
fragmented MP4, CMAF. In cloonix, *mediapack*, in the image *media_trixie*, makes them from a test picture. In the net of the demo, whose
server is *srv*, television *tv* and line *line*::

    cloonix cli nemo demo services/hls.py
    cloonix cli nemo ssh srv "mediapack /var/www/html/vod 100"


The manifests: HLS and DASH
===========================

A **manifest** tells the player what exists. **HLS**, of Apple, has a playlist of the renditions, and for each a playlist of its segments::

    #EXT-X-STREAM-INF:BANDWIDTH=1202356,RESOLUTION=854x480,CODECS="avc1.64001e"
    media_1.m3u8

**DASH**, of MPEG, has one file in XML, the MPD::

    <Representation id="1" bandwidth="1200000" width="854" height="480">
    <SegmentTemplate duration="2000000" media="chunk-stream$RepresentationID$-$Number%05d$.m4s">

The same segments serve both. The manifest of a live stream grows, and the player stays a few segments behind: long segments make a late picture. Demos: *services/hls.py*,
*dash.py*, *live.py*.


The player
==========

The player fetches the segments one after the other into a buffer, and shows from it. It measures the rate of each, and takes for the next the highest rendition that fits under
that rate, with a margin: **ABR**, adaptive bitrate. When the network gives less than the rendition the buffer empties, and an empty buffer is a **stall**: the picture freezes.

*abrplay* is such a player with no screen: 6 s ahead, a margin of 80%. It writes each choice, each picture and each stall::

    cloonix cli nemo ssh tv "abrplay http://10.0.0.1/vod/master.m3u8 30"
    cloonix cli nemo cnf line A2B rate=250


TCP under the player
====================

Each segment is a GET over TCP. TCP starts with 10 packets and doubles at each round trip until it fills the line; after a silence it starts again from 10. On a line of 10 Mbit/s and 1 ms, 700 kB come in 0.6 s.
Across a geostationary satellite a round trip lasts 0.56 s: the same segment needs some six of them before TCP is at full speed, and the player believes the line is slow.

The satellite operators put a proxy at each end of the hop, which answers TCP at once. An a2b with a delay is the hop without them::

    cloonix cli nemo cnf line A2B delay=280
    cloonix cli nemo cnf line B2A delay=280


The call: RTP and its signalling
================================

The sound and the pictures go in **RTP** over UDP: each packet has a number, a time, a source. **RTCP** beside it reports the losses. The receiver keeps a short **jitter buffer** to put the
packets back in time.

Before that, the two ends agree: the **offer** of one, the **answer** of the other, in **SDP**: the codecs, the addresses, the keys. How these lines travel is the **signalling**: SIP for a telephone (*services/asterisk.py*), a
websocket in most pages. In the demo, *rtcsignal* passes them over TCP 8443.


The NATs
========

A packet that leaves from 10.1.0.2:5000 goes out of the box from its public address and a port of the box, the **mapping**. What comes back to that port goes in; what comes from somewhere unknown is dropped, the
**filtering**. Two kinds of boxes:

.. code-block:: none

    the common one    the same public port whatever the machine talks to: the port that a
                      server saw is good for anybody
    symmetric         a new public port for each place it talks to: the port that a server saw
                      is good for that server alone


STUN, TURN and ICE
==================

**STUN** is a question to a server on the internet: from where do you see me? **TURN** is a relay: the server gives the machine an address and forwards to its peers. **ICE** finds the way. Each end gathers its **candidates**:

.. code-block:: none

    host      its own address, 10.1.0.2:5000
    srflx     the one its box gives it, as the STUN server saw it, 198.51.100.1:5000
    relay     the one that TURN gave it
    prflx     one learnt from a check that came in

It sends them by the signalling. Then each end tries every pair, a STUN question from one candidate to the other. A question that goes out opens the box for what comes back: with common boxes the call goes straight from box
to box. With symmetric ones only a pair with a relay works, and the media go through the TURN server. One end then **nominates** the pair to use. Demo: *services/webrtc.py*.

A relay on the internet must refuse private addresses as peers, *denied-peer-ip* of coturn: else a client would reach through it what is behind the server.


DTLS and SRTP
=============

On the pair chosen, the two ends make a **DTLS** handshake, the TLS of UDP; the fingerprint of each certificate was in the SDP. It gives the keys of **SRTP**: RTP with its content ciphered and its header in clear. STUN, DTLS and RTP share the same port, told
apart by their first byte.

*rtcpeer* is a call with no browser: one end sends a test picture, the other counts what it decodes, and each writes its candidates and the pair chosen. The demo leaves
its boxes symmetric, so the call goes by the relay: *--turn* gives its name, its password and its address::

    cloonix cli nemo demo services/webrtc.py
    cloonix cli nemo ssh pcB "rtcpeer answer 198.51.100.10 --turn demo:cloonix@198.51.100.10 --seconds 20 </dev/null >/tmp/answer.log 2>&1 &"
    cloonix cli nemo ssh pcA "rtcpeer offer 198.51.100.10 --turn demo:cloonix@198.51.100.10 --seconds 15"
    cloonix cli nemo ssh pcB "cat /tmp/answer.log"


Watch it
========

.. code-block:: none

    the GET of each segment        cloonix cli nemo sniff tv eth0 --dump tcp port 80
    the segments served            /var/log/nginx/access.log of srv
    in webshark
      the checks of ICE            stun
      the nomination               stun.att.type == 0x0025
      the address STUN saw         stun.att.ipv4
      the relay of TURN            stun.type.method == 0x0003, stun.channel
      the handshake of DTLS        dtls.handshake.type
      the media                    rtp, rtcp

The players are those of GStreamer, the web server nginx, the relay coturn, the boxes of the homes containers with nftables.
