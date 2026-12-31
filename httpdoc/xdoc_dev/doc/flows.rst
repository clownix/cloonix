===========================
Signalling and data flows
===========================

.. container:: inshort l1

   **The way in.** Every socket and every flow: a command, a lan, the
   canvas, a guest, a capture, the nat, the c2c, the life of a helper.
   **Read before:** :doc:`client-paths`.

The **control plane** carries requests and answers: text rpc, one json line per
message, every hop a socket. The **data plane** carries frames: it lives in the
namespace *cloonix_<net>*, and no frame of a guest crosses the main server.

.. image:: /svg/flow_planes.svg
   :align: center
   :width: 100%

Three rules hold on every path:

  * **One writer of the topology**, *cloonix-main-server*. A browser, a client, a
    demo reach it by the same rpc.
  * **An answer states a result.** A command is answered *ok* when the state it asked
    for is true. Where that takes time, *ack_pending.c* looks at it each time the
    server has served a message, every 20 ms at least, and answers *ok*, *ko* or
    *TIMEOUT* with the reason.
  * **A silence is measured** on *CLOCK_MONOTONIC*, with the credit of
    *stall_detect.h*, never by counting beats of the loop.


The sockets
===========

Every socket of a net, by who listens on it::

    tcp  cloonix_port (45211)            proxymous      doors frames, tls or plain, hmac
    tcp  4444                            proxymous      https of the canvas
    unix proxy_pmain.sock                doorways       what arrived on cloonix_port
         doors_<port>.sock                              its name for the clients of this account
    unix proxy_pjsweb.sock               gui-server     what arrived on 4444, decrypted
    unix sock/cloonix_switch             main-server    the rpc, one connection a client, from doorways
    unix sock/suid_power sock/lan        each program   its control link: the main server connects, and
         sock/doors_ctrl_sock                           hears the end of the program by its close
         sock/gui_server
         a2b/c<name> c2c/c<name>                        a sat, an lte and a bt are in a2b too
         nat_m/c<name> snf/c<port>
         proxymous proxymous_sig_stream.sock
    unix proxymous_demo.sock             proxymous      a demo to run, from the gui server
    unix nat_p/<nat> nat_p/<nat>_sock    proxymous      its link with a nat, the sockets of the host given to it
    unix dgram_c2c_<port>_tx.sock        c2c, proxymous one pair per c2c: the udp socket
         dgram_c2c_<port>_rx.sock                       handed over, then the peer and the mtu
    unix snf/<n>_<num>_pcap_sock         cloonix-snf    one per sniffed eth; the item for the
                                                        medium of a sat, an lte or a bt,
                                                        suid-power for an air
    unix sock/air_link                   suid-power     the frames of the radios of the kvm, from doorways
    unix sock/console_sock               suid-power     the console of a container, asked by the gui server
    unix dtach/<kvm> dtach/cnt_<cnt>     dtach          a console, for who attaches to it
    unix /cloonixmnt/tmp/unix_cloonix_cxp_sock
                                         cxp-srv        inside a guest, the agent's peer

The paths not absolute are under */var/lib/cloonix/<net>* or under the proxyshare
directory of the net, */dev/shm/cloonix_<net>*. Every socket is in memory: *sock*,
*dtach*, *c2c*, *nat_m*, *a2b*, *snf* and *log* of the work dir are links to the
proxyshare (*MEM_DIRS* of *glob_common.h*). On a disk, a busy journal holds the
bind of a socket for seconds. *sock* has the sockets of a kvm, *vm<id>_order*,
*vm<id>_qga*, *vm<id>_qdagent*, that of its agent; the agent of a cnt has *cnt_<name>/sock*, bound to */cloonixmnt/mountbear*.
*cloonix cli <net> dump pid* lists every process behind them.


A command from the client
=========================

.. image:: /svg/flow_cli_ack.svg
   :align: center
   :width: 100%

::

    cloonix cli nemo add cnt c1 eth=1 trixie

1. The client writes a doors frame: a 48 byte header, the json line, an
   hmac-sha256 keyed by *cloonix_passwd*. A client of the account that runs
   the net, on its machine, writes it straight to doorways, on
   *doors_<port>.sock* (*local_connect()* of the client): there the first frame
   alone is signed (:doc:`rpc`). Another one goes to
   *ip:port* in tls, which proxymous ends, relaying the bytes unread to
   *proxy_pmain.sock*. *CLOONIX_REQUIRE_TLS=1* asks for tls in every case.
