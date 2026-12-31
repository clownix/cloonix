=======
Recipes
=======

.. container:: inshort l2

   **Level 2, use.** The lines for situations that come back: a guest on the real network,
   the host and a guest, the internet, a session turned into a script.
   **Read before:** :doc:`interface`.

Each block can be pasted on a running net *nemo* with nothing in it: between two, *cloonix cli
nemo del all*. The first three want the bundle or a package: a toy has a network of its own, where
the cards and the bridges of the host are not.


A guest on the real network
===========================

.. image:: /svg/recipe_realnet.svg
   :align: center
   :width: 100%

The host has its address, 192.168.100.175, on a bridge *br0* that holds its cable *eno1*. A
guest is to be another machine of that network, 192.168.100.153::

    cloonix cli nemo add kvm Cloon1 ram=2000 cpu=2 eth=1 trixie.qcow2
    cloonix cli nemo add tap tap1
    cloonix cli nemo plug Cloon1 eth0 lan1
    cloonix cli nemo plug tap1 lan1
    sudo ip link set tap1 master br0
    sudo ip link set tap1 up
    cloonix cli nemo cnf Cloon1 eth0 ip=192.168.100.153/24
    cloonix cli nemo ssh Cloon1 "ping -c 3 192.168.100.238"

The line that is often forgotten is ``ip link set tap1 master br0``: without it nothing beyond
the host answers. The default route of the guest is the gateway of the real network,
*gw=192.168.100.1* on the same line, and no nat on that interface.

If the host has no *br0* yet, over a console and not over ssh, since the address moves::

    sudo ip link add br0 type bridge
    sudo ip link set eno1 master br0
    sudo ip addr flush dev eno1
    sudo ip addr add 192.168.100.175/24 dev br0
    sudo ip link set br0 up

Does it work? *tap1* is a port of *br0*, and the lan learns the macs of the real network behind
it::

    bridge link
    cloonix cli nemo dump lans lan1

A ping that answers only after thirty seconds is a *br0* that runs a spanning tree: with one way
only from the guest to the cable there is no loop, ``sudo ip link set br0 type bridge stp_state
0``.


The host and a guest, nothing else
==================================

.. image:: /svg/recipe_hostguest.svg
   :align: center
   :width: 100%

The same tap, with an address and no bridge. Nothing outside the machine sees 10.0.0.0/24::

    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add tap tap1
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo plug tap1 lan1
    sudo ip addr add 10.0.0.1/24 dev tap1
    sudo ip link set tap1 up
    cloonix cli nemo cnf cnt1 eth0 ip=10.0.0.2/24
    ping -c 3 10.0.0.2


A real interface given to the guests
====================================

A spare cable of the host, *enp6s0*: the guests of *lanx* are on whatever is at its other end,
and the host no longer sees it until *cloonix cli nemo del enp6s0_0*::

    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add phy enp6s0
    cloonix cli nemo plug enp6s0_0 lanx
    cloonix cli nemo plug cnt1 eth0 lanx

To share it with the host instead, for one guest: *add phy enp6s0 --macvlan*, then *plug enp6s0_1 lanx*. The limits
of both: section *phy* of :doc:`items`.


The internet for a guest
========================

A **nat** on its lan, that gives it an address, a route and the name servers::

    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add nat nat1
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo plug nat1 lan1
    cloonix cli nemo cnf cnt1 eth0 ip=dhcp
    cloonix cli nemo ssh cnt1 "ping -c 3 debian.org"

A second machine of *lan1* gets another address, by the same line. A guest that has a dhcp client may ask with it.
When this computer goes to another network, the names go on being found: the nat asks its new name server in the place
of the one the machine was given.


A server of Docker Hub, seen from this machine
==============================================

The nat brings a port back in, and the image starts its program by itself::

    cloonix cli nemo add cnt web eth=1 docker:nginx
    cloonix cli nemo add nat nat1 publish=8080:80
    cloonix cli nemo plug web eth0 lan1
    cloonix cli nemo plug nat1 lan1
    cloonix cli nemo cnf web eth0 ip=dhcp
    curl http://127.0.0.1:8080/

Any image goes the same way: :doc:`rootfs`.


From a session to a script
==========================

*dump commands* writes the lines that rebuild the net, captures, settings and places included;
*Commands*, in the Demo panel of the canvas, does the same, and *History*, in its header, saves what was done with the mouse::

    cloonix cli nemo dump commands > mytopo.sh
    cloonix cli nemo del all
    sh mytopo.sh

A long script goes faster in one client, which takes the lines of cloonix alone, no word of the shell::

    cloonix - < mytopo.sh

The addresses are not in it: *dump commands --ip* adds them, *dump lab* keeps the files of the
machines too (:doc:`labfile`).
