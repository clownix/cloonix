===================
Cloonix at a glance
===================

.. container:: inshort l1

   **Level 1, discover.** What stands for what: the items, the canvas, the
   command line, the two installations, the programs behind them.
   **Read before:** nothing; new to networks, :doc:`wired`. A word: :doc:`glossary`.

Cloonix is a network laboratory on one linux computer. Its machines are virtual
machines and containers, its cables and switches are bridges of the kernel. You
build a network with the mouse in a browser or with command lines, then open a
shell in any machine and a capture on any cable.


From a real network to its model
================================

.. image:: /svg/real_to_model.svg
   :align: center
   :width: 100%

A home, the routers of its provider and a server, as cloonix sees them, one
container per machine and one lan per cable. The lines below it make it, on a net
that runs, *cloonix start nemo* (:doc:`first-demo`), and is empty, *cloonix cli nemo
del all*:

.. image:: /svg/model_topology.svg
   :align: center
   :width: 100%

::

    cloonix cli nemo add cnt pc  eth=1 trixie
    cloonix cli nemo add cnt r1  eth=3 frr_trixie
    cloonix cli nemo add cnt r2  eth=2 frr_trixie
    cloonix cli nemo add cnt r3  eth=2 frr_trixie
    cloonix cli nemo add cnt srv eth=1 trixie
    cloonix cli nemo add nat nat1
    cloonix cli nemo plug pc  eth0 lan1
    cloonix cli nemo plug r1  eth0 lan1
    cloonix cli nemo plug r1  eth1 lan2
    cloonix cli nemo plug r2  eth0 lan2
    cloonix cli nemo plug r2  eth1 lan3
    cloonix cli nemo plug r3  eth0 lan3
    cloonix cli nemo plug r3  eth1 lan4
    cloonix cli nemo plug srv eth0 lan4
    cloonix cli nemo plug r1  eth2 natlan
    cloonix cli nemo plug nat1 natlan

The machines then get their addresses and their configuration, as real ones do.
The frames on *lan2* are ethernet frames, the routes of *r2* are those frr
computes, and a capture shows what the wire would show.


The items
=========

::

    kvm   a virtual machine running linux, with its own kernel
    cnt   a container, with a network stack of its own
    lan   a switch and its cables; it comes with its first cable
    air   the lan of the radios, for the wlan of the cnt and of the kvm
    nat   the way out toward the internet
    tap   an interface in the host, joined to a lan
    phy   a real interface of the host, brought into the net
    c2c   a cable to another cloonix net
    a2b   a cable with loss, delay and a rate
    sat   a satellite system
    lte   a cellular network
    nr    a 5G network
    bt    a Bluetooth air for kvm

Each interface takes one cable, and the cable goes to a lan. A cable drawn or typed
between two machines makes its lan by itself. Every option of every item: :doc:`items`.


The canvas
==========

.. image:: /svg/canvas.svg
   :align: center
   :width: 100%

*https://127.0.0.1:4444*, user *nemo*, password *nemoclown*. A machine is a circle, large
for a kvm, small for a cnt; its interfaces are the numbered dots on its border, green when
they can be captured::

    right-click the empty canvas                      create an item
    drag from a port to the port of another           a cable
    double-click a machine                            a root shell
    double-click a port                               a capture
    right-click a kvm, Desktop                        its screen

The rest: :doc:`webgui`.


The command line
================

.. image:: /svg/cli_grammar.svg
   :width: 100%

It does everything the canvas does::

    cloonix try                   # a first network, from nothing
    cloonix learn                 # networks to repair, one after the other
    cloonix check                 # what this machine lacks, and the repair
    cloonix get <image>           # an image for the guests
    cloonix list                  # every net, up or not
    cloonix report <net>          # a text file to join when you tell of a fault
    cloonix start <net>           # start the server of a net
    cloonix stop <net>            # erase every object of the net, stop its server
    cloonix cli <net> <verb> ...  # everything done to one net

All of it on one page: :doc:`interface`.


Two ways to install
===================

==============  ==============================  ===============================
..              the bundle, or a package        the toy
==============  ==============================  ===============================
root            once, to install                never
for             every user of the machine       your account
where           */usr/libexec/cloonix*          one directory you extract
first run       *cloonix try*                   *./bin/cloonix try*
chapter         :doc:`installation`             :doc:`cloonix-toy`
==============  ==============================  ===============================

Same canvas, same commands, same demos but four. The bundle and the toy carry
their libraries: the same file runs on every linux distribution, with only the
*python3* of the host for the command line.

Twelve more toys carry one subject each, with its demos (`Toy demos <../../build-toy/toy.html>`_):
*cloonix-frr-toy.tar.xz*, *cloonix-bird-toy.tar.xz*, *cloonix-suricata-toy.tar.xz*,
*cloonix-bind-toy.tar.xz*, *cloonix-asterisk-toy.tar.xz*, *cloonix-strongswan-toy.tar.xz*,
*cloonix-ovs-toy.tar.xz*, *cloonix-transport-toy.tar.xz*, *cloonix-housekeeping-toy.tar.xz*,
*cloonix-sat-toy.tar.xz*, *cloonix-lte-toy.tar.xz*, *cloonix-wifi-toy.tar.xz*.


The programs of a net
=====================

.. image:: /svg/overview.svg
   :align: center
   :width: 100%

One net is one server and a few helpers. Several nets run on one machine, each with
its name, its password and its two tcp ports, 45211 for the command line of *nemo*,
4444 for its canvas (:doc:`configure`). Its cables live in a network namespace of their
own, so the network of the host does not change. These programs: :doc:`inside`.

Next: :doc:`cloonix-toy`, with no root, or :doc:`installation`; then :doc:`first-demo`.
