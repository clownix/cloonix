========================================
The wire: from the cable to the internet
========================================

.. container:: inshort l1

   **Level 1, discover.** Networks from zero: packets, frames, addresses, ARP, a ping, routes, ports,
   DHCP, DNS, NAT, each with a figure and lines to type. The other chapters take these notions as known.
   **Read before:** nothing.

One notion after the other, each used by the next. To type the lines, a net is started and the image *trixie* is there
(:doc:`first-demo`). *cloonix cli nemo del all* erases what the net holds: the first block begins by it. A *sniff* prints
until ctrl-c: give it a terminal of its own.


A message cut into packets
==========================

.. image:: /svg/packets.svg
   :align: center
   :width: 100%

A computer cuts what it sends into **packets**, of fifteen hundred bytes at most as a rule, each with the address of its
destination. The packets of many conversations share the same cables, and one that meets a broken link takes another way. At each
crossing a **router** reads the address and chooses the next link. At the end the receiver puts the packets back in order.

Paul Baran in 1964 and Donald Davies in 1965 had this idea, each on his own; Davies gave the *packet* its name. The ARPANET
carried its first ones in 1969; the internet comes from it.


An envelope in an envelope: the layers
======================================

.. image:: /svg/layers.svg
   :align: center
   :width: 100%

Each layer puts its header in front of what the one above gave it:

* 7, **the application**: what the program says, *GET /index.html*;
* 4, **the transport**: TCP or UDP, and the two **ports**: which program;
* 3, **the network**: IP, and the two **IP addresses**: from which machine to which;
* 2, **the link**: Ethernet or wifi, and the two **mac addresses** of this one hop.

A switch reads the layer 2, a router the layer 3, the receiving machine the layer 4. The numbers come from the OSI model of the ISO, of
seven layers; the internet uses four. **In cloonix** a capture shows the whole frame, and webshark unfolds it layer by layer.


The cable, the switch and the frame
===================================

.. image:: /svg/eth_frame.svg
   :align: center
   :width: 100%

An Ethernet frame starts with two **mac addresses**, the destination and the source, then says what it carries, then the packet, then a
checksum. A card has its mac from its maker; a virtual card gets one by software. *ff:ff:ff:ff:ff:ff* is the **broadcast**: every machine of the
cable takes the frame. Ethernet was designed by Robert Metcalfe and David Boggs in 1973.

.. image:: /svg/lan_flood.svg
   :align: center
   :width: 100%

A **switch** joins the cables. It learns behind which port each mac is, and sends a frame there only; a broadcast, or an unknown destination, goes to
every other port.

**In cloonix** the switch with its cables is a **lan**. It appears with its first cable::

    cloonix cli nemo del all
    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add cnt cnt2 eth=1 trixie
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo plug cnt2 eth0 lan1
    cloonix cli nemo ssh cnt1 "ip link show eth0"

The mac is on the line *link/ether*.


An IP address and its prefix
============================

.. image:: /svg/ip_prefix.svg
   :align: center
   :width: 100%

A mac names a card on one cable; an **IP address** names a machine on the whole internet: four numbers from 0 to 255, *1.1.1.1*. The **prefix**, */24*, says
how many of its 32 bits name the network: here the first three numbers. Two machines of the same network send each other their packets directly. For
any other destination they send to a **gateway**, a router that knows further.

Three ranges are for private networks: *10.0.0.0/8*, *172.16.0.0/12*, *192.168.0.0/16*. On the internet *1.1.1.1* belongs to somebody; on a lan with no way out, it is free. IPv6 has 128 bits and the same idea of a
prefix: *address/ipv6.py*.

**In cloonix**, an address on each, then the route it makes::

    cloonix cli nemo cnf cnt1 eth0 ip=1.1.1.1/24
    cloonix cli nemo cnf cnt2 eth0 ip=1.1.1.2/24
    cloonix cli nemo ssh cnt1 "ip route"

