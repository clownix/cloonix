.. image:: /svg/toy_transport.svg
   :align: center
   :width: 100%

TCP carries most of what crosses the internet. The transports after it do what it cannot. **QUIC**, under HTTP/3, sets up
in one round trip, keeps a loss from holding back the other streams, and survives a change of address. **Multipath TCP**
spreads one connection over several paths. **SCTP** keeps an association alive across two networks; it carries the
signalling of telephony and of the 4G and 5G cores. TCP changed too: for **CUBIC** a loss means a full path, **BBR**
measures the path.

In most demos a *client*, 10.0.0.1, and a *server* or *web*, 10.0.0.2, are joined by an a2b, the cable that delays,
loses and slows, *A2B* being the way to the server. The Multipath TCP and SCTP demos have two networks; *migration.py*
has a NAT between the two::

    http3.py             HAProxy serves a page by HTTP/2 on tcp 443 and by HTTP/3
                         on udp 443, Alt-Svc in its replies; curl, 50 ms each way:
                         the first byte after three round trips, then two
    quic_initial.py      a capture of a fetch by HTTP/3, its Initial packets
                         opened with the keys the connection id gives: the server
                         name, the ALPN, the cipher; the other packets closed
    hol.py               ten streams of messages on one connection, 2% lost:
                         over TCP every loss holds all the streams back, over
                         QUIC its own stream only
    migration.py         a NAT rebinds in the middle of a download: the TCP
                         download stalls, the QUIC one moves to the new address
                         after a PATH_CHALLENGE, the file whole
    zero_rtt.py          a second visit with the session ticket of the first:
                         the request in the first flight, one round trip sooner
    mptcp_aggregate.py   two cables of 300 kB/s: TCP takes one, MPTCP opens a
                         subflow on each and gets twice the rate; a TCP server
                         makes it fall back
    mptcp_failover.py    a cable pulled under a transfer: TCP stops, MPTCP goes
                         on by the other path
    sctp_multihoming.py  an association on two networks, the cable of the
                         primary pulled: the messages go on by the other one,
                         none lost
    sctp_streams.py      the ten streams of hol.py in one SCTP association: a loss
                         holds back its own stream only
    cc_loss.py           80 ms of round trip and 1% lost: CUBIC 2 Mbit/s, BBR 50
                         and more
    cc_bufferbloat.py    a 2 Mbit/s link and a queue of two seconds: CUBIC fills
                         it and a ping waits, BBR leaves it short

HAProxy serves HTTP/3 to curl in *http3.py* and *quic_initial.py*. The other QUIC demos run *quicdemo.py*, on aioquic,
the QUIC of Jeremy Lainé in python. The Multipath TCP and SCTP demos run *flowdemo.py*, which uses the standard library
only. Both are in */root* of the containers.

Multipath TCP is set with *ip mptcp*: here the server announces its second address, and the client accepts two more
paths::

    cloonix cli nemo ssh server "ip mptcp limits set subflow 2 add_addr_accepted 2"
    cloonix cli nemo ssh server "ip mptcp endpoint add 10.0.2.2 signal"
    cloonix cli nemo ssh client "ip mptcp limits set subflow 2 add_addr_accepted 2"

The SCTP demos shorten the timers of their containers, so that a path is given up in a second or two; the defaults take
tens of seconds.

Webshark decodes the options of Multipath TCP, the chunks of SCTP and QUIC. In QUIC only the Initial packets open for
who looks from outside: the name of the server, the ciphers. The rest needs the keys. The two ends of *quicdemo.py* send
theirs in the capture, and webshark opens the packets that follow; a packet that came before its key opens when it is
selected or filtered. HAProxy and curl send no keys::

    quic.keylog.label                         the secrets of a demo
    tls.handshake.extensions_server_name      the name in the ClientHello
    quic.long.packet_type == 1                the 0-RTT of zero_rtt.py
    quic.frame_type == 0x1a                   the PATH_CHALLENGE of migration.py
    quic.stream.stream_id == 4 && quic.stream_data
                                              the messages of one stream of hol.py
