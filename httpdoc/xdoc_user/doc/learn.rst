==========
The course
==========

.. container:: inshort l1

   **Level 1, discover.** Fifteen packages of demos, each on one subject, each using only what the
   packages before it showed. **Read before:** :doc:`first-demo`; new to networks, :doc:`wired`.

The packages 0 to 9 are networks of cables. Then the same IP goes on wifi, on a satellite, on LTE and on 5G. The last
package has ships and aircraft that tell their place by radio.

.. image:: /svg/course_map.svg
   :align: center
   :width: 100%

Each package gives the demos, what to look at, a packet to catch, and a break. The section of each demo, with the
history of its protocol, is in the chapters of the demos: click its button on the `first page <../user.html>`_.


How a step goes
===============

1. **Run.** Play the demo, on the canvas (*Demo*, *Play*) or by its line in a terminal.
2. **Read.** The *Comments* panel of the canvas tells each step and what it proved.
3. **Catch.** Double-click a dot, or type the *sniff* line of the package in a second terminal; ctrl-c ends it. The network
   stays after the demo.
4. **Break.** Cut something, watch, mend it::

       cloonix cli nemo cnf dns1 eth1 link=down
       cloonix cli nemo cnf dns1 eth1 link=up

Networks to repair yourself, on the notions of the packages 0, 2, 3, 4 and 6: *cloonix learn*, :doc:`exercises`. A network to build on:
the labs of :doc:`labfile`.

A demo fetches the image that it lacks. When a kernel module is not loaded, it stops and gives the line to type. A
package can be stopped half way and played again: each demo starts from an empty net.


Package 0 -- The first network
==============================

The smallest network, as containers, then as virtual machines. Begin by *cloonix/cnt.py*: *all.py* is not one demo, it plays the
whole course in a row.

.. image:: /svg/first_net.svg
   :align: center
   :width: 100%

**Needs:** *trixie*; *trixie.qcow2* for *kvm.py*.

**The demos, in this order**::

    cloonix cli nemo demo all.py                 # every demo of this list in a row, stopping at the first problem
    cloonix cli nemo demo cloonix/cnt.py         # two containers, one lan, one ping
    cloonix cli nemo demo cloonix/kvm.py         # the same with two virtual machines

**Look at**

* On the canvas, two circles and a lan. Double-click *cnt1* and type *ip addr*: eth0 has 1.1.1.1/24.
* Then type its lines yourself, with other names and addresses: :doc:`first-demo`.

**The packet**::

    cloonix cli nemo sniff cnt1 eth0 --dump icmp
    cloonix cli nemo ssh cnt2 "ping -c 3 1.1.1.1"

**Break and repair:** *cloonix cli nemo unplug cnt2 eth0*, and the ping stops; *cloonix cli nemo plug cnt2 eth0 lan1*
brings it back.


Package 1 -- The cloonix items
==============================

The objects that the next packages use. Take those you need, come back for the others.

.. image:: /svg/demo_nat.svg
   :align: center
   :width: 100%

**Needs:** *trixie*, *proxy_trixie*, *wg_trixie*, *nft_trixie*, *trixie_systemd*; *trixie.qcow2* and *bt_trixie.qcow2* for
those with a kvm; the nets *fido* and *mito* started for *c2c.py*; *sudo modprobe mac80211_hwsim radios=0* on the host for
the wifi of containers.