*1.1.1.0/24 dev eth0*: all that network is reached by eth0, directly.


ARP: from an IP address to a mac address
========================================

.. image:: /svg/arp.svg
   :align: center
   :width: 100%

To send to 1.1.1.2, cnt1 needs its mac. It asks everybody, by a broadcast: *who has 1.1.1.2?* The machine that has it answers with its mac, kept a few minutes in
the **arp table**. ARP was written by David Plummer in 1982.

**In cloonix**, a capture in one terminal::

    cloonix cli nemo sniff cnt1 eth0 --dump arp

and in another, a ping, the table, then the table emptied, so that the next ping asks again::

    cloonix cli nemo ssh cnt1 "ping -c 1 1.1.1.2"
    cloonix cli nemo ssh cnt1 "ip neigh"
    cloonix cli nemo ssh cnt1 "ip neigh flush dev eth0"


One ping, four frames
=====================

.. image:: /svg/ping_journey.svg
   :align: center
   :width: 100%

*ping* sends an *echo request* and waits for the *echo reply*. The first one costs four frames: the ARP question, its answer, the request, the reply. The next ones cost two. A
reply proves that the way works in both directions. Mike Muuss wrote ping in 1983 and named it after the sound of a sonar.

**In cloonix**, the two kinds captured, then a cable taken off and put back::

    cloonix cli nemo sniff cnt1 eth0 --dump arp or icmp

    cloonix cli nemo ssh cnt1 "ping -c 5 1.1.1.2"
    cloonix cli nemo unplug cnt2 eth0
    cloonix cli nemo ssh cnt1 "ping -c 3 1.1.1.2"
    cloonix cli nemo plug cnt2 eth0 lan1


Routers and the routing table
=============================

.. image:: /svg/router_table.svg
   :align: center
   :width: 100%

A **router** has an interface on each network it joins. It looks up the destination of a packet in its **routing table** and sends it out by the interface found there, in a new frame for the mac of the next hop. The
longest prefix that matches wins; the *default* route takes the rest. Each router lowers the *ttl* of the packet by one, and a packet at zero dies: a loop does not last.

.. image:: /svg/real_internet.svg
   :align: center
   :width: 100%

The internet is this, repeated. The frame changes at every hop, the IP addresses inside stay the same.

**In cloonix**, a router *r1* between two lans::

    cloonix cli nemo del all
    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add cnt r1 eth=2 trixie
    cloonix cli nemo add cnt cnt2 eth=1 trixie
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo plug r1 eth0 lan1
    cloonix cli nemo plug r1 eth1 lan2
    cloonix cli nemo plug cnt2 eth0 lan2
    cloonix cli nemo cnf cnt1 eth0 ip=1.1.1.1/24 gw=1.1.1.254
    cloonix cli nemo cnf r1 eth0 ip=1.1.1.254/24
    cloonix cli nemo cnf r1 eth1 ip=2.2.2.254/24
    cloonix cli nemo ssh r1 "sysctl -w net.ipv4.ip_forward=1"
    cloonix cli nemo cnf cnt2 eth0 ip=2.2.2.7/24 gw=2.2.2.254
    cloonix cli nemo ssh cnt1 "ping -c 5 2.2.2.7"
    cloonix cli nemo ssh r1 "ip route"

The replies come with *ttl=63*: 64 less one router. With *ip_forward=0*, *r1* keeps its addresses and passes nothing. Here the routes are typed. In a real network programs talk to each other and write them, OSPF inside an
operator, BGP between operators: package 4 of :doc:`learn`.


Ports: TCP and UDP
==================

.. image:: /svg/ports.svg
   :align: center
   :width: 100%

The **port**, a number up to 65535, says which program of the machine a packet is for: 22 ssh, 53 DNS, 80 http, 443 https. Two addresses and two ports name one connection.

