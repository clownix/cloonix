=========================
Getting and running a toy
=========================

.. container:: inshort l1

   **Level 1, discover.** The twelve toys of one subject, the lines that start
   one, the kernel modules that some demos need. **Read before:** nothing.

A toy of one subject is the `cloonix toy <../../build-user/doc/cloonix-toy.html>`_
with one open source project inside, or the demos of one radio of cloonix.
Nothing else is to download. Twelve of them::

    cloonix-frr-toy.tar.xz           frr: routing/frrspider.py, frrspider_bgp.py, frrmix.py
                                     and 27 examples of the FRR User Guide in frr_demo/
    cloonix-bird-toy.tar.xz          BIRD: routing/bird.py and 13 examples of the BIRD
                                     User's Guide in bird_demo/
    cloonix-suricata-toy.tar.xz      Suricata: security/suricata.py and 7 examples of the
                                     Suricata User Guide in suricata_demo/
    cloonix-bind-toy.tar.xz          BIND 9: address/dns.py and 12 examples of the BIND 9
                                     Administrator Reference Manual in bind_demo/
    cloonix-asterisk-toy.tar.xz      Asterisk: services/asterisk.py and 14 demos of the
                                     Asterisk documentation, SIPp and Kamailio, in
                                     asterisk_demo/
    cloonix-strongswan-toy.tar.xz    strongSwan: security/ipsec.py and 15 examples of the
                                     strongSwan documentation in strongswan_demo/
    cloonix-ovs-toy.tar.xz           Open vSwitch and os-ken: 2 tutorials of the Open
                                     vSwitch documentation and 7 chapters of the Ryu
                                     book in ovs_demo/
    cloonix-transport-toy.tar.xz     Beyond TCP: 11 demos of QUIC and HTTP/3 with
                                     HAProxy, curl and aioquic, Multipath TCP, SCTP,
                                     CUBIC and BBR in transport_demo/
    cloonix-housekeeping-toy.tar.xz  LAN housekeeping: 6 demos of LLDP with lldpd,
                                     PTP with linuxptp, mDNS and DNS-SD with Avahi
                                     in housekeeping_demo/
    cloonix-sat-toy.tar.xz           Satellites: cloonix/sat.py, a2b.py and
                                     satellite/broadcast.py, rain.py, regions.py,
                                     internet.py, sensors.py, nginx and mosquitto
                                     behind a geostationary hop
    cloonix-lte-toy.tar.xz           LTE: cloonix/lte.py and cellular/radio.py,
                                     sectors.py, handover.py, idle.py, bearer.py,
                                     dualstack.py, phone.py, drone.py, the radio, the
                                     handover, the paging, a call, IPv6, a drone
                                     above the roofs
    cloonix-wifi-toy.tar.xz          Wifi: cloonix/cntwifi.py and wifi/cnt_wpa2.py,
                                     cnt_open.py, cnt_walk.py, cnt_wpa3.py,
                                     cnt_bridge.py, cnt_roaming.py, cnt_mesh.py,
                                     cnt_v2x.py, cnt_denm.py, cnt_drone.py, access
                                     points, a map, cars in 802.11p and a drone


Start one
=========

What the toy uses of the host, on debian and ubuntu, before its first start; the other distributions: `What a toy uses
<../../build-user/doc/system.html#what-a-toy-uses>`_::

    sudo apt install python3 wget xz-utils uidmap

On Ubuntu 24.04 and later, this line too, until the next boot; for good: `Unprivileged user namespaces
<../../build-user/doc/system.html#unprivileged-user-namespaces>`_::

    sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0

The first demo of the toys *ovs*, *wifi* and *housekeeping* needs a module of the kernel, in the table below. Then, with
no root, here for *frr*::

    wget https://clownix.net/downloads/cloonix-frr-toy.tar.xz
    tar xf cloonix-frr-toy.tar.xz
    cd cloonix-frr-toy
    ./bin/cloonix try

*try* starts the net, plays the first demo of the subject, says what to type for the others and opens the canvas in the
browser, which warns once about the certificate, *Advanced*, then *Proceed* or *Accept the Risk and Continue*::

    https://127.0.0.1:4444      user  nemo      password  nemoclown

When another cloonix of this machine runs *nemo*, the toy is the next net that nobody runs, *mito* at
https://127.0.0.1:4454, user *mito*, password *mitoclown*: *try* says it, and *mito* takes the place of *nemo* in the
lines below. Two toys that are both *nemo* run one at a time.

The password is public, and the port open on every address of your computer: on
a network shared with others, `change it <../../build-user/doc/configure.html#change-a-password>`_ before the start.

The *Demo* button, then *Play*, has the demos of the toy, and *all.py*, which plays them all
in a row and stops at the first problem. A demo erases the network of the one before. It ends on *[DONE ok=1 ko=0]* and
leaves its own running; the panel *Comments* says what it showed and what to type next. To end::

    ./bin/cloonix stop

Each demo is also a command, typed on the host in the directory of the toy: the list, one of them, then its
machines::

    export PATH=${PWD}/bin:${PATH}
    cloonix cli nemo demo
    cloonix cli nemo demo frr_demo/ospf_sample.py
    cloonix cli nemo dump topo

A message has its fix in `When something goes wrong <../../build-user/doc/troubleshooting.html>`_. To erase the toy:
`Removing the toy <../../build-user/doc/cloonix-toy.html#removing-the-toy>`_.


The kernel modules of the host
==============================

.. image:: /svg/toy_modules.svg
   :align: center
   :width: 100%

A container cannot load a module. Before some demos, load it on the host, once per
boot; *all.py* names the missing ones before its first demo::

    toy           module of the host                        the demos
    frr           vrf mpls_router mpls_iptunnel             several
                  vxlan bridge ip_gre macvlan
    bird          vrf mpls_router mpls_iptunnel             the L3VPN
    strongswan    xfrm_interface                            route_based.py
                  ipcomp xfrm4_tunnel deflate               ipcomp.py
    ovs           openvswitch                               all
                  bonding                                   link_aggregation.py
                  sch_htb                                   qos.py
    transport     sctp                                      sctp_multihoming.py, sctp_streams.py
                  tcp_bbr                                   cc_loss.py, cc_bufferbloat.py
    housekeeping  bridge                                    lldp_map.py
    wifi          mac80211_hwsim radios=0                   all
                  bridge                                    cnt_bridge.py, cnt_roaming.py
    lte           mac80211_hwsim radios=0                   phone.py

One module a line::

    sudo modprobe vrf
    sudo modprobe mac80211_hwsim radios=0

Multipath TCP is in every kernel from 5.6. When *modprobe* does not find *mac80211_hwsim*, the *wifi* toy has no radio on
this host: `Wifi emulation <../../build-user/doc/system.html#wifi-emulation>`_ says on which distributions.


What it is made of
==================

The containers run on the root of the toy itself, the image *self_rootfs*, which
holds the project. The line *Image:* in the page of a demo names the one that was merged there: nothing is to fetch.
There are containers only: *add kvm* is refused, and */dev/kvm* is not needed.

Another container image goes in the directory of the images that *./setup.sh* says: */var/lib/cloonix/bulk* of the
host when it is there, else *~/cloonix_bulk*. *./bin/cloonix get* puts it there.

*address/dns.py*, *services/asterisk.py*, *satellite/internet.py*, *satellite/sensors.py*, *lldp_map.py* and
*lldp_moved.py* start daemons that leave root, so your account needs a range of ids: `Daemons that drop their privileges
<../../build-user/doc/cloonix-toy.html#daemons-that-drop-their-privileges>`_.