**The demos, in this order**::

    cloonix cli nemo demo cloonix/a2b.py         # one wire, given loss, delay and a rate
    cloonix cli nemo demo cloonix/sat.py         # a base and two vehicles over a satellite, star then mesh
    cloonix cli nemo demo cloonix/lte.py         # a cell, two phones, a server: the attach, the pings, the capture
    cloonix cli nemo demo cloonix/nr.py          # a 5G cell, two phones, a server: registration, pings, capture
    cloonix cli nemo demo cloonix/snf.py         # four filters, four counts, one interface
    cloonix cli nemo demo cloonix/cable.py       # a cable cut under a ping and mended, dump reach before and after
    cloonix cli nemo demo cloonix/tap.py         # a container and the host on one lan, through a tap
    cloonix cli nemo demo cloonix/nat.py         # a guest reaching the internet through the host
    cloonix cli nemo demo cloonix/c2c.py         # three nets, two c2c cables, one ping across both
    cloonix cli nemo demo cloonix/nginx.py       # a port of the host published into a container
    cloonix cli nemo demo cloonix/mount.py       # a host directory inside a guest
    cloonix cli nemo demo cloonix/limit.py       # a container capped in cpu and ram
    cloonix cli nemo demo cloonix/systemd.py     # a container booting systemd
    cloonix cli nemo demo cloonix/cntwifi.py      # two containers, one radio each, a ping over the air cntwifi
    cloonix cli nemo demo cloonix/kvmwifi.py      # two kvm, one radio each, a ping over the air kvmwifi
    cloonix cli nemo demo cloonix/cntkvmwifi.py   # a container and a kvm, one radio each, a ping over the air cntwifi
    cloonix cli nemo demo cloonix/bt.py           # two kvm on a Bluetooth air, one advertising, the other scanning
    cloonix cli nemo demo cloonix/bt_gatt.py      # GATT over Bluetooth: k2 reads and writes a value of k1

**Look at**

* *a2b*: the time of the ping changes with each setting; the sliders of *Tune a2b* do the same.
* *sat*: half a second to the base, one second to the other vehicle through the base, half a second in a mesh.
* *lte*, *nr*: *cnf lte1 show events* gives the steps by which a phone enters the network.
* *cable*: the table of *dump reach* before, during and after the cut.
* *nat*: the guest gets its address by DHCP and reaches the internet.
* *nginx*: it waits for you to open its page in the browser of the host.
* *bt*: a machine heard at 5 m, and not at 300 m.

**The packet**::

    cloonix cli nemo sniff hostA eth0 --dump icmp
    cloonix cli nemo sniff gw eth1 --dump udp port 67
    cloonix cli nemo sniff Cnt1 eth0 --dump tcp port 80

**Break and repair:** in *nat*, *unplug* the nat: the guest keeps its address and loses the internet.


Package 2 -- One wire, and what rides it
========================================

Below IP: one cable that carries two networks, and a loop of switches.

.. image:: /svg/demo_vlan.svg
   :align: center
   :width: 100%

**Needs:** *trixie*; on the host *sudo modprobe 8021q* and *sudo modprobe bridge*.

**The demos, in this order**::

    cloonix cli nemo demo switching/vlan.py      # one trunk, two 802.1Q tags, two networks
    cloonix cli nemo demo switching/stp.py       # two bridges in a loop, one port blocked

**Look at**

* *vlan*: *a10* reaches the machines of tag 10 and none of tag 20, on the same cable.
* *stp*: one port of a bridge is *blocking*. Without it, a broadcast turns in the loop for ever.

**The packet**::

    cloonix cli nemo sniff a10 eth0 --dump
    cloonix cli nemo sniff br1 eth0 --dump

**Break and repair:** in *stp*, cut the link that forwards: the blocked port opens after the timers of the protocol, and the
ping comes back.


Package 3 -- Addresses, names, time
===================================

What a machine needs first: an address, a way to turn names into addresses, a clock.

.. image:: /svg/demo_dhcp.svg
   :align: center
   :width: 100%

**Needs:** *dhcp_trixie*, *frr_trixie*, *dns_trixie*, *unbound_trixie*, *knot_trixie*, *ntp_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo address/dhcp.py        # an address handed out across a relay
    cloonix cli nemo demo address/ipv6.py        # an address nobody configured: SLAAC
    cloonix cli nemo demo address/dns.py         # a name resolved once routing is up
    cloonix cli nemo demo address/unbound.py     # a caching resolver
    cloonix cli nemo demo address/knot.py        # an authoritative server and a zone transfer
    cloonix cli nemo demo address/ntp.py         # a client disciplining its clock

**Look at**

* *dhcp*: a client asks by a broadcast, which does not cross a router: the relay *relay1* carries it to the server.
* *ipv6*: no server. Each host makes its address from the prefix that *r1* announces.
* *unbound* and *knot*: the server that asks for a client, and the server that holds a zone.
* *ntp*: the offset falls between two readings.

