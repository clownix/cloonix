==================
User documentation
==================

:Version: |version|
:Date: |today|

Cloonix is a laboratory of networks on one linux computer: virtual machines and
containers joined by cables, wifi, Bluetooth, satellites, LTE and 5G, every frame
visible.

To start now: :doc:`doc/cloonix-toy`, then :doc:`doc/first-demo`. The canvas is
*https://127.0.0.1:4444*, user *nemo*, password *nemoclown*. A message you do not
understand: :doc:`doc/troubleshooting`; a word: :doc:`doc/glossary`. New to networks:
:doc:`doc/vision`, then :doc:`doc/wired`. Each chapter opens with a box that gives
what it holds and what to read before it. To change cloonix itself: the
`developer book <../build-dev/dev.html>`_.


Start here
==========

.. raw:: html

   <div class="tiles acc-green">
   <a class="tile i-layers" href="doc/overview.html"><b>Cloonix at a glance</b><span>the items, the canvas, the command line, the two ways to install</span></a>
   <a class="tile i-box" href="doc/cloonix-toy.html"><b>Cloonix toy</b><span>no root: one directory to extract, a browser for the rest</span></a>
   <a class="tile i-server" href="doc/installation.html"><b>Installing the bundle</b><span>a package or a tarball, once, for every user of the machine</span></a>
   <a class="tile i-play" href="doc/first-demo.html"><b>The first network</b><span>two machines and a ping, played, then typed</span></a>
   <a class="tile i-warn" href="doc/troubleshooting.html"><b>When something goes wrong</b><span>each message of a first run, and its fix</span></a>
   <a class="tile i-wrench" href="doc/system.html"><b>Preparing the host</b><span>what kvm, wifi and the toy want of the machine</span></a>
   </div>

Learning networks
=================

Each chapter starts from nothing, with a figure, the cloonix lines and a demo for each
notion.

.. raw:: html

   <div class="tiles">
   <a class="tile acc-green i-globe" href="doc/vision.html"><b>What cloonix emulates</b><span>the media, what each is for, what is real and what is modelled</span></a>
   <a class="tile acc-green i-steps" href="doc/learn.html"><b>The course</b><span>the demos in packages, each using only what came before</span></a>
   <a class="tile acc-blue i-lan" href="doc/wired.html"><b>The wire</b><span>frames, addresses, routes, ports, DHCP, DNS, NAT</span></a>
   <a class="tile acc-cyan i-pin" href="doc/radio.html"><b>The radio</b><span>dBm, distance, noise, rate; the map: cars, drones, ships, aircraft</span></a>
   <a class="tile acc-green i-wifi" href="doc/wifi.html"><b>Wifi</b><span>the frames before the first ip packet</span></a>
   <a class="tile acc-amber i-sat" href="doc/satellites.html"><b>Satellites</b><span>orbits, c/n, modcods, the sharing of the way up</span></a>
   <a class="tile acc-purple i-cell" href="doc/cellular.html"><b>LTE</b><span>the radio of a cell, the core, the handover, the paging</span></a>
   <a class="tile acc-purple i-cell" href="doc/fiveg.html"><b>5G</b><span>slots, beams, millimetre waves, slices, the SUCI</span></a>
   <a class="tile acc-blue i-warn" href="doc/exercises.html"><b>Exercises: find the fault</b><span>networks to repair; for a teacher, to make, give and check</span></a>
   <a class="tile acc-red i-play" href="doc/media.html"><b>Video and calls</b><span>HLS, DASH, RTP, STUN, TURN, ICE, WebRTC</span></a>
   <a class="tile acc-grey i-book" href="doc/glossary.html"><b>The words</b><span>every word in a line or two</span></a>
   </div>

Using cloonix
=============