2. doorways checks the hmac; a mismatch closes the connection without an
   answer.
3. The main server checks the request: the name is free, the image is in
   bulk, the eth list is valid. A refusal is answered at once, *ko* with
   its reason.
4. suid-power makes the container on one request, *cloonsuid_box_create*
   (:doc:`suid-power`). A step that fails leaves nothing of it, and gives the reason. A
   delete asked meanwhile is answered *ok* when the cnt is gone, the add *ko*.
5. Its answer says that the container runs, every eth in place: the client gets
   its *ok*, with the *tid* it sent.
6. cloonix-lan brings the port of each eth up in the namespace; a *plug* then
   puts it in the bridge of its lan.

The exit code of the client says which side ended the command
(*EXIT_REFUSED*, *EXIT_LOCAL*, *EXIT_BUG* of *cloonix/cloonix_client.py*)::

    0   the server said ok
    1   the server said no, its reason printed
    2   refused on this side: the line, the config, the connection
    3   the client itself failed

The same path serves *ssh*, *scp* and *files*, in a leg of type
*doors_type_dbssh*: see *The ways in*.


A lan
=====

::

    cloonix cli nemo plug c1 eth0 lan1

A lan is a bridge of the kernel in the namespace, made by cloonix-lan on the
first eth plugged into it and removed with the last one::

    main-server                       cloonix-lan, in the namespace     the kernel
    add_lan lan=lan1    ----------->  lan_add of lan_bridge.c   ---->   RTM_NEWLINK _b_lan1
    plug name=c1 ...    ----------->  lan_plug                  ---->   RTM_SETLINK its master
                        <-----------  OK plug name=c1 ...
    status ok to the client, topology event to the gui server

No program is on the way of a frame: the kernel learns the macs and forwards alone.
The namespace carries frames only: ipv6 is off in it, so that its devices have no
address and send no solicitation to the items that read their taps. A toy leaves
*/proc/sys/net* writable for this. An endpoint is unplugged before the lan it leaves empty is
removed: a lan never holds a port whose device has gone. What makes a bridge a wire:
:doc:`bin-switch`.


The canvas
==========

.. image:: /svg/flow_web.svg
   :align: center
   :width: 100%

The browser speaks https to proxymous on 4444; http typed for https gets a 302. The
gui server receives plain http on *proxy_pjsweb.sock*, checks the credentials and the
*Origin* against the *Host*, then turns a */ctl/<verb>* into the rpc a client would
send. The answer to the browser is the topology event, pushed on every */topo*
websocket: two browsers on one net see the same canvas.

A shell of the canvas is */sh-<net>/ssh/<vm>/ws*: the gui server runs
*cloonix-cxp-cli* under *forkpty* and relays the pty on the websocket.


Into a guest
============

::

    cloonix cli nemo ssh c1 "ip addr"

::

    client ==doors, dbssh leg==> proxymous -> doorways -> agent socket of c1
      kvm: a virtio port, /dev/virtio-ports/net.cloon.0 in the guest
      cnt: a unix socket bind-mounted into the container
    cloonix-agent -> /cloonixmnt/tmp/unix_cloonix_cxp_sock -> cloonix-cxp-srv
      EXEC PTY PUT GET PUTTREE GETTREE LIST, one operation per connection

No network interface of the guest is used: a guest with no eth, or whose network is
broken, stays reachable.

Every queue of the path has a bound, and a byte pipe is paced by
*header_val_xoff* and *header_val_xon* on its own number, either way::

    proxymous               64 kB a read (TRAF_READ_LEN); a side is not read
                            while more than 8 MB waits towards the other,
                            decided after each read, let go on a beat
    doorways -> agent       xoff while the client of the pipe is past
                            msg_tx_queue_high() (8 MB), xon under 1 MB
    agent -> doorways       xoff while more than 1 MB waits for the exec
                            server, xon under 256 kB; past 32 MB the pipe is
                            closed with a WARNING
    doorways                the client of a pipe is not read after an xoff of
                            the agent, nor while the backdoor of the guest is
                            past the mark
    agent                   no pipe is read while more than 8 MB waits for the
                            virtio port; no queue passes 64 MB
    agent                   30 pipes at most: the next is refused, a WARNING