**The packet**::

    cloonix cli nemo sniff relay1 eth0 --dump udp port 67 or udp port 68
    cloonix cli nemo sniff r1 eth0 --dump icmp6
    cloonix cli nemo sniff ns eth0 --dump udp port 53
    cloonix cli nemo sniff kp eth0 --dump tcp port 53
    cloonix cli nemo sniff ntps eth0 --dump udp port 123

**Break and repair:** in *dhcp*, cut the interface of *relay1* toward the server and ask for an address again: the question
is on eth0 of *relay1*, nothing leaves by eth1.

**To keep:** DHCP is udp 67 and 68, DNS udp 53, tcp 53 for the copy of a zone, NTP udp 123; in IPv6, icmp6 does the work of
ARP.


Package 4 -- Routing
====================

A packet for a machine that is not on the same wire. The last demo routes below IP.

.. image:: /svg/demo_frrspider.svg
   :align: center
   :width: 100%

**Needs:** *frr_trixie*, *bird_trixie*, *babel_trixie*, *batman_trixie*; for *batman*, *sudo modprobe batman-adv* on the host.

**The demos, in this order**::

    cloonix cli nemo demo routing/frrspider.py      # sixty routers, OSPF
    cloonix cli nemo demo routing/frrspider_bgp.py  # the same sixty, BGP
    cloonix cli nemo demo routing/frrmix.py         # OSPF inside a site, BGP between sites
    cloonix cli nemo demo routing/bird.py           # OSPF with another daemon
    cloonix cli nemo demo routing/isis.py           # the link-state protocol of the carriers
    cloonix cli nemo demo routing/babel.py          # a distance-vector protocol that reroutes
    cloonix cli nemo demo routing/batman.py         # four nodes in a chain, one interface bat0

**Look at**

* *frrspider*: in less than a minute each of the sixty routers knows every route. In a shell on *cod1*: *vtysh -c "show ip
  route"*.
* *frrmix*: OSPF inside a site, BGP between the sites, and the passage from one to the other.
* *bird*: the same OSPF from another program: a protocol is a standard, not a software.
* *isis*: the same idea, in frames with no IP header. A side of the triangle is cut, the traffic goes round.
* *batman*: in a shell on *n2*, *batctl n* gives the neighbours, *batctl o* the machines known.

**The packet**::

    cloonix cli nemo sniff cod1 eth0 --dump ip proto 89
    cloonix cli nemo sniff b11 eth0 --dump tcp port 179
    cloonix cli nemo sniff r1 eth1 --dump udp port 6696
    cloonix cli nemo sniff r1 eth2 --dump "not ip and not ip6 and not arp"
    cloonix cli nemo sniff n2 eth0 --dump

**Break and repair:** in *babel*, cut a link of the path in use: the route takes the other path, and returns with the link.

**To keep:** OSPF is ip protocol 89, BGP tcp 179, Babel udp 6696, IS-IS and batman have no IP header. A routing table is
the result of a protocol.


Package 5 -- Encryption and tunnels
===================================

One connection encrypted, then four tunnels: how to cross a wire that must not read the traffic.

.. image:: /svg/demo_wg.svg
   :align: center
   :width: 100%

**Needs:** *openvpn_trixie*, *wg_trixie*, *tinc_trixie*, *strongswan_trixie*, *libreswan_trixie*; on the host *sudo modprobe
wireguard* and *sudo modprobe tun*.

**The demos, in this order**::

    cloonix cli nemo demo security/tls.py        # one page over http, then over https
    cloonix cli nemo demo security/wg.py         # WireGuard: a peer is a key and a list of addresses
    cloonix cli nemo demo security/openvpn.py    # a point-to-point tunnel with a shared key
    cloonix cli nemo demo security/tinc.py       # a mesh vpn whose nodes exchange keys
    cloonix cli nemo demo security/ipsec.py      # strongSwan on one end, Libreswan on the other

**Look at**

* *tls*: the text of the page is in the packets of port 8080, not in those of 8443; a client that trusts another certificate
  refuses the server.
* *wg*: act 1 fetches a page with no tunnel, and the wire between reads it; act 3 does it through the tunnel. Keep two
  captures open on *gwA* eth1, tcp 80 and udp 51820.