.. raw:: html

   <div class="tiles acc-blue">
   <a class="tile i-shell" href="doc/interface.html"><b>The command line, one page</b><span>every verb, with an example</span></a>
   <a class="tile i-cnt" href="doc/items.html"><b>The items</b><span>every option of a lan, kvm, cnt, tap, nat, c2c, phy, air</span></a>
   <a class="tile i-pointer" href="doc/webgui.html"><b>The web canvas</b><span>the menus, the panels, the Demo panel</span></a>
   <a class="tile i-capture" href="doc/capture.html"><b>Seeing the packets</b><span>webshark in the browser, sniff in the terminal, their filters</span></a>
   <a class="tile i-code" href="doc/clients.html"><b>The cloonix client</b><span>answers, exit codes, ssh, copies, the tests of a lab</span></a>
   <a class="tile i-code" href="doc/labfile.html"><b>A lab as a file</b><span>a net in lab.yml: made, changed, tested by one command</span></a>
   <a class="tile i-check" href="doc/ci.html"><b>A network tested by a CI</b><span>a lab of your repository, its tests at each push</span></a>
   <a class="tile i-check" href="doc/recipes.html"><b>Recipes</b><span>a guest on the real network, on the internet; a session made a script</span></a>
   <a class="tile i-wrench" href="doc/configure.html"><b>The configuration file</b><span>names, ports, passwords; a net reached from another machine</span></a>
   <a class="tile i-disk" href="doc/rootfs.html"><b>The guest images</b><span>change one, bring your own</span></a>
   <a class="tile i-clock" href="doc/speed.html"><b>The speed of a net</b><span>what each path carries, how to measure it</span></a>
   </div>

.. raw:: html

   <div class="tiles">
   <a class="tile acc-blue i-lan" href="doc/a2b.html"><b>a2b</b><span>a cable with delay and loss, a satellite link, a profile in time</span></a>
   <a class="tile acc-amber i-sat" href="doc/sat.html"><b>sat</b><span>every setting of a satellite system</span></a>
   <a class="tile acc-purple i-cell" href="doc/lte.html"><b>lte</b><span>every setting of a cellular network</span></a>
   <a class="tile acc-purple i-cell" href="doc/nr.html"><b>nr</b><span>every setting of a 5G network</span></a>
   <a class="tile acc-green i-phone" href="doc/bt.html"><b>bt</b><span>a Bluetooth air for virtual machines</span></a>
   </div>

Knowing more
============

.. raw:: html

   <div class="tiles acc-grey">
   <a class="tile i-shield" href="doc/safety.html"><b>Safety</b><span>what is protected, the test that shows it, what is not</span></a>
   <a class="tile i-layers" href="doc/inside.html"><b>Inside a net</b><span>its programs, the path of a shell, the ports of a lan</span></a>
   <a class="tile i-eye" href="doc/compared.html"><b>Cloonix among the network emulators</b><span>coming from GNS3, EVE-NG or containerlab</span></a>
   <a class="tile i-code" href="doc/opensource.html"><b>The open sources</b><span>what comes from other projects, and who wrote them</span></a>
   </div>

The cloonix demos
=================

Each shows one item of cloonix. How a demo is played and read: :doc:`doc/demos`.

.. include:: doc/gen/cards_cloonix.inc

The networking demos
====================

Those of the course, package by package.

.. include:: doc/gen/cards_net.inc

.. toctree::
     :hidden:
     :numbered:
     :maxdepth: 1

     doc/overview.rst
     doc/cloonix-toy.rst
     doc/installation.rst
     doc/first-demo.rst
     doc/troubleshooting.rst
     doc/system.rst
     doc/vision.rst
     doc/learn.rst
     doc/wired.rst
     doc/radio.rst
     doc/wifi.rst
     doc/satellites.rst
     doc/cellular.rst
     doc/fiveg.rst
     doc/media.rst
     doc/exercises.rst
     doc/glossary.rst
     doc/interface.rst
     doc/items.rst
     doc/webgui.rst
     doc/capture.rst
     doc/clients.rst
     doc/labfile.rst
     doc/ci.rst
     doc/recipes.rst
     doc/configure.rst
     doc/rootfs.rst
     doc/speed.rst
     doc/a2b.rst
     doc/sat.rst
     doc/lte.rst
     doc/nr.rst
     doc/bt.rst
     doc/safety.rst
     doc/inside.rst
     doc/compared.rst
     doc/opensource.rst
     doc/demos.rst
     doc/demos-switching.rst
     doc/demos-address.rst
     doc/demos-routing.rst
     doc/demos-security.rst
     doc/demos-services.rst
     doc/demos-wifi.rst
     doc/demos-satellite.rst
     doc/demos-cellular.rst
     doc/demos-5g.rst
     doc/demos-tracking.rst
