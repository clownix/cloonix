==============
The wifi demos
==============

.. container:: inshort l2

   **Level 2, use.** Ten demos with containers, *cnt_*, the same ten with virtual machines, *kvm_*, four with
   both on one air, *cntkvm_*. **Read before:** :doc:`wifi`; for those on the map, :doc:`radio`.

.. image:: /svg/wifi_matrix.svg
   :align: center
   :width: 100%

The radios of the containers need a module of the host, once per boot, *sudo modprobe mac80211_hwsim radios=0*; the bridge
of *cnt_bridge.py*, *cnt_roaming.py* and *cntkvm_roaming.py* needs *sudo modprobe bridge* too. A double-click on the air opens its webshark.

The password of the networks in WPA2 and WPA3 is *cloonixdemo*, that of the copter *ardupilot*; *iw dev wlan0 link*, in a
station, gives the name of its network.

wifi/cnt_wpa2.py
================

.. image:: /svg/demo_wifi.svg
   :align: center
   :width: 100%

An access point and two stations, image *trixie*. They join with WPA2 and ping; the 4-way handshake shows in webshark with *eapol*, and the pings only as encrypted data. A station put on another air loses the access point, and finds it when it is back::

    cloonix cli nemo demo wifi/cnt_wpa2.py
    cloonix cli nemo sniff cntwifi
    cloonix cli nemo plug sta2 wlan0 air2


wifi/cnt_open.py
================

An access point with no key: the ping is readable on the air, by anyone on the channel, as in the first networks of 1997::

    cloonix cli nemo demo wifi/cnt_open.py
    cloonix cli nemo sniff cntwifi


wifi/cnt_walk.py
================

A station goes farther and farther on the map. Its signal and the rate that linux expects fall together, then nothing passes. It rides off at 18 km/h and loses its access point; back at 5 m, it joins again::

    cloonix cli nemo demo wifi/cnt_walk.py
    cloonix cli nemo cnf sta map x=40 y=0
    cloonix cli nemo cnf cntwifi show
    cloonix cli nemo ssh sta "iw dev wlan0 link"
    cloonix cli nemo ssh sta "iw dev wlan0 station dump"
    cloonix cli nemo cnf sta map speed=18 heading=0


wifi/cnt_wpa3.py
================

The same network with WPA3: the exchange SAE, of Dan Harkins, before the four EAPOL messages. To try a password costs one exchange with the access point, so it cannot be guessed from a capture::

    cloonix cli nemo demo wifi/cnt_wpa3.py
    cloonix cli nemo sniff cntwifi


wifi/cnt_bridge.py
==================

A home box: its radio and its cable are one bridge. The ping of the station is counted on the cable of the server::

    cloonix cli nemo demo wifi/cnt_bridge.py
    cloonix cli nemo sniff srv eth0 --dump icmp


wifi/cnt_roaming.py
===================

Two access points with one name and one key, each on its air. The station is moved from one air to the other, finds the second access point, and keeps its address::

    cloonix cli nemo demo wifi/cnt_roaming.py
    cloonix cli nemo plug sta wlan0 cell2


wifi/cnt_mesh.py
================

Three radios and no access point: each joins the mesh *demomesh* and relays for the others, in 802.11s::

    cloonix cli nemo demo wifi/cnt_mesh.py
    cloonix cli nemo sniff cntwifi


wifi/cnt_v2x.py
===============

Two cars, image *v2x_trixie*, with nothing to join and no ip address. Each sends its place twice a second in a CAM; the place comes from the map, by *gpsd*:

.. code-block:: none

    act   car1                       what car2 hears
    1     parked 50 m away           every CAM, with its place
    2     drives off at 90 km/h      its speed and its heading; fewer CAMs from about 250 m, then none
    3     comes back                 its CAMs again under about 250 m

::

    cloonix cli nemo demo wifi/cnt_v2x.py
    cloonix cli nemo cnf car1 map power=30
    cloonix cli nemo ssh car2 "gpspipe -w -n 6"

In webshark: *btpb.dstport == 2001*.

**History.** The United States gave a band at 5.9 GHz to the cars in 1999, Europe in 2008. IEEE
published 802.11p in 2010: a wifi with nothing to join. ETSI built on it a message, the CAM, where
each car tells its place and its speed. The Volkswagen Golf 8, in 2019, was the first large series
to have it. Vanetza, from Ingolstadt, is the software here.

Today: cars and roadside units of Europe exchange CAMs; the United States chose the cellular form,
C-V2X, in 2020.


wifi/cnt_denm.py
================

Three cars 200 m apart, image *v2x_trixie*. The first, stopped, sends a warning every second. The third does not hear it, and gets the warning by the second, which sends it on once:

.. code-block:: none

    act   the cars                          what car3 hears
    1     car1 stopped, car2 at 200 m,      the warning of car1, 400 m away; the CAMs of car2
          car3 at 400 m                     only
    2     car2 drives away                  no warning once car2 is some 300 m from both
    3     car3 comes toward car1            the warning and the CAMs of car1 from about 250 m