* *ipsec*: two programs of two projects agree, IPsec being a standard.

**The packet**::

    cloonix cli nemo sniff web eth0 --dump tcp port 8443
    cloonix cli nemo sniff gwA eth1 --dump tcp port 80
    cloonix cli nemo sniff gwA eth1 --dump udp port 51820
    cloonix cli nemo sniff gwA eth0 --dump ip proto 50

**Break and repair:** in *wg*, *wg set wg0 peer <key> remove* on one gateway: the fetch fails, udp 51820 stops.

**To keep:** TLS protects one connection, and its certificate says who answers. A tunnel protects all that enters it. ESP is
ip protocol 50.


Package 6 -- The edge
=====================

To filter, to inspect, to identify; and the attack that a lan lets by.

.. image:: /svg/demo_nftables.svg
   :align: center
   :width: 100%

**Needs:** *nft_trixie*, *suricata_trixie*, *ebpf_trixie*, *radius_trixie*, *arp_trixie*; *trixie.qcow2* for *ebpf*.

**The demos, in this order**::

    cloonix cli nemo demo security/nftables.py   # a stateful firewall: filter, masquerade, dnat
    cloonix cli nemo demo security/suricata.py   # a sensor naming the traffic it sees
    cloonix cli nemo demo security/ebpf.py       # a program in the kernel dropping packets
    cloonix cli nemo demo security/radius.py     # the right password accepted, the wrong one rejected
    cloonix cli nemo demo security/arp.py        # arp poisoning, a machine put in the middle

**Look at**

* *nftables*: the source address differs on the two sides of *fw*.
* *suricata*: the alert names the rule that matched.
* *ebpf*: the ping arrives on *h2* and no answer leaves: the program drops it before the network stack.
* *arp*: the address of the gateway moves to the mac of the attacker; a static entry brings it back.

**The packet**::

    cloonix cli nemo sniff fw eth0 --dump tcp port 80
    cloonix cli nemo sniff fw eth1 --dump tcp port 80
    cloonix cli nemo sniff h2 eth0 --dump icmp
    cloonix cli nemo sniff victim eth0 --dump arp

**Break and repair:** in *nftables*, *conntrack -F* during a transfer: the flow stops.

**To keep:** a firewall with states keeps a table of the connections. ARP believes any answer: fix the entry, or have the
switch check.


Package 7 -- Services
=====================

What the clients connect to. The video and the call are explained in :doc:`media`.

.. image:: /svg/demo_smtp.svg
   :align: center
   :width: 100%

**Needs:** *proxy_trixie*, *squid_trixie*, *smtp_trixie*, *mqtt_trixie*, *asterisk_trixie*, *media_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo services/proxy.py      # one request, two connections, a health check
    cloonix cli nemo demo services/squid.py      # a caching proxy: a hit, and a refused destination
    cloonix cli nemo demo services/smtp.py       # mail relayed from server to server
    cloonix cli nemo demo services/mqtt.py       # a publish and subscribe broker
    cloonix cli nemo demo services/asterisk.py   # a call set up, carried, released
    cloonix cli nemo demo services/hls.py        # adaptive video: the picture follows the rate of the line
    cloonix cli nemo demo services/dash.py       # DASH, its manifest; then a video started across a satellite
    cloonix cli nemo demo services/webrtc.py     # a video call between two NATs: ICE, STUN, then TURN
    cloonix cli nemo demo services/live.py       # a live stream of HLS: the delay of a viewer is the segment

**Look at**

* *squid*: the second fetch of a page comes from the cache; the forbidden name gets a 403.
* *smtp*: the question to the DNS comes before the connection to tcp 25.
* *asterisk*: SIP sets the call up, RTP carries the voice: two flows.
* *hls*: the player climbs to 720p, falls to 480p then 240p as the line narrows, climbs back.
* *webrtc*: two boxes joined straight; with two symmetric NATs, no call but through the relay.

**The packet**::

    cloonix cli nemo sniff px eth0 --dump tcp port 3128
    cloonix cli nemo sniff mailA eth1 --dump udp port 53 or tcp port 25