An xoff or an xon leaves in the turn that decides it: the agent looks at the queue of
the virtio port last, after the pipes (*prepare_fd_set*). A pipe held 10 s with its
queues not shrinking is a WARNING in doorways, a virtio port that took nothing for 10 s
one in the agent.

A KERR of an agent is written in the guest, then sent on the port as *header_type_kerr*;
the exec server gives its own to the agent on *UNIX_KERR_SOCK* (*cxp_wire.h*). Doorways
passes ten lines per ten seconds per guest, as the event *agent_kerr*, and the main
server writes each in the syslog of the net::

    KERR: nemo guest k1: action.c:helper_rx_virtio_noctx line:314 WARNING byte pipe 41 refused: ...

A line that the port cannot take is counted, and the next one says how many were lost. A
request that the exec server refuses gives its text to the client and to its log; a put
cut on its way says how far it was written.


A capture
=========

.. image:: /svg/flow_sniff.svg
   :align: center
   :width: 100%

::

    cloonix cli nemo cnf c1 eth0 sniff=on
    cloonix cli nemo sniff c1 eth0 --dump icmp

*cnf <name> eth<i> sniff=on* starts one *cloonix-snf* on the port of the eth. It serves
*snf/<n>_<num>_pcap_sock*, one connection per subscriber:

  * **the client**: *pcap_relay.c* of the main server reads the stream, applies the
    filter of *pcap_filter.c* (a tcpdump-like grammar, no libpcap) and sends
    *pcap_traffic* messages on the doors connection: type 0 the pcap file header, type 2
    the records of one read, up to 32 kB (*PCAP_BATCH_MAX*), *pkt_nb* the number of the
    first, *nb* how many. A client with no *"batch":1* in its *pcap_open* gets a type 1
    per packet. Past *msg_tx_queue_high()* (8 MB) waiting towards one client, its packets
    are dropped and counted. A stream that ends is a WARNING, but at a stop of the net.
  * **the client, a file**: *sniff --pcap* with no filter, on the machine of the net, asks the same way, then
    subscribes itself (*pcap_straight()*): the bytes of the snf are those of the file, no base64, no relay. In a
    toy, or when the socket is not reached, it goes on by the server.
  * **the canvas**: a *cloonix-webshark* of the gui server subscribes and sends the
    dissected rows to the browser; the */rec* websocket of PcapRec starts a thread per
    eth, which copies its own subscription into a *.pcap* file.

Each subscriber gets the file header first, then whole records: one that joins late reads
a valid stream. A webshark replaced or closed is reaped before the gui server answers
(*child_stop* of *web_ctl.c*), since the next one binds the same path.

The bounds of a webshark (*webshark.c*), each crossed with a WARNING::

    MAX_CLIENTS      8          clients, the 9th gets a 503
    RX_BUFSIZE       65536      65535 bytes for a frame and its header
    RX_HEADER_SEC    10 s       the request header, then closed
    TX_HIGH_WATER    4 MB       queued to a client: xoff, its rows dropped and
    TX_LOW_WATER     1 MB         counted, xon with the count below 1 MB
    TX_HARD_CAP      8 MB       not even a control message passes
    TX_STALL_SEC     30 s       a client taking nothing is cut
    REPLAY_MAX_ROWS  5000       rows of the answer to a filter, of the history
    KEEP_RAW         200000     frames whose bytes are kept, for select,
                                bytes, a filter and the save
    MAX_PACKETS      500000     frames held, the capture stops there

Its page keeps the last 20000 rows, *MAX_ROWS*, and puts those of the view alone in its table, *Rows* of *webshark.html*:
a whole table is laid out again at each batch.

**The dissectors of cloonix** are beside those of Wireshark:

  * *packet-quic.c* links libcrypto. It keeps for the whole capture the connections by
    their ids, the secrets of the keylog datagrams, the CRYPTO streams, and the plaintext
    of each packet: a filter shows it again, and opens one whose key came after it. The
    first two bounds are crossed with a WARNING::

        CONN_MAX         1024       connections, a new one shown closed
        KEYLOG_MAX       1024       client randoms of keylog, a new one dropped
        CRYPTO_MAX       8192       bytes of a CRYPTO stream put back, per level
                                    and direction, the rest not read
        COALESCED        8          packets read in one datagram

  * *packet-stun.c*: STUN (RFC 8489), ICE and TURN (RFC 8656), found on any udp port by the
    magic cookie; the rest of that 5-tuple is sorted by its first byte (RFC 7983) and given
    to DTLS, ChannelData, RTP or RTCP. DTLS shows its records and the type of each
    handshake message.
  * *packet-lldp.c*, *packet-ptp.c* and *packet-sctp.c* are those of Wireshark 4.4 less what
    webshark does not hold: the manufacturer of an OUI, the CIP TLV of ODVA, the name of an
    SCTP port.

