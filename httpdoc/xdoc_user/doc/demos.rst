====================
The demos of cloonix
====================

.. container:: inshort l2

   **Level 2, use.** How a demo is played and read, then those of the *cloonix* area, one per
   item. The demos of the protocols are in the next chapters. **Read before:**
   :doc:`first-demo`.


Play a demo
===========

On the canvas, *Demo*, then *Play* (:doc:`webgui`). In a terminal::

    cloonix cli nemo demo                          # the list
    cloonix cli nemo demo routing                  # those of one area
    cloonix cli nemo demo routing/frrmix.py        # play one, frrmix is enough

* A demo erases the net first, then builds its own. It leaves it running: try things, then *del all*.
* It ends on *[DONE ok=1 ko=0]*, or on the reason and *[DONE ok=0 ko=1]*.
* It fetches the image that it lacks, once. A missing kernel module stops it with the line that loads it.
* A demo whose image ends in *.qcow2* has virtual machines: your account needs */dev/kvm* and two other devices,
  :doc:`system`.
* Most end within a minute, the longest, *cellular/drone.py*, in five; the pace of the canvas, with its voice, is slower.
* The explanations are on the canvas, in *Comments*; to have them in the terminal, *CLOONIX_DEMO_STORY=1* before
  the line.
* *cloonix/nginx.py* and *cloonix/nat.py* give the address of a page to open in a browser and wait for Enter, typed in
  the terminal, or in the log of the Demo panel.

They are python files, one per demo, in */usr/share/cloonix/demos/<area>*, in a toy
*rootfs/cloonix/cloonfs/share/cloonix/demos/<area>*. The text at the top of each gives its
network, its image and what to look at; every command is written whole in it, to be copied.

The areas::

    cloonix       a2b bt bt_gatt c2c cable cnt cntkvmwifi cntwifi kvm kvmwifi
                  limit lte mount nat nginx nr phy realnet sat snf systemd tap
    switching     ovn stp vlan vxlan
    routing       babel batman bird frrmix frrspider frrspider_bgp isis
    address       dhcp dns ipv6 knot ntp unbound
    security      arp ebpf ipsec nftables openvpn radius suricata tinc tls wg
    services      asterisk dash hls live mqtt proxy smtp squid webrtc
    availability  cluster vrrp
    watching      perf
    wifi          cnt_bridge cnt_denm cnt_drone cnt_mesh cnt_open cnt_roaming
                  cnt_v2x cnt_walk cnt_wpa2 cnt_wpa3 kvm_bridge kvm_denm kvm_drone
                  kvm_mesh kvm_open kvm_roaming kvm_v2x kvm_walk kvm_wpa2 kvm_wpa3
                  cntkvm_enterprise cntkvm_home cntkvm_monitor cntkvm_roaming
    satellite     broadcast internet leo priorities rain regions scpc sensors
    cellular      backhaul bearer drone dualstack handover idle phone radio
                  sectors
    5g            beams inactive mmwave nsa numerology registration slicing tdd xn
    tracking      adsb ais

The Demo picker of the canvas shows them by package, in the order of the course: :doc:`learn`.

The times of two captures are not to be compared below a few milliseconds: each interface has a capture of its own.


all.py
======

Every demo of the list, in its order, for a reader who only watches. It first checks the kernel modules and the nets
that they need. With no pause between them; *CLOONIX_DEMO_FAST=0* gives the pace of a reader. It stops at the first demo
that cannot run or fails, and leaves its network for a look::

    cloonix cli nemo demo all.py


cloonix/cnt.py and cloonix/kvm.py
=================================

Two containers on a lan and a ping, then the same with two virtual machines: :doc:`first-demo`. Images *trixie* and
*trixie.qcow2*::

    cloonix cli nemo demo cloonix/cnt.py
    cloonix cli nemo demo cloonix/kvm.py


cloonix/a2b.py
==============

.. image:: /svg/demo_a2b.svg
   :align: center
   :width: 100%

Two containers and an a2b, image *proxy_trixie*. A delay is timed on the two wires, one way then the other; a loss is
seen by the sequence numbers that never arrive; a flow of 130 kB/s meets a cap of 100::

    cloonix cli nemo demo cloonix/a2b.py
    cloonix cli nemo cnf cable A2B delay=100
    cloonix cli nemo cnf cable A2B loss=100
    cloonix cli nemo cnf cable A2B rate=100
    cloonix cli nemo cnf cable A2B silentms=200
    cloonix cli nemo sniff hostB eth0 --dump icmp