**Break and repair:** in *smtp*, stop the DNS server: the mail waits in the queue of *mailA*, and leaves when the server is
back.


Package 8 -- Staying up
=======================

A service that survives the loss of its machine.

.. image:: /svg/demo_vrrp.svg
   :align: center
   :width: 100%

**Needs:** *vrrp_trixie*, *cluster_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo availability/vrrp.py     # a gateway address moving to a standby
    cloonix cli nemo demo availability/cluster.py  # Corosync membership, Pacemaker moving a service

**Look at**

* *vrrp*: the master is stopped; the ping of *client* loses a few packets and goes on.
* *cluster*: the address of the service appears on the other node.

**The packet**::

    cloonix cli nemo sniff client eth0 --dump arp
    cloonix cli nemo sniff nodeA eth0 --dump udp port 5405

**Break and repair:** in *cluster*, *crm node standby* on the active node: the address moves; *crm node online* brings the
node back.

**To keep:** an address that moves is announced by an ARP that nobody asked for. A cluster agrees on its members before it
moves anything.


Package 9 -- Overlays and the real network
==========================================

A lan carried over routers, one switch over two hosts, a real interface in a net, and what limits a throughput.

.. image:: /svg/demo_ovn.svg
   :align: center
   :width: 100%

**Needs:** *frr_trixie*, *ovn_trixie*, *perf_trixie*, *trixie*; *python_trixie.qcow2* for *phy* and *realnet*, *trixie.qcow2* for
*realnet*; on the host *sudo modprobe -a vxlan bridge openvswitch*.

**The demos, in this order**::

    cloonix cli nemo demo switching/vxlan.py     # one lan over a routed core, frames in udp 4789
    cloonix cli nemo demo switching/ovn.py       # one logical switch over two hosts, Geneve
    cloonix cli nemo demo cloonix/phy.py         # a real interface taken in: macvlan and absorb
    cloonix cli nemo demo cloonix/realnet.py     # a guest on the real network
    cloonix cli nemo demo watching/perf.py       # where the throughput goes

**Look at**

* *vxlan*: two hosts share a subnet that the routers between do not know.
* *ovn*: the ping of the tenant is inside udp 6081.
* *phy*: two machines, each with a cloonix of its own, one on a macvlan, one on its absorbed interface.
* *realnet*: a container has an address of the network outside.

**The packet**::

    cloonix cli nemo sniff vtep1 eth1 --dump udp port 4789
    cloonix cli nemo sniff hv1 eth0 --dump udp port 6081

**Break and repair:** in *ovn*, cut the cable of one hypervisor: the network above stops with it.

**To keep:** an overlay puts a frame in a udp packet, so routers can carry a lan: VXLAN 4789, Geneve 6081.


Package 10 -- Wifi
==================

Each demo is played by containers, *cnt_*, on the air *cntwifi*, and by virtual machines, *kvm_*, on the air *kvmwifi*; the
*cntkvm_* mix both. One of the two series is enough. The frames are explained in :doc:`wifi`, the map in :doc:`radio`.

.. image:: /svg/demo_wifi.svg
   :align: center
   :width: 100%

**Needs:** for the containers, *sudo modprobe mac80211_hwsim radios=0* on the host and *trixie*, with *sudo modprobe bridge* for
the bridge and the roaming; for the virtual machines, *trixie.qcow2* only. *v2x_trixie* and *drone_trixie* for the cars and the
copter, as *.qcow2* for the *kvm_*; *dhcp_trixie* for *home*, *radius_trixie* for *enterprise*.

