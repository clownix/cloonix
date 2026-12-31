=======
Routing
=======

.. container:: inshort l2

   **Level 2, use.** OSPF and BGP on sixty routers, both together, a second program, IS-IS, Babel, a mesh
   below IP. **Read before:** :doc:`demos`; the notions, :doc:`wired`.

routing/frrspider.py and frrspider_bgp.py
=========================================

.. image:: /svg/demo_frrspider.svg
   :align: center
   :width: 100%

Sixty routers in a web, image *frr_trixie*, set up at the same time. In less than a minute every neighbour is *Full* and each router knows every route. The second demo is the
same web with BGP: each router is an autonomous system, 140 sessions::

    cloonix cli nemo demo routing/frrspider.py
    cloonix cli nemo ssh tod1 vtysh -c "show ip ospf neighbor"

    cloonix cli nemo demo routing/frrspider_bgp.py
    cloonix cli nemo ssh tod1 vtysh -c "show bgp summary"

**History.** John Moy designed OSPF for the IETF in 1989 to replace RIP: each router tells what it
sees, all hold the same map, and each runs on it the shortest path algorithm of Dijkstra, of 1956.
FRRouting comes from GNU Zebra, begun by Kunihiro Ishiguro in 1996.

Today: OSPF is the interior protocol of most companies; FRR runs in the switches of data centres and
in many Kubernetes clusters.

**History.** Kirk Lougheed of Cisco and Yakov Rekhter of IBM sketched BGP in January 1989, on
napkins by legend; BGP-4, of 1994, still runs the internet. Each network is an autonomous system,
and tells its neighbours what it can reach and through whom.

Today: BGP carries more than a million IPv4 prefixes between some seventy-eight thousand autonomous
systems, and runs between the racks of data centres.


routing/frrmix.py
=================

.. image:: /svg/demo_frrmix.svg
   :align: center
   :width: 100%

Four autonomous systems in a ring, four routers in each, image *frr_trixie*: OSPF inside, BGP between. Give BGP a minute; then *i41*, a router with no BGP, pings a loopback of
another system::

    cloonix cli nemo demo routing/frrmix.py
    cloonix cli nemo ssh i41 ping -c 3 10.1.0.1
    cloonix cli nemo sniff b12 eth2 --dump tcp port 179

Five settings carry it: the loopbacks known by OSPF, BGP between them inside each system, *next-hop-self* on the borders, a default route given to OSPF, and
*ip route 10.n.0.0/16 blackhole*, which makes the network announced exist. Take one out: every session is up, and nothing passes.

**History.** Two protocols have shared the work since the early 1990s: OSPF, where every router
holds the map of its own network, and BGP, where a network tells the next what it can reach and
nothing more.

Today: this pair is the usual shape of a real network, one inside each site, the other between the
sites and toward the providers.


routing/bird.py
===============

.. image:: /svg/demo_bird.svg
   :align: center
   :width: 100%

Three BIRD routers in a line speak OSPF, the protocol that FRR speaks above, and *hA* reaches *hB*. Cut the link in the middle, and the far side goes away. Image
*bird_trixie*::

    cloonix cli nemo demo routing/bird.py
    cloonix cli nemo ssh r2 "birdc show route"
    cloonix cli nemo sniff r1 eth1 --dump ip proto 89

**History.** BIRD began in 1998 as a student project at Charles University in Prague, by Martin
Mares, Pavel Machek and Ondrej Filip; CZ.NIC, the Czech domain registry, has maintained it since
2009. It has a configuration language of its own.

Today: it is the route server of most large internet exchanges, DE-CIX, AMS-IX and LINX among them,
with hundreds of BGP sessions in one program.


routing/isis.py
===============

.. image:: /svg/demo_isis.svg
   :align: center
   :width: 100%

Three routers in a triangle, image *frr_trixie*. The direct side is cut and the traffic goes by *r2*; it is mended and taken again. The frames of IS-IS have no IP header:
the filter reaches them by what they are not::

    cloonix cli nemo demo routing/isis.py
    cloonix cli nemo ssh r1 "vtysh -c 'show isis neighbor'"
    cloonix cli nemo ssh r2 "vtysh -c 'show isis database'"
    cloonix cli nemo sniff r1 eth2 --dump "not ip and not ip6 and not arp"

**History.** IS-IS was written at Digital Equipment Corporation in the 1980s for DECnet, largely by
Radia Perlman and Dave Oran. Ross Callon taught it to carry IP routes in 1990, RFC 1195. It runs
beside IP and not over it, so IPv6 took a new field and no new protocol.

Today: it is the interior protocol of most large carriers, where OSPF is that of companies.


routing/babel.py
================

.. image:: /svg/demo_babel.svg
   :align: center
   :width: 100%

Two ways between two routers. Babel takes one; it is cut, and Babel takes the other. Image *babel_trixie*::

    cloonix cli nemo demo routing/babel.py
    cloonix cli nemo ssh r1 "ip route"
    cloonix cli nemo sniff r4 eth0 --dump udp port 6696

**History.** Juliusz Chroboczek designed Babel around 2007; it is RFC 8966 now. Each router keeps
distances, as with the old RIP, but never makes a loop, on links that come, go and vary, those of
radio meshes above all.

Today: it routes community networks, and is the protocol the IETF chose for the home; it ships in
BIRD and FRR.


routing/batman.py
=================

.. image:: /svg/demo_batman.svg
   :align: center
   :width: 100%

Four nodes in a chain, none cabled to more than two others, and each reaches all by one interface, *bat0*. Take out the middle, and the chain splits. The mesh speaks below IP,
ethertype 0x4305. Image *batman_trixie*; on the host, *sudo modprobe batman-adv*::

    cloonix cli nemo demo routing/batman.py
    cloonix cli nemo ssh n1 "batctl o"
    cloonix cli nemo sniff n2 eth0 --dump

**History.** B.A.T.M.A.N. came out of the Freifunk community wireless networks of Germany around
2006. Its form batman-adv moved into the linux kernel and down to layer 2: the mesh carries ethernet
frames, so all that is above runs unchanged.

Today: it carries the Freifunk meshes, tens of thousands of nodes, and has been in the kernel since
2.6.38.