cloonix/sat.py
==============

.. image:: /svg/demo_sat.svg
   :align: center
   :width: 100%

A base behind a gateway, two vehicles behind two terminals, image *trixie*. A ping of a vehicle to the base takes half
a second. From one vehicle to the other it takes one second in a star, through the base, half a second in a mesh. A
fade of 8 dB makes the modcod of *veh2* fall from 32APSK-9/10 to 16APSK-4/5, and the pings go on::

    cloonix cli nemo demo cloonix/sat.py
    cloonix cli nemo cnf sat1 topology=mesh
    cloonix cli nemo cnf sat1 st2 fade_down=8
    cloonix cli nemo sniff veh2 eth0 --dump icmp


cloonix/lte.py
==============

.. image:: /svg/demo_lte.svg
   :align: center
   :width: 100%

One cell, a server on the lan of the PDN, a machine behind each of two UEs, image *trixie*. The UEs attach in a tenth
of a second and get 172.16.0.2 and 172.16.0.3; a machine takes the address of its UE and the gateway 172.16.0.1. A ping
to the server takes about 20 ms, from UE to UE about 45 ms, by the PGW. With *nat=off* and a route, the server reaches a
machine behind its UE::

    cloonix cli nemo demo cloonix/lte.py
    cloonix cli nemo cnf lte1 show events
    cloonix cli nemo cnf lte1 pdn1 nat=off
    cloonix cli nemo cnf lte1 sniff=on
    cloonix cli nemo sniff lte1 --count


cloonix/nr.py
=============

.. image:: /svg/demo_nr.svg
   :align: center
   :width: 100%

The same network in 5G, image *trixie*. The UEs register and open their PDU session in a tenth of a second. A ping to
the server takes about 13 ms, from UE to UE about 23 ms, by the UPF::

    cloonix cli nemo demo cloonix/nr.py
    cloonix cli nemo cnf nr1 show events
    cloonix cli nemo cnf nr1 dn1 nat=off
    cloonix cli nemo cnf nr1 sniff=on
    cloonix cli nemo sniff nr1 --count


cloonix/snf.py
==============

.. image:: /svg/demo_snf.svg
   :align: center
   :width: 100%

Four containers on one lan, image *wg_trixie*. One of them broadcasts five hundred datagrams a second; four captures of
the same interface, with four filters, show what a filter is for::

    cloonix cli nemo demo cloonix/snf.py

::

    filter                              packets  of the whole
    (none)                                 2022        100.0%
    not udp portrange 10000-10100            20          1.0%
    udp port 53                               4          0.2%
    icmp                                     12          0.6%


cloonix/cable.py
================

.. image:: /svg/demo_cable.svg
   :align: center
   :width: 100%

A router between two containers, image *trixie*. Its second cable is cut for 6 s during a ping, then mended. *dump
reach* shows who reaches whom::

    cloonix cli nemo demo cloonix/cable.py

::

    reach of nemo: a ping from each guest of a row to every address of each column
            cnt1    cnt2    rt
    cnt1    .       --      ok
    cnt2    --      .       --
    rt      ok      --      .

A cut of less than some 3 s loses nothing: the router keeps the packets while it asks again for the mac of *cnt2*, and
the echoes come late.


cloonix/tap.py
==============

.. image:: /svg/demo_tap.svg
   :align: center
   :width: 100%

A container meets the host through a tap, *cloontap*, with no address given and no root: each side has the ipv6
link-local address that its kernel made. Image *trixie*. In a toy, the host is the container of the toy. The demo ends by
deleting the tap; the lines after the first make it again::

    cloonix cli nemo demo cloonix/tap.py
    cloonix cli nemo add tap cloontap
    cloonix cli nemo plug cloontap lan1
    cloonix cli nemo sniff cloontap --dump icmp6


cloonix/nat.py
==============

.. image:: /svg/demo_nat.svg
   :align: center
   :width: 100%

A nat gives an address to *gw* by dhcp; *inside1* goes out through *gw*; the loopback of the host answers at 10.117.0.1.
Image *nft_trixie*::

    cloonix cli nemo demo cloonix/nat.py
    cloonix cli nemo sniff gw eth1 --dump "udp port 67 or udp port 68"


cloonix/c2c.py
==============

.. image:: /svg/demo_c2c.svg
   :align: center
   :width: 100%