A filter that does not compile is an error to its client and changes nothing. A webshark writes
no file: it gives its pcap at */save.pcap*, to the browser that downloads it, or to the gui server,
which writes it at the path asked (*web_save.c*). A path refused is an error and a WARNING.

**The server of a capture** is *pcap_fan.c* of the io library, for an eth in its snf, for an
air in suid-power, for a sat, an lte or a bt in the helper of the item. It takes 16
subscribers, gives each the file header then every record, and queues 4 MB for one that is
behind; past them its records are dropped whole and counted, a WARNING at the first and one at
the end with their number. The others lose nothing. With no subscriber no record is made.

An snf with no subscriber (*port_ring.c*) has its packet socket bound to a protocol that no
frame has: it sleeps. With one, the frames are copied, both ways, in a ring of 8 MB
(TPACKET_V3) read every 2 ms by a timer: waking at each frame would cost the sender. The
large segments are cut into the frames of the cable. The bytes and packets of the port, the
activity on the canvas, are the counters of the kernel, asked by netlink (RTM_GETSTATS) every
50 ms, every 200 ms after a second with none. The kernel answers behind its lock of the links,
half a second when lans are deleted: a thread of the snf waits there (*eventfull.c*), not the
loop, that has the frames to take.

**What is wanted, what is there** (*snf.c* of the main server). The type of an interface says
that it is sniffed: *snf_set()* changes it, at a *sniff=* and at the delete of the item, nowhere
else. The record of the snf says what is there: made at its launch, freed when its process has
ended, which the control link tells by its close. *sniff=on* is answered once the snf serves its
socket; *sniff=off* once the record is gone. At the end of a record the interface is asked again:
still sniffed, it gets another snf. So a *del* then an *add* of the same name, or an off then an
on, need nothing more.

.. image:: /svg/flow_snf_restart.svg
   :align: center
   :width: 100%

An snf that ends on its own is a WARNING, and 300 ms later another one is on the port. After five
ends in a row, none up for a minute, it is given up with an ERROR; a *sniff=on* tries again. One
that does not end 4 s after it was told, or says nothing for 20 s, is killed, with a WARNING.

A *pcap_open*, or the webshark of the canvas, that comes before the capture is served waits for it,
10 s at most (*open_ready()* and *open_go()* of *pcap_relay.c*): a restart is never a refusal. A socket removed by
hand is found then, and another snf takes the place.


The nat
=======

.. image:: /svg/flow_nat.svg
   :align: center
   :width: 100%

No bridge, no iptables rule, no route on the host. The kernel does the tcp of a guest, in a
network namespace that *cloonix-nat* makes for itself:

  1. The syn of the guest is kept. The engine takes a socket of the host, opened by proxymous as
     the user, and connects it to the peer; 10.117.0.1 is 127.0.0.1 of the host.
  2. The peer refuses: the guest gets a reset. It never answers: the guest hears nothing, and
     tries again.
  3. It accepts: the syn is written to a tap of the private namespace, where a listener waits. Its
     source becomes an address of 10.64.0.0/12 that names this tcp. All that follows goes the same
     way, both ways: addresses, ports and checksum changed, the bytes never read.
  4. The two sockets, that of the guest and that of the host, go to the relay, which moves the bytes
     through a pipe (*splice*): they stay in the kernel.

So the windows, the losses, the congestion and the closing are those of the tcp of linux, on each
side. A tcp in ipv6 goes to the same listener in ipv4, a mss 20 bytes smaller told to the guest.

A **published port** is the same path the other way: proxymous binds the port of the host, the
engine accepts and connects inside, and the syn leaves on the lan for 10.117.0.10, or for the last
ipv4 that spoke to the nat when nobody has that address. The peer is seen under its own address
when it is ipv4, as the gateway when it is the host or ipv6. A change of the ports closes those not
in the new list, opens the new ones, and cuts no connection; a port that cannot be held is answered
at once, the ports before it kept.

