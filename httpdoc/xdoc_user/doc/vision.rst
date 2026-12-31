======================
What cloonix emulates
======================

.. container:: inshort l1

   **Level 1, discover.** The media that carry digital communication, what each
   radio is for, what is real in cloonix and what is modelled.
   **Read before:** nothing.

Between two computers, data travels over a **medium**: a cable, the radio of a
room, a satellite, the cell of a mobile operator. Cloonix builds networks on these
media in one linux computer, and shows every frame.

.. image:: /svg/four_media.svg
   :align: center
   :width: 100%


The media and their items
=========================

**The cable** (:doc:`wired`). A switch and its cables are a **lan**; a cable with
loss, delay and a rate is an **a2b**; a cable to another cloonix is a **c2c**.

**Wifi** (:doc:`wifi`). Real wifi cards of linux, *mac80211_hwsim*, each a **wlan**
of a container or of a virtual machine, joined by an **air**.

**Bluetooth** (:doc:`bt`). A **bt** joins the BlueZ of virtual machines.

**The satellite** (:doc:`satellites`). A **sat** has up to four gateways and
twenty-eight terminals, with the frames of DVB-S2 and DVB-RCS2.

**The cell of an operator** (:doc:`cellular`, :doc:`fiveg`). An **lte** has up to
eight cells, a core, twenty-eight phones; the blocks of its radio are decided every
millisecond. An **nr** is its 5G.


What each radio is for
======================

.. image:: /svg/media_reach.svg
   :align: center
   :width: 100%

.. code-block:: none

                  wifi                    LTE                     the satellite

    its use       the lan of a place in   a subscriber reached    where no ground network
                  the air: laptops,       wherever he goes:       goes, and one stream to a
                  phones, televisions     phones, 4G boxes,       continent: ships, planes,
                                          meters, cars            villages, television

    its reach     tens of metres          a cell: some hundred    a beam: hundreds of km
                                          metres to tens of km

    who runs it   whoever owns the        an operator, in bands   an operator, in bands
                  place, in bands free    licensed to it          licensed to it
                  to all

    who joins     open, a key or an       a SIM of the operator   a terminal logged on at
                  account                                         the gateway

    on the move   from access point to    from cell to cell, at   ships and planes, an
                  access point of one     the speed of a train,   antenna that follows the
                  network                 its address kept        satellite

    the air       each radio listens,     the cell gives each     the gateway gives each
                  then sends              phone its blocks,       terminal its slots
                                          every ms

    a ping        a few ms                some tens of ms         600 ms by a geostationary
                                                                  satellite, tens of ms by
                                                                  a low orbit one

5G has the uses of LTE. Bluetooth stays within the few metres around a person: a headset, a watch, a
sensor.


One IP over every medium
========================

.. image:: /svg/media_stack.svg
   :align: center
   :width: 100%

Each medium has frames of its own. Above them there is one protocol, IP, and
above IP the same programs everywhere. A router takes a packet out of the frame
of one medium and puts it in the frame of the next; the packet keeps its two
addresses from the first hop to the last.

The course follows that shape: IP networks on cables first, then the same IP on
wifi, on a satellite, on LTE and on 5G (:doc:`learn`).


What is real, and what is modelled
==================================

.. image:: /svg/real_emulated.svg
   :align: center
   :width: 100%

**Real**: the kernels, the network stacks, the daemons. When OSPF reconverges
after a cable is cut, that is OSPF reconverging. A configuration works or fails
for the reason it works or fails on real machines.

**Modelled**: the medium.

* a cable, *a2b*: loss, delay, rate; not the physics of the copper;
* wifi: the association, the keys and the frames are real; the signal of a frame
  comes from the distance on the map of the net, or is always good off the map;
* satellite, LTE, 5G: the frames are built byte for byte, and each is received or
  lost by its signal to noise ratio; the radio wave itself is not computed. Between
  the pieces of a cellular core, the messages have an encoding of their own.

**Outside cloonix**: forwarding at line rate, the behaviour of a switching chip,
optics.


Where to go next
================

* New to networks: :doc:`wired`, then :doc:`overview`.
* Networks known: :doc:`overview`, then :doc:`cloonix-toy` or
  :doc:`installation`, then :doc:`first-demo`.
* A word you do not know: :doc:`glossary`.
