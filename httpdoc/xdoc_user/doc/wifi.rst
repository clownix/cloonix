====================================
Wifi: from the radio to the ip stack
====================================

.. container:: inshort l2

   **Level 2, use.** Wifi from zero: the shared air, the frame and its addresses, what is exchanged before the first ip
   packet, a mesh, the cars; and the filters that show it. **Read before:** :doc:`wired`, :doc:`radio`.

A cable joins two ports and nobody else hears. A radio is heard by every radio in range, and before the first ip packet a station and an access point exchange a dozen frames that no cable
has.


The air, a shared medium
========================

Every radio of a channel hears every frame of it, and two that send at once spoil both. So a radio listens before it sends, waits a random time when the channel is busy, and sends again a frame that got no *ACK*.

In cloonix an **air** takes the place of the channel: the lan of the radios. The radios of the containers start on *cntwifi*, those of the kvm on *kvmwifi*, and *plug* moves one::

    sudo modprobe mac80211_hwsim radios=0
    cloonix cli nemo add cnt sta1 eth=1 wlan=1 trixie
    cloonix cli nemo plug sta1 wlan0 air2

The first line is for the containers only, once per boot of the host. The options are in the section *air* of :doc:`items`; the distance is in :doc:`radio`.

.. image:: /svg/wifi_modes.svg
   :width: 100%

======================  ==========================================  =====================
mode                    who talks to whom                           demo
======================  ==========================================  =====================
infrastructure          stations through an access point            wifi/cnt_open.py
ad hoc (IBSS)           stations directly, no access point          cloonix/kvmwifi.py
mesh (802.11s)          every radio relays for the others           wifi/cnt_mesh.py
OCB (802.11p)           every radio heard at once, nothing joined   wifi/cnt_v2x.py
monitor                 a radio that listens and never answers      wifi/cntkvm_monitor.py
======================  ==========================================  =====================

The **SSID** is the name of the network. A **BSS** is one access point and its stations; its **BSSID** the mac of the radio of the access point. An **ESS** is several access points with one SSID: a station goes from one to the
other and keeps its address (*wifi/cnt_roaming.py*).


The frame
=========

.. image:: /svg/wifi_frame.svg
   :width: 100%

The first two bytes, *Frame Control*, give the kind: **management**, the frames that build the network; **control**, those that share the air, ACK, RTS, CTS; **data**, those that carry the ip packets. In a capture, a **radiotap** header comes first: the rate, the
channel, the signal. It was not on the air; cloonix writes it.

.. image:: /svg/wifi_addr.svg
   :width: 100%

A station sends everything to its access point, which forwards it. So the radio that receives is not always the machine that the frame is for, and a frame has three addresses, or four between two relays. Two bits, *to DS* and *from DS*, say which is which:

========  ==========  ==================  ==================  ==================
to DS     from DS     Address 1           Address 2           Address 3
========  ==========  ==================  ==================  ==================
0         0           destination         source              BSSID
1         0           BSSID (the AP)      source              destination
0         1           destination         BSSID (the AP)      source
1         1           receiver            transmitter         destination
========  ==========  ==================  ==================  ==================


Before the first ip packet
==========================

.. image:: /svg/wifi_join.svg
   :width: 100%

*wifi/cnt_wpa2.py* shows these, in this order.

1. **Beacon.** The access point sends one about ten times a second: the SSID, the rates, the security offered.
2. **Probe.** A station in a hurry asks who is there, and each access point answers.
3. **Authentication.** Two frames that check nothing, a rest of 1997. WPA3 uses them for SAE, *commit* and *confirm*: the password is proved and never sent.
4. **Association.** The station asks to join, and gets a number. On an open network it can send data from here.
5. **The 4-way handshake**, four *EAPOL-Key* frames. Both sides hold the **PMK**, made from the password and the SSID. They exchange two random numbers, and each computes from them the **PTK**, the key of this station, never sent. The access point
   gives the **GTK**, the key of the broadcasts.
6. **Data.** Only the 802.11 header is readable now. Then the ip stack starts as on a cable: DHCP, ARP, a ping.

*Deauthentication* and *disassociation* end it. With WPA3 these frames are protected, and a false one is refused.

With **WPA2-Enterprise** there is no shared password: each user has his own, checked by a RADIUS server. The access point passes the words of both and never knows the password. *wifi/cntkvm_enterprise.py* has one user refused.


A mesh, and the cars
====================

In **802.11s** the radios find each other by their *Mesh ID*, join with no access point, and relay for one another by a routing of their own, HWMP: *wifi/cnt_mesh.py*.

**OCB** is the mode of **802.11p**, the wifi of the cars: no beacon, nothing to join. The simulated card has no channel of 10 MHz, so the radios join at 20 MHz, *NOHT*; at *10MHZ* the kernel of the host warns for each neighbour::

    iw dev wlan0 set type ocb
    ip link set dev wlan0 up
    iw dev wlan0 ocb join 5890 NOHT

The radios of cloonix may use, in any country, the channels 1 to 11 and 14, 36 to 48, 149 to 165, and 171 to 185 at 5.9 GHz.


Reading the air in webshark
===========================

A double-click on the air opens it. Open it before the traffic: the capture starts with it.

==========================================  ======================================
filter                                      frames
==========================================  ======================================
wlan.fc.type_subtype != 0x0008              everything but the beacons
wlan.fc.type_subtype == 0x0004              probe requests
wlan.fc.type_subtype == 0x0005              probe responses
wlan.fc.type_subtype == 0x000b              authentication, SAE included
wlan.fc.type_subtype == 0x0000              association requests
wlan.fc.type_subtype == 0x0001              association responses
wlan.fc.type_subtype == 0x000c              deauthentication
eapol                                       the 4-way handshake, EAP
wlan.fc.type == 2                           data frames
wlan.fc.protected == 1                      encrypted frames
ip, icmp, arp                               the packets of an open air
wlan.ssid == "cloonix"                      the frames that name this SSID
wlan.addr == 02:00:00:00:00:10              the frames of one radio
==========================================  ======================================

The button *Data only* keeps the frames that carry a packet. With WPA2 or WPA3 they show as *encrypted*: their count, their length, their time, not what they hold.

Each demo *wifi/cnt_* has a twin *kvm_* with virtual machines; the *cntkvm_* mix both on one air. They are the package 10 of :doc:`learn`.


The radios of a virtual machine
===============================

The agent makes them in the kernel of the guest; the host needs no module. With *--no_qemu_ga* there is no agent, and *wlan=* is refused. Under systemd the agent tells *systemd-networkd* to leave them alone, so the addresses you give stay. When they cannot be made, the syslog of the host says why, on a
line *kvmwifi*.
