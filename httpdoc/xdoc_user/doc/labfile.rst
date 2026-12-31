===============
A lab as a file
===============

.. container:: inshort l2

   **Level 2, use.** A whole network in one file: made by one command, changed by editing the
   file, tested by a script or a CI (:doc:`ci`), kept in git. **Read before:** :doc:`interface`.

Two offices, two routers, a slow line between them. *lab.yml*:

.. literalinclude:: ../../../demos/labs/two_sites/lab.yml
   :language: yaml

and beside it a directory for each machine that has files of its own, as they are in its root:
*r1/etc/routes.sh*

.. literalinclude:: ../../../demos/labs/two_sites/r1/etc/routes.sh
   :language: sh

and *r2/etc/routes.sh*, the same towards 10.0.1.0/24. This lab comes with cloonix, its name is
enough::

    cloonix start nemo
    cloonix cli nemo apply two_sites          # the net made to be the file
    cloonix cli nemo test two_sites           # its tests, ok or not ok

One of yours is a file, or its directory: *apply lab.yml*, *apply mine*. *apply* writes each thing it does
as the cloonix command that does it: the lines can be cut, pasted and learnt from::

    # two_sites: two offices joined by a slow line
    cloonix cli nemo add cnt pc1 eth=1 trixie
    ...
    cloonix cli nemo cnf wan A2B delay=20
    ...
    cloonix cli nemo cnf pc1 eth0 ip=10.0.1.10/24 gw=10.0.1.1
    cloonix cli nemo scp -r r1/etc r1:/
    cloonix cli nemo ssh r1 'sh /etc/routes.sh'
    # nemo is the file


Labs to take
============

=============  ====================================================
name           what it shows
=============  ====================================================
two_sites      two offices, static routes, a slow line
spanning_tree  three switches in a loop, one port of it closed
vlan_trunk     two switches, two vlans, a trunk, a router on a stick
dhcp_dns       a box gives the machines an address, a gateway, names
ospf_ring      four routers in a ring: a cable is cut, OSPF takes
               the other way round
isis_triangle  three routers, IS-IS, which speaks with no IP
bgp_two_isps   a site with two providers: BGP prefers the first and
               falls back on the second
anycast_web    one address in two places, each client served by the
               nearest
vrrp_gateway   two routers, one gateway: the first lost, the second
               has its address and its mac
nat_two_homes  two homes with the same private addresses, a port
               opened to a machine of one
firewall_dmz   the office goes out, the outside reaches the server of the
               dmz and no more
vpn_ipsec      two sites joined by IPsec, a provider that reads nothing
qos_voice      a call and a download on a slow line, who waits
mpls_ldp       a core that forwards labels, for networks it does not
               know
evpn_fabric    a data center: two spines, three leaves, one lan carried
               across them by EVPN and VXLAN
ipv6_ra        a router announces its prefixes, the machines make
               their IPv6 addresses alone
satellite      a base and two vehicles, half a second for a ping: a star,
               a mesh, the rain
lte_phones     a cell of 4G, two phones, a server: the attach, the air
nr_phones      the same in 5G: the registration, the air
=============  ====================================================

Twelve more, *fix_*, have a fault to find: :doc:`exercises`. *vlan_trunk*, *evpn_fabric*, *vpn_ipsec* and *mpls_ldp* want
modules of the host, once per boot; a lab that lacks one says so, with the line. For all of them::

    sudo modprobe -a 8021q vxlan esp4 mpls_router mpls_iptunnel

The image a lab wants is fetched when it is not there. *--test* plays the tests of the lab, then come the lines
it proposes to type::

    cloonix cli nemo apply ospf_ring --only --test
    ...
    ok 4 - pc1  ping -c 1 -W 1 10.0.3.10                          within 30
    # 4 of 4 hold
    ...
    # how long the cut lasts, a cable of the way taken pulled out:
    cloonix cli nemo outage pc1 10.0.3.10 cut r1 eth1

They are in */usr/share/cloonix/demos/labs*, in a toy in *rootfs/cloonix/cloonfs/share/cloonix/demos/labs*, a directory each. A copy is a good beginning for one of
yours::

    cp -r /usr/share/cloonix/demos/labs/ospf_ring mine
    cloonix cli nemo apply mine


What the file holds
===================

============  =====================================================
key           what it is
============  =====================================================
nodes:        the machines; one with nothing after its colon is a
              container of the image *trixie*
links:        a lan and its ends, two or twenty. An end is a machine,
              then its address, then *gw* and its gateway; *pc1
              dhcp* takes what a nat of the link gives, or a
              machine that is a dhcp server. The eths
              take their numbers in the order of the links; to choose
              one, *r1 eth3 10.0.3.1/24*, or *pc1 wlan0* on an air
delay=20      or *loss=*, *rate=* ... at the end of a link of two: an
              a2b is made between them with these settings
              (:doc:`a2b`), the same both ways; after *A2B* or
              *B2A* for one way
items:        what is no machine, with the words of *add*:
              *internet: nat publish=8080:80*, *sky: sat gateways=1
              terminals=2*. A link names it as a machine