Segments of up to 64 kB go as the guest gave them; those that come frame by frame are joined first
(*tap_big.c*, :doc:`bin-switch`). A pipe holds what one side gave and the other did not take; the tap
holds 16384 frames, what is dropped counted and said. A nat has 32768 tcp and 16384 flows of udp at one
time: past that, a tcp that ended 2 s ago and a flow silent for 10 s leave their room.


The c2c
=======

A c2c carries one lan of net A into net B. First the signalling, over the doors port of B:

.. image:: /svg/flow_c2c_sig.svg
   :align: center
   :width: 100%

The master is the net where the c2c was created. It connects to the *cloonix_port* of the peer with
its password, the peer creates its half, then each main server asks its proxymous for a udp port at
or above *c2c_udp_port_low* and sends it to the other. *cloonix cli <net> trace c2c* tells each state and the
time it took, from *master_c2c_start_done* to *master_up_process_running*.

Then the frames, which never cross a main server:

.. image:: /svg/flow_c2c.svg
   :align: center
   :width: 100%

Proxymous binds the udp socket on the host, df set, and hands it to *cloonix-c2c* over their datagram
pair (SCM_RIGHTS), then gives the address of the peer and the path mtu, read every 10 s.
*cloonix-c2c* opens its tap before it drops root, and has a thread each way (:doc:`bin-switch`). For each frame it:

  * rewrites the macs of arp and ip where the far lan needs it (*packet_arp_mangle.c*);
  * lowers the mss of the tcp syns, so that a full segment fits one datagram
    (*packet_mss_clamp.c*);
  * cuts a large segment into its frames, and joins those received (*tap_big.c*);
  * cuts a frame over the path mtu in up to eight chunks of one sequence number, put back at the far
    end (*c2c_wire.c*), never ip fragments.

The datagrams go to the kernel in bursts, 64 at most, made of runs of one size (UDP_SEGMENT,
UDP_GRO). On the wire nothing shows it. A kernel that refuses the runs has them sent one by one, with a WARNING.
A send refused for its size drops to 1280 and asks proxymous for the new path mtu. Five c2c at once at
most (*MAX_C2C*). The master makes a cut link again.


The life of a helper
====================

.. image:: /svg/flow_watchdog.svg
   :align: center
   :width: 100%

snf, a2b, sat, lte, bt-air, c2c and nat share *ctrl_link.c* of *lib_io_clownix*: one listening socket
for the main server, one live connection. The first *pid_req* must come within 5 s
(*CTRL_LINK_GRACE_MS*). Later, a silence of 20 s is told by a WARNING and waited out: a main server that ends closes
the connection. Every stop, no first *pid_req*, closed connection, failed tap or
*kil_req*, is the same *ctrl_link_stop*: its paths unlinked, one KERR line but for a *kil_req*, exit 0,
its taps gone with it. These silences are of 20 s::

    CTRL_LINK_BEAT_MS     20000   ctrl_link.c       the helpers: the main server, waited for
    PROXY_WATCHDOG_MS     20000   nat_main.c        nat: its proxymous leg
    SILENCE_MS            20000   lan_main.c        cloonix-lan: the main server, 500 ms beats
    C2C_PEER_SILENCE_MS   20000   c2c.c             the peer net of a c2c
    GUI_LIMIT_MS          20000   gui_server_mngt.c the gui server: killed, started again
    PEER_START_S          20 s    proxymous         a connection to the doors or the web
                                                    port with no first byte or no tls
                                                    handshake: closed

The main server asks an a2b, a sat, an lte, a bt and a nat for their pid each second
(*beat()* of *helper.c*). One that is not ready 10 s after its launch, or that
stops answering for 30 s, has its record freed: an ERROR, and a ko to the client that waits.

The doors port takes 256 connections (*g_doors* of *set_config.c*), the web port 128 (*g_web* of
*jsweb_relay.c*). Past them the oldest that has not shown the password is closed for the new one
(*relay_peer_room()* of *relay_peer.c*), with a WARNING; the new one is, when all have shown it. An answer
from behind the port is the sign that the password was right.

The airs of the wifi have no helper: their medium is a process of suid-power, :doc:`bin-air`.