Three nets, a container in each, two c2c, image *trixie*. The last ping goes from *fidocnt* to *mitocnt* with *ttl=63*:
one router on the way, and two c2c that change nothing::

    cloonix start nemo ; cloonix start fido ; cloonix start mito
    cloonix cli nemo demo cloonix/c2c.py

With other nets, the center first::

    /usr/share/cloonix/demos/cloonix/c2c.py nemo fido mito


cloonix/nginx.py
================

A web server in a container, reached from the host by a port of a nat, image *proxy_trixie*. The port changes during the
demo, which prints it; at its end the page is at http://127.0.0.1:8080, another port when 8080 is taken::

    cloonix cli nemo demo cloonix/nginx.py
    curl http://127.0.0.1:8080/
    cloonix cli nemo cnf nat1 publish=9090:80


cloonix/mount.py
================

.. image:: /svg/demo_mount.svg
   :align: center
   :width: 100%

Two containers share a directory of the host and are given variables, image *trixie*. One is deleted and made again: the
file in the directory is still there, the one written in */root* is gone. A third one, as the two of the demo, where
cloonix is installed::

    cloonix cli nemo demo cloonix/mount.py
    cloonix cli nemo add cnt cnt3 eth=1 trixie startup_env="NODE_ID=cnt3 ROLE=writer" \
            vmount="/tmp/cloonix_mount_nemo:/shared /tmp/cloonix_mount_nemo/conf:/etc/demo"


cloonix/limit.py
================

.. image:: /svg/demo_limit.svg
   :align: center
   :width: 100%

Two containers, one capped at a quarter of a core and 100 MB, image *trixie*. A busy loop measures the first, a program
that takes 300 MB is killed by the second; then the cap is lifted. Not in a toy::

    cloonix cli nemo demo cloonix/limit.py
    cloonix cli nemo cnf hog cpu=25 ram=100


cloonix/systemd.py
==================

.. image:: /svg/demo_systemd.svg
   :align: center
   :width: 100%

A container with systemd beside two plain ones: what runs in each, and how many more the inotify limit of the host
allows. Images *trixie_systemd* and *trixie*. Not in a toy::

    cloonix cli nemo demo cloonix/systemd.py


cloonix/cntwifi.py
==================

Two containers with a radio each, on the air *cntwifi*: an ad hoc network, with no access point and no key. Image
*trixie*::

    sudo modprobe mac80211_hwsim radios=0
    cloonix cli nemo demo cloonix/cntwifi.py
    cloonix cli nemo sniff cntwifi


cloonix/kvmwifi.py
==================

The same with two virtual machines, on the air *kvmwifi*. Their radios are made in their own kernels: the host needs no
module. Image *trixie.qcow2*::

    cloonix cli nemo demo cloonix/kvmwifi.py
    cloonix cli nemo sniff kvmwifi


cloonix/cntkvmwifi.py
=====================

A container and a virtual machine on one air: the radio of the second is moved to the air of the first. Images *trixie*
and *trixie.qcow2*::

    sudo modprobe mac80211_hwsim radios=0
    cloonix cli nemo demo cloonix/cntkvmwifi.py
    cloonix cli nemo plug k1 wlan0 cntwifi
    cloonix cli nemo sniff cntwifi


cloonix/bt.py
=============

Two virtual machines on the Bluetooth air *bt1*, image *bt_trixie.qcow2*. *k1* advertises, *k2* hears its name and its
strength at 5 m, and nothing at 300 m. The air: :doc:`bt`::

    cloonix cli nemo demo cloonix/bt.py
    cloonix cli nemo sniff bt1


cloonix/bt_gatt.py
==================

The same two machines and image, connected: *k2* reads a value of *k1*, *hello from k1*, writes *hello-from-k2* and reads it
back::

    cloonix cli nemo demo cloonix/bt_gatt.py
    cloonix cli nemo sniff bt1


cloonix/phy.py
==============

A real interface in a net, by macvlan in one kvm, absorbed in another, each kvm of 4 GB running a cloonix of its own. Images
*python_trixie.qcow2* and *trixie*; the cloonix of the host is copied, a toy does not do::

    cloonix cli nemo demo cloonix/phy.py

The containers behind the two interfaces ping each other across the outer lan. A machine does not reach its own macvlan
guests: that is the rule of linux.


cloonix/realnet.py
==================

The recipe *A guest on the real network* of :doc:`recipes`, played inside a kvm that has a bridge and a cable. Images
*python_trixie.qcow2*, *trixie.qcow2* and *trixie*; the cloonix of the host is copied, a toy does not do::

    cloonix cli nemo demo cloonix/realnet.py