**UDP** sends single datagrams, and nothing twice: DNS, NTP, voice. **TCP** opens a conversation, numbers every byte, and sends again what was lost: a page, a file. TCP comes from the work of Vint Cerf and
Bob Kahn in 1974, UDP from Jon Postel in 1980.

.. image:: /svg/tcp_handshake.svg
   :align: center
   :width: 100%

**In cloonix**, a page in http on port 8080 and in https on port 8443. Capture in one terminal, fetch the page in another: its text is on the
wire in the first, not in the second::

    cloonix cli nemo demo security/tls.py

    cloonix cli nemo sniff web eth0 --dump tcp port 8080
    cloonix cli nemo ssh client "curl -s http://10.0.0.2:8080/"

    cloonix cli nemo sniff web eth0 --dump tcp port 8443
    cloonix cli nemo ssh client "curl -s --cacert /tmp/web.pem https://10.0.0.2:8443/"

Beyond TCP, QUIC, Multipath TCP and SCTP have a toy of their own: `Toy demos <../../build-toy/toy.html>`_.


DHCP: an address handed out
===========================

.. image:: /svg/dhcp.svg
   :align: center
   :width: 100%

A phone that joins a wifi asks for its address, by a broadcast since it has none. Four messages: DISCOVER, OFFER, REQUEST, ACK. The server gives an address for a time, the **lease**, with the gateway and the DNS servers. DHCP is of Ralph
Droms, 1993.

**In cloonix**, one server for two lans, a client on each, and two **relays** that carry the questions to it. The last line, in a second terminal, has
a client ask again::

    cloonix cli nemo demo address/dhcp.py
    cloonix cli nemo sniff relay1 eth1 --dump "udp port 67 or udp port 68"
    cloonix cli nemo ssh clientA "dhcpcd -4 -n eth0"


DNS: a name turned into an address
==================================

.. image:: /svg/dns.svg
   :align: center
   :width: 100%

A program asks a **resolver** for the address of a name. The resolver asks the **root** servers, which name those of *net.*, which name those of *clownix.net.*, which have the answer: an *A* record in IPv4, *AAAA* in IPv6. It
keeps the answer for the time allowed. DNS was designed by Paul Mockapetris in 1983.

**In cloonix**, two resolvers, a server and routing between them. *rndc flush* empties the memory of the resolver, so that it asks the server; the capture, in
a terminal of its own, shows the question::

    cloonix cli nemo demo address/dns.py
    cloonix cli nemo sniff dns1 eth1 --dump udp port 53

    cloonix cli nemo ssh dns1 "rndc flush"
    cloonix cli nemo ssh user1 "dig +short user2.demo.lab"

Cut the routing, and the names stop: the trouble seems to be DNS, its cause is a route::

    cloonix cli nemo cnf dns1 eth1 link=down
    cloonix cli nemo ssh dns1 "rndc flush"
    cloonix cli nemo ssh user1 "dig +time=2 user2.demo.lab"


NAT: the way out
================

.. image:: /svg/nat_inout.svg
   :align: center
   :width: 100%

A home has one public address and several machines with private ones. The box writes its public address and a port of its own on each connection that leaves, and keeps a table for the answers. From outside, no connection comes in, unless a
port is **published**.

**In cloonix** a net is closed until a **nat** opens the way out::

    cloonix cli nemo del all
    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add nat nat1
    cloonix cli nemo plug nat1 lan1
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo cnf cnt1 eth0 ip=10.117.0.10/24 gw=10.117.0.1
    cloonix cli nemo ssh cnt1 "ping -c 3 9.9.9.9"

*9.9.9.9* is a machine of the internet. The demo *cloonix/nat.py* goes further.


What to do next
===============

The course, :doc:`learn`, plays each of these notions in this order, then puts the same IP on the air, on a satellite and on a cell. A habit to keep: a counter inside a machine tells what the machine believes, a capture tells what crossed the cable.