**The demos, in this order**::

    cloonix cli nemo demo wifi/cnt_wpa2.py        # containers: an access point, two stations, WPA2, a second air
    cloonix cli nemo demo wifi/cnt_open.py        # containers: an open network, every frame readable on the air
    cloonix cli nemo demo wifi/cnt_walk.py        # containers: a station walking away, its signal and rate falling
    cloonix cli nemo demo wifi/cnt_wpa3.py        # containers: SAE, then only encrypted data on the air
    cloonix cli nemo demo wifi/cnt_bridge.py      # containers: an access point bridging the air to a cable
    cloonix cli nemo demo wifi/cnt_roaming.py     # containers: one SSID, two cells, a station moving between them
    cloonix cli nemo demo wifi/cnt_mesh.py        # containers: three radios in an 802.11s mesh, no access point
    cloonix cli nemo demo wifi/cnt_v2x.py         # containers: two cars telling each other where they are, 802.11p
    cloonix cli nemo demo wifi/cnt_denm.py        # containers: a warning of a stopped car, carried by the cars between
    cloonix cli nemo demo wifi/cnt_drone.py       # containers: a copter of ArduPilot over wifi, back home by itself
    cloonix cli nemo demo wifi/kvm_wpa2.py        # kvm: an access point, two stations, WPA2, a second air
    cloonix cli nemo demo wifi/kvm_open.py        # kvm: an open network, every frame readable on the air
    cloonix cli nemo demo wifi/kvm_walk.py        # kvm: a station walking away, its signal and rate falling
    cloonix cli nemo demo wifi/kvm_wpa3.py        # kvm: SAE, then only encrypted data on the air
    cloonix cli nemo demo wifi/kvm_bridge.py      # kvm: an access point bridging the air to a cable
    cloonix cli nemo demo wifi/kvm_roaming.py     # kvm: one SSID, two cells, a station moving between them
    cloonix cli nemo demo wifi/kvm_mesh.py        # kvm: three radios in an 802.11s mesh, no access point
    cloonix cli nemo demo wifi/kvm_v2x.py         # kvm: two cars telling each other where they are, 802.11p
    cloonix cli nemo demo wifi/kvm_denm.py        # kvm: a warning of a stopped car, carried by the cars between
    cloonix cli nemo demo wifi/kvm_drone.py       # kvm: a copter of ArduPilot over wifi, back home by itself
    cloonix cli nemo demo wifi/cntkvm_home.py     # cnt and kvm: a home box, the addresses given over the air
    cloonix cli nemo demo wifi/cntkvm_enterprise.py  # cnt and kvm: WPA2-Enterprise, a login per user, RADIUS
    cloonix cli nemo demo wifi/cntkvm_roaming.py  # cnt and kvm: a station roaming from a cnt AP to a kvm AP
    cloonix cli nemo demo wifi/cntkvm_monitor.py  # cnt and kvm: a listener in monitor mode, open then WPA2

**Look at**

* *open*: the ping is readable in the webshark of the air. *wpa3*: only lengths are.
* *walk*: the signal and the rate fall with the distance; *cnf cntwifi show* gives each link.
* *bridge*: the ping of the station is also on the cable of the server.
* *roaming*: the station changes its access point and keeps its address.
* *v2x*, *denm*: how far a car is heard, and a warning carried further by the car between.
* *drone*: the copter sent out of reach comes back by itself and lands.

**The packet**::

    cloonix cli nemo sniff cntwifi
    cloonix cli nemo sniff kvmwifi

**Break and repair:** in *walk*, *cnf cntwifi env=free*: the station at 200 m reaches its access point again.

**To keep:** a wlan goes on an air as an eth on a lan. Before the first ip packet a station and its access point exchange a dozen
frames.


Package 11 -- Satellites
========================

One transmission for every dish of a beam, the delay of an orbit, the rain, the sharing of the way up. The notions are in
:doc:`satellites`, the settings in :doc:`sat`.

.. image:: /svg/sky_parts.svg
   :align: center
   :width: 100%

**Needs:** *trixie*, *proxy_trixie*, *mqtt_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo satellite/broadcast.py   # one programme sent once, every home of the beam receiving
    cloonix cli nemo demo satellite/internet.py    # a home on the internet: geostationary, medium and low orbits
    cloonix cli nemo demo satellite/leo.py         # the pass of a low orbit satellite, then the gap of the handover
    cloonix cli nemo demo satellite/rain.py        # a storm over one terminal, the modcod following the c/n
    cloonix cli nemo demo satellite/priorities.py  # a call beside a download over a sat: its DSCP, then its own modcod
    cloonix cli nemo demo satellite/scpc.py        # a news truck on a carrier of its own beside a home on dama
    cloonix cli nemo demo satellite/sensors.py     # pipeline sensors on Slotted Aloha, no slot reserved
    cloonix cli nemo demo satellite/regions.py     # two beams, joined on the ground or switched on board