::

    cloonix cli nemo demo wifi/cnt_denm.py
    cloonix cli nemo cnf car2 map x=200 y=0
    cloonix cli nemo cnf car3 map x=400 y=0
    cloonix cli nemo ssh car3 "grep DENM /tmp/its.log | tail -n 3"

In webshark: *its.messageID == 1*.

**History.** ETSI published the DENM in September 2014: a station that sees a hazard sends a warning
to an area around it, and the stations of the area send it on, so it goes farther than the radio of
the first.

Today: Volkswagen counted in October 2025 more than two million cars of Europe that have it;
breakdown services send the same warnings.


wifi/cnt_drone.py
=================

A copter of ArduPilot, its flight code real, its sensors and motors simulated, image *drone_trixie*. Its radio is the access point *ArduPilot*, key *ardupilot*; the ground station joins it and speaks MAVLink on udp 14550. The machine is on the map where the copter flies:

.. code-block:: none

    act   the copter                        the ground station
    1     checks itself, up to 15 m         sees it armed, and its height
    2     sent 400 m away, alone for 5 s,   loses it some 200 to 300 m out, finds it on its way
          comes back by itself              back
    3     lands where it took off           sees it landed

::

    cloonix cli nemo demo wifi/cnt_drone.py
    cloonix cli nemo ssh drone "tcpdump -n -A -c 4 -i lo udp port 10111"
    cloonix cli nemo cnf drone map power=20
    cloonix cli nemo cnf gcs map power=20

With the last two lines, 100 mW in place of 10, the same flight stays in reach.

**History.** Chris Anderson opened DIY Drones in 2007, and the first ArduPilot board, an Arduino
that flew a plane, came in 2009, as did MAVLink, by Lorenz Meier at ETH Zurich. In 2011 Andrew
Tridgell had the flight code run on a PC, its sensors and motors simulated.

Today: ArduPilot flies copters, planes, boats and rovers; many carry a wifi bridge, an access point
named ArduPilot at 192.168.4.1.


wifi/kvm_wpa2.py, kvm_open.py, kvm_walk.py, kvm_wpa3.py, kvm_bridge.py, kvm_roaming.py, kvm_mesh.py, kvm_v2x.py, kvm_denm.py and kvm_drone.py
=============================================================================================================================================

The ten demos above, played by virtual machines: the same acts, the same frames, on the air *kvmwifi*, and nothing to load on the host. Images *trixie.qcow2*, *v2x_trixie.qcow2* for the cars, *drone_trixie.qcow2* for the copter::

    cloonix cli nemo demo wifi/kvm_wpa2.py
    cloonix cli nemo demo wifi/kvm_drone.py
    cloonix cli nemo sniff kvmwifi


wifi/cntkvm_home.py
===================

The box of a home is a virtual machine, and the DHCP server a container on its cable. A container and a virtual machine join by the air and ask for an address: the answer comes from the cable. DHCP is in clear there, and encrypted on the air. Images *dhcp_trixie* and *trixie.qcow2*::

    cloonix cli nemo demo wifi/cntkvm_home.py
    cloonix cli nemo sniff srv eth0 --dump udp port 67 or udp port 68

**History.** A home box joins three inventions: the bridge of linux, by Lennert Buytenhek in 1999;
an access point, hostapd, by Jouni Malinen since 2002; DHCP, by Ralph Droms, here with kea.


wifi/cntkvm_enterprise.py
=========================

A login per user. *alice* and *bob* give theirs, checked by a RADIUS server on the cable, and ping each other; *mallory* gives a wrong password and is refused. The access point never sees a password. Those that the server knows:
*alicepass*, *bobpass*, *mallorypass*. Images *radius_trixie* and *trixie.qcow2*::

    cloonix cli nemo demo wifi/cntkvm_enterprise.py
    cloonix cli nemo sniff radius eth0 --dump udp port 1812

**History.** 802.1X, of 2001, puts a guard at the door of a network: it passes the words of a user
to a RADIUS server and opens or not. 802.11i made it the enterprise mode of WPA2 in 2004. PEAP, of
2002, wraps the password in TLS.


wifi/cntkvm_roaming.py
======================

A container and a virtual machine are the two access points. The station pings the server five times a second while it changes, and the demo counts the pings lost. Images *trixie* and *trixie.qcow2*::

    cloonix cli nemo demo wifi/cntkvm_roaming.py
    cloonix cli nemo plug sta wlan0 cell2
    cloonix cli nemo sniff cell2

**History.** Roaming came with the first wifi, in 1997: a station keeps its network when it changes
its access point. 802.11r made it fast for voice in 2008. Here it is done the plain way: lose one
access point, find the next with the same name and key.


wifi/cntkvm_monitor.py
======================

A third machine only listens, in monitor mode, with a tcpdump of its own: what an eavesdropper sees. On the open network it reads the ping. On WPA2 it sees who talks and how much, and no ip. Images *trixie* and *trixie.qcow2*::

    cloonix cli nemo demo wifi/cntkvm_monitor.py
    cloonix cli nemo ssh spy "tcpdump -n -i mon0 -c 20"

**History.** A radio hears every frame of its channel; monitor mode stops it from throwing away
those of others. WEP was broken in 2001 by such listening. WPA2 hides what is said, and no
encryption hides who talks, when, and how much.
