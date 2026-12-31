=========================================
Switching: vlans, spanning tree, overlays
=========================================

.. container:: inshort l2

   **Level 2, use.** Several networks on one cable, a loop of switches, a lan carried over routers, one
   switch over two hosts. **Read before:** :doc:`demos`, :doc:`wired`.

switching/vlan.py
=================

.. image:: /svg/demo_vlan.svg
   :align: center
   :width: 100%

Five containers on one lan, image *trixie*; on the host, *sudo modprobe 8021q*. Two of them talk in the vlan 10, two in the vlan 20, and *rtr* is in both. A tag
stands where a filter looks for the protocol, so on such a cable *icmp* matches nothing; the word *vlan* steps over
the tag, and what comes after it is read inside::

    cloonix cli nemo demo switching/vlan.py
    cloonix cli nemo ssh a10 "ip link add link eth0 name eth0.30 type vlan id 30"
    cloonix cli nemo sniff a10 eth0 --dump icmp                   # nothing
    cloonix cli nemo sniff a10 eth0 --dump vlan 10 and icmp       # the pings

**History.** IEEE 802.1Q, of 1998, puts four bytes inside the Ethernet header, the number of a
network among 4094: one wire carries many networks. Ben Greear wrote the first linux version in
1999.

Today: every switch of a company sorts its ports in vlans, and the same tag separates voice from
data on a desk and the wifi networks of one access point.


switching/stp.py
================

.. image:: /svg/demo_stp.svg
   :align: center
   :width: 100%

Two bridges in two containers, two lans between them: a loop. Image *trixie*; on the host, *sudo modprobe bridge*. For three seconds nothing protects it, and the demo
counts the storm. Then the spanning tree blocks one port. The cable in use is cut, and the time until the other one takes over is
counted::

    cloonix cli nemo demo switching/stp.py
    cloonix cli nemo ssh br1 "bridge link"
    cloonix cli nemo sniff br1 eth0 --dump

**History.** Radia Perlman wrote the spanning tree at Digital Equipment Corporation in 1985, with a
poem that states the algorithm. The bridges elect a root, keep their cheapest path to it and block
the rest: a loop of wires becomes a tree. IEEE 802.1D took it in 1990. The bridge of linux, by
Lennert Buytenhek, runs it here.

Today: every managed switch has it on; a second cable between two office switches is the loop it
removes.


switching/vxlan.py
==================

.. image:: /svg/demo_vxlan.svg
   :align: center
   :width: 100%

Two sites share the network 10.0.0.0/24, and the routers between them do not know it. At each site a VTEP puts the frames in udp 4789 and sends
them to the other. The hosts believe that they are on one wire. Image *frr_trixie*; on the host, *sudo modprobe -a vxlan bridge*::

    cloonix cli nemo demo switching/vxlan.py
    cloonix cli nemo sniff vtep1 eth1 --dump udp port 4789
    cloonix cli nemo ssh vtep1 "bridge fdb show dev vxlan100"

**History.** VXLAN was written by VMware, Cisco, Arista and others, and published as RFC 7348 in
2014. Data centres had more tenants than the 4094 vlans, and a virtual machine that moved needed its
lan to follow it across routers. VXLAN counts sixteen million networks, and wraps their frames in
UDP.

Today: it is the overlay of nearly every large data centre and of the public clouds, most often with
BGP EVPN to tell where each address is.


switching/ovn.py
================

.. image:: /svg/demo_ovn.svg
   :align: center
   :width: 100%

One logical switch, its two ports on two hosts, joined by a Geneve tunnel. Cut the cable of one host, and the network above goes with it. Image
*ovn_trixie*; on the host, *sudo modprobe openvswitch*::

    cloonix cli nemo demo switching/ovn.py
    cloonix cli nemo ssh ovnc "ovn-nbctl show"
    cloonix cli nemo sniff hv1 eth0 --dump udp port 6081

**History.** OVN, the Open Virtual Network, was started around 2015 by the team of Open vSwitch, Ben
Pfaff, Justin Pettit and others. A network is described once in a database, and a controller on each
host makes it real.

Today: it is the network under much of OpenStack and Kubernetes.