**Look at**

* *broadcast*: a storm over one home slows them all; a deeper one cuts that home alone.
* *leo*: the hole of 500 ms when the satellite changes.
* *rain*: the modcod falls with the signal.
* *priorities*, *scpc*, *sensors*: who waits for his slot, and how long.
* *Tune sat*, in the menu of *sat1*: the signal, the rates and the losses of each station.

The figures of each: :doc:`demos-satellite`.

**The packet**: the satellite itself; in its webshark, *Ladder* gives the frames in time::

    cloonix cli nemo sniff rainy eth0 --dump icmp
    cloonix cli nemo cnf sat1 sniff=on

**Break and repair:** in *rain*, *cnf sat1 st2 fade_down=25*: *rainy* hears nothing more; *fade_down=0* brings it back.


Package 12 -- Cellular
======================

A rate that follows the place and the neighbours, a handover, a phone that sleeps and is paged, a voice with a bearer of its own.
The notions are in :doc:`cellular`, the settings in :doc:`lte`.

.. image:: /svg/lte_parts.svg
   :align: center
   :width: 100%

**Needs:** *perf_trixie*, *trixie*, *drone_trixie*; *mac80211_hwsim* on the host for *phone*.

**The demos, in this order**::

    cloonix cli nemo demo cellular/radio.py      # one phone moved around its cell: its rsrp, sinr, cqi and rate
    cloonix cli nemo demo cellular/sectors.py    # one mast, three cells: the band used three times over
    cloonix cli nemo demo cellular/handover.py   # a car between two cells: a handover, a late one, none
    cloonix cli nemo demo cellular/idle.py       # a phone at rest: released, woken by itself, paged by the network
    cloonix cli nemo demo cellular/backhaul.py   # a village of two cells whose core is behind a satellite
    cloonix cli nemo demo cellular/bearer.py     # a voice flow beside a download: a bearer of its own, QCI 1
    cloonix cli nemo demo cellular/dualstack.py  # two phones of IPv4 and IPv6: a /64 each, no NAT
    cloonix cli nemo demo cellular/phone.py      # one phone, two radios: its wifi lost, the transfer goes on by the cell
    cloonix cli nemo demo cellular/drone.py      # a copter over the cells, then above the roofs: more signal, less SINR

**Look at**

* *radio*, *sectors*: the rate follows the distance, then the load of the neighbour cells.
* *handover*: no ping lost; with a handover too late or none, the link fails.
* *idle*: a ping to a phone at rest waits for the paging, up to 1.4 s.
* *bearer*: a call beside a download, late or lost on the common bearer, whole and on time on its own.
* *drone*: above the roofs the signal rises and the SINR falls: every mast is in sight.
* *Tune lte*, in the menu of *lte1*: the SINR and the rates of each phone.

The figures of each: :doc:`demos-cellular`.

**The packet**: the air and the core of the lte, decoded or lost::

    cloonix cli nemo sniff srv eth0 --dump icmp
    cloonix cli nemo cnf lte1 sniff=on

**Break and repair:** in *handover*, *cnf lte1 enb2 power=off* while the car is on enb2: it goes back to enb1; *power=on* brings the
cell back.


Package 13 -- 5G
================

What 5G changes: an identity that nobody reads on the air, a shorter slot, slices, beams, millimetre waves, a third state between
connected and at rest. The notions are in :doc:`fiveg`, the settings in :doc:`nr`.

.. image:: /svg/demo_slicing.svg
   :align: center
   :width: 100%

**Needs:** *trixie*, *perf_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo 5g/registration.py     # the IMSI of an lte read on the air, the SUPI of 5G hidden
    cloonix cli nemo demo 5g/numerology.py       # a ping at 30 kHz, at 15 kHz, then on 40 MHz: the slot
    cloonix cli nemo demo 5g/slicing.py          # two slices of one cell: eMBB and URLLC, a network each
    cloonix cli nemo demo 5g/tdd.py              # n78, one channel both ways in turn: the slots up buy upload
    cloonix cli nemo demo 5g/beams.py            # eight SSB beams: a phone at the edge, a car crossing them
    cloonix cli nemo demo 5g/mmwave.py           # n258 at 26 GHz: a wide channel, short slots, a wall
    cloonix cli nemo demo 5g/xn.py               # a car between two cells: the handover over Xn, then at 26 GHz
    cloonix cli nemo demo 5g/inactive.py         # RRC_INACTIVE: a resume in place of a service request
    cloonix cli nemo demo 5g/nsa.py              # EN-DC: an en-gNB beside the eNB, the phone on both radios

