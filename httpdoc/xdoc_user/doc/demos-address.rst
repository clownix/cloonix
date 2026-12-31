======================
Addresses, names, time
======================

.. container:: inshort l2

   **Level 2, use.** DHCP across a relay, an IPv6 address that nobody gave, DNS, its cache, its copies, a
   clock. **Read before:** :doc:`demos`, :doc:`wired`.

address/dhcp.py
===============

.. image:: /svg/demo_dhcp.svg
   :align: center
   :width: 100%

Two clients on two lans, a relay on each, one server, image *dhcp_trixie*. A relay writes its own address in the request, **giaddr**, and the server chooses the pool by it. The demo
shows one exchange as each lan saw it::

    t+ms  seen on             from                to                  what it said
    0     clientA eth0  lanA  0.0.0.0:68          255.255.255.255:67  DISCOVER giaddr=0.0.0.0
    0.2   relay1  eth1  lanC  10.1.0.1:67         10.0.0.3:67         DISCOVER giaddr=10.1.0.1
    0.7   kea     eth0  lanC  10.0.0.3:67         10.1.0.1:67         OFFER    yiaddr=10.1.0.100
    0.8   clientA eth0  lanA  10.1.0.1:67         10.1.0.100:68       OFFER    yiaddr=10.1.0.100

To break it, *ip route del 10.1.0.0/24* on *kea*: its log says that the offer is sent, and nothing arrives::

    cloonix cli nemo demo address/dhcp.py
    cloonix cli nemo sniff relay1 eth1 --dump "udp port 67 or udp port 68"

**History.** BOOTP, by Bill Croft and John Gilmore in 1985, let a diskless machine ask the network
who it was. Ralph Droms made DHCP of it in 1993, with leases and a pool. Kea is the server of the
Internet Systems Consortium, dnsmasq the work of Simon Kelley for home routers.

Today: every home router, campus and cloud gives addresses with it; the relay shown here lets one
server serve hundreds of lans.


address/ipv6.py
===============

.. image:: /svg/demo_ipv6.svg
   :align: center
   :width: 100%

A router *r1* between two hosts, image *frr_trixie*. *r1* announces a prefix on each lan, and each host makes its address from it and from its mac. Nobody gave them one, and *h1* pings
*h2*. All of it is icmp6::

    cloonix cli nemo demo address/ipv6.py
    cloonix cli nemo sniff r1 eth0 --dump icmp6
    cloonix cli nemo ssh r1 "vtysh -c 'show interface eth0'"
    cloonix cli nemo ssh h1 "ip -6 neigh show dev eth0"

**History.** Steve Deering and Robert Hinden wrote IPv6 in 1995, the end of the 32 bit addresses in
sight: 128 bits, no broadcast, no arp. With autoconfiguration, by Susan Thomson and Thomas Narten in
1996, a host makes its own address from the prefix that the router announces.

Today: more than forty percent of the traffic that reaches Google comes over IPv6, and several
mobile networks give nothing else.


address/dns.py
==============

.. image:: /svg/demo_dns.svg
   :align: center
   :width: 100%

Two resolvers ask a server that they reach by routes of OSPF, image *dns_trixie*. The demo prints every DNS message in the order of time; the second question is answered from the cache. Cut the link of
*dns1*: the names stop, a minute later at most, the time its cache keeps them, and the cause is a route::

    cloonix cli nemo demo address/dns.py
    cloonix cli nemo cnf dns1 eth1 link=down
    cloonix cli nemo sniff dns1 eth1 --dump udp port 53

**History.** Until 1983 every host of the ARPANET fetched one file of names. Paul Mockapetris
designed the DNS that year: a tree of names, cut in zones, and resolvers that ask and remember. BIND
was written at the University of California in 1984, and again as BIND 9 in 2000.

Today: every connection starts with a DNS query, and BIND serves a large share of the zones and
several root servers.


address/unbound.py
==================

.. image:: /svg/demo_unbound.svg
   :align: center
   :width: 100%

A resolver with one small local zone: it answers a name, answers it again from its cache, and refuses a name that does not exist. Image *unbound_trixie*::

    cloonix cli nemo demo address/unbound.py
    cloonix cli nemo ssh cl "dig @10.0.0.53 www.shop.test"
    cloonix cli nemo sniff ns eth0 --dump udp port 53

**History.** NLnet Labs released Unbound in 2008, Wouter Wijngaards its main author: a resolver,
that asks for its clients, checks the signatures of DNSSEC and remembers.

Today: it is the resolver of FreeBSD and OpenBSD, of many home firewalls, and of large public
resolvers.


address/knot.py
===============

.. image:: /svg/demo_knot.svg
   :align: center
   :width: 100%

A primary server gets a zone, tells the secondary, and the secondary copies it whole: the two give the same answers. A question is udp 53, the copy tcp 53. Image *knot_trixie*::

    cloonix cli nemo demo address/knot.py
    cloonix cli nemo ssh cl "kdig @10.0.0.3 www.shop.test"
    cloonix cli nemo sniff kp eth0 --dump tcp port 53

**History.** CZ.NIC, the Czech domain registry, has made Knot DNS since around 2011. It holds zones
and answers for them, and does not ask for clients.

Today: it serves the .cz zone, several other top-level domains and some root servers. The notify and
the transfer shown here keep all the servers of a zone alike.


address/ntp.py
==============

.. image:: /svg/demo_ntp.svg
   :align: center
   :width: 100%

A client finds a time server and follows it: one small question and its answer on udp 123. The clock of a container is that of the host, so *chronyd -x* measures and does not set it.
Image *ntp_trixie*::

    cloonix cli nemo demo address/ntp.py
    cloonix cli nemo ssh ntpc "chronyc -n sources -v"
    cloonix cli nemo sniff ntps eth0 --dump udp port 123

**History.** David Mills designed NTP in the 1980s. Richard Curnow started chrony in 1997 for
machines that are not always connected and whose clock drifts; Miroslav Lichvar maintains it at Red
Hat.

Today: chrony is the time daemon of Red Hat, Fedora, SUSE and Ubuntu server.