tests:        lines of *test* (:doc:`clients`)
try:          what to type then, said at the end of *apply*:
              *"the ways r1 knows": ssh r1 vtysh -c "show ip ospf
              route"*, the words after *cloonix cli nemo*
name: about:  its name, and what it shows: a line, or a text of several
              after *|*, shown on the canvas too
defaults:     keys of a node, for all those that do not say otherwise
addresses:    *10.0.0.0/16*: each link with no address gets a network
              of it, a machine of one link its router as gateway
cnf:          other settings, the words of *cnf*: *- office1 stp=on*
============  =====================================================

The keys of a node:

============  =====================================================
key           what it is
============  =====================================================
image:        *frr_trixie*, *docker:nginx*, *trixie.qcow2*; an image that
              bulk has not is fetched. *web: docker:nginx* alone says
              the same
kvm:          an image too, of a machine with a kernel of its own
ram: cpu:     as in *add kvm*; for a container, its caps
run:          a command or a list, once its files and its addresses are
              in it; one that ends badly stops there, and is told; a
              command that the image has not is told too
frr:          *ospfd bgpd*, the daemons of a router: the image
              *frr_trixie*, which forwards, with the
              *etc/frr/frr.conf* of its directory
env:          *{DEBUG: 1}*, for a container
add:          other words of *add*: *--persistent*, *vmount=/srv:/srv*
eth:          the number of its eths, when some are on no link
at:           its place on the canvas, *100 -50*
============  =====================================================

What several nodes share is written once, by *defaults:*, or by the anchors of yaml: *r1: &router {frr: ospfd}*, then *r2:
\*router*, or *r3: {<<: \*router, cpu: 1}* for the same and more. A common image is not that of a
node with *frr:*, unless *frr* is in its name.

A mistake is said with its line, and nothing is done before the whole file is right::

    lab.yml:11: pc2 is no node and no item of the file, pc1 meant?
    cloonix: nothing done, 1 mistake in lab.yml


The file changes, the net follows
=================================

*apply* compares the file and the net, and does the difference alone. Twice in a row, the second
does nothing. A cable moved by hand goes back to its place, a machine added to the file is added to
the net, the others go on running.

A machine whose image, number of eths, files or *run* have changed is made again, and told: what
was typed in it is lost, unless it is *--persistent*. An item that the file does not name is left,
and told::

    cloonix cli nemo apply lab.yml --dry      # the lines it would do, nothing done
    cloonix cli nemo apply lab.yml --only     # what the file does not name is deleted

*--image=alpine* takes this image in place of *trixie* for the machines whose file gives none.

What a lab gives to its machines outside its own directory is told before anything is done, *r1 is
given /etc of this machine*. For a lab made by somebody else, *--dry* first.


The file of a net that runs
===========================

A net made by hand, on the canvas or by commands, becomes a file::

    cloonix cli nemo dump lab                 # on the screen
    cloonix cli nemo dump lab mine/lab.yml    # in a file, the files of the machines beside it
    cloonix cli nemo dump lab mine.tar.gz     # the same in one file, to give away

The addresses are those the machines have. The files are those *apply* has put, as they are now, and those changed
by hand under */etc* of a container, said on the screen: the *frr.conf* after *write* in *vtysh*, a *nftables.conf*. 40
files and 256 KB a machine at most. What was typed and not written in a file is lost, the users of a machine stay there.

*apply* and *test* take the tar as they take *lab.yml*. A net copied into another::

    cloonix cli nemo dump lab - | cloonix cli mito apply -


On the canvas
=============

*Play* in the Demo panel opens a list that begins with the labs to take: a click makes the net, plays
the tests, and what the lab proposes to try is in the Comments, to click too.

**Edit lab**, in the same panel, opens the net as a text, with the files of its machines. Change a delay,
an address, add a router, then *Apply*: the net follows, the tests are played, what has not changed goes
on running. *Say it only* writes the commands and does nothing. After a mistake, *Edit lab* opens the
text again as you left it. An empty net proposes a first lab.

Drop *lab.yml*, its directory or a tar on the page: the same box opens. **Save lab** downloads the lab of the
net. A browser takes a lab of 1.4 MB at most, the command line any size.


A file of containerlab
======================

*apply* reads it too: its nodes with their *image*, *binds*, *env*, *exec* and *startup-config*, the
kinds, the groups, the links and their addresses. An image is fetched by *docker:*, with no docker.
Its other keys are told and not used. In a toy, what *binds* names must be in bulk (:doc:`cloonix-toy`).

=============  ====================================================
kind           what cloonix runs
=============  ====================================================
linux          the image
frr            the image, with its *startup-config* and its *daemons*
bridge         a lan
ovs-bridge     a lan too
nokia_srlinux  the image *srlinux*, made by *vm_create/vendors* of the
               sources
arista_ceos    the image *ceos*, of the same place
=============  ====================================================

The last two have been played with a stand-in only, never with the image of the vendor. The other
kinds are refused. *eth0*, the port of management there, is on no lan: *cloonix cli nemo ssh r1*
needs none.