**Look at**

* *registration*: the IMSI of an LTE phone is readable on the air. The one of a 5G phone is ciphered, another way each time.
* *slicing*: two phones of one cell in two networks.
* *tdd*: with *DSUUU* the upload grows several times and the download halves.
* *mmwave*: at 26 GHz the rate grows and the ping shortens; behind concrete the link is gone.
* *inactive*: a phone wakes by its cell alone, sooner than through the core.
* *Tune nr*, in the menu of *nr1*: the SINR and the rates of each phone.

The figures of each: :doc:`demos-5g`.

**The packet**: the air and the core of the nr, the SUCI, the sessions, the QFI of each packet::

    cloonix cli nemo sniff srv eth0 --dump icmp
    cloonix cli nemo cnf nr1 sniff=on

**Break and repair:** in *slicing*, *cnf nr1 ue1 sst=3*, then *power=off* and *on*: no network serves that slice and the phone is
refused, the syslog says why; *sst=1* brings it back.


Package 14 -- Ships and aircraft
================================

What a ship and an aircraft tell to every receiver in reach: who, where, how fast. The notions are in :doc:`radio`.

.. image:: /svg/demo_adsb.svg
   :align: center
   :width: 100%

**Needs:** *tracking_trixie*.

**The demos, in this order**::

    cloonix cli nemo demo tracking/ais.py        # two ships and a coast station of gpsd: AIS on VHF, to 40 km
    cloonix cli nemo demo tracking/adsb.py       # two aircraft heard by readsb: ADS-B on 1090 MHz, to the horizon

**Look at**

* *ais*: the ferry says its place every 2 s, the tug at anchor every 10 s; at 45 km the ferry is no longer heard. In a shell on
  *coast*: *gpspipe -w -S -x 10*.
* *adsb*: *cnx202* takes off; *cnx101* descends and is heard down to the horizon, some 300 m high. *Map*, in the header of the canvas,
  shows them move.

**The packet**: it comes by the agent of the guest, not by a wire::

    cloonix cli nemo ssh coast "tcpdump -i lo -A -n -c 4 udp port 10110"
    cloonix cli nemo ssh tower "tcpdump -i lo -A -n -c 6 tcp port 30001"

**Break and repair:** in *adsb*, *cnf cnx101 map climb=60* after the last act: above the horizon it is heard again.


Writing your own
================

Build the network on the canvas; *Commands*, in the Demo panel, prints its lines. That is a script already. As a demo, it is a python
file; this one is whole, saved as *mydemo.py* and run by *python3 mydemo.py nemo*::

    #!/usr/bin/env python3
    """mydemo - two containers and a ping."""
    import os, sys
    sys.path[:0] = [os.path.join(os.environ.get("CLOONIX_DEMO_DIR",
                                 "/usr/share/cloonix/demos"), "lib")]
    from demolib import NET, erase_net, run, ssh, wait_answer

    erase_net()
    run("cloonix cli %s add cnt cnt1 eth=1 trixie" % NET)
    run("cloonix cli %s add cnt cnt2 eth=1 trixie" % NET)
    run("cloonix cli %s plug cnt1 eth0 lan1" % NET)
    run("cloonix cli %s plug cnt2 eth0 lan1" % NET)
    wait_answer("cnt1")
    wait_answer("cnt2")
    ssh("cnt1", "ip addr add 1.1.1.1/24 dev eth0 && ip link set eth0 up")
    ssh("cnt2", "ip addr add 1.1.1.2/24 dev eth0 && ip link set eth0 up")
    print(ssh("cnt1", "ping -c 3 1.1.1.2"))

The rules of those of the tree are in the `developer book <../../build-dev/doc/demo-rules.html>`_.
