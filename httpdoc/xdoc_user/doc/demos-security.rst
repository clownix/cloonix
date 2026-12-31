==============================
Encryption, tunnels, filtering
==============================

.. container:: inshort l2

   **Level 2, use.** TLS, four tunnels, a firewall, a sensor, a program in the kernel, a password checked,
   an ARP attack. **Read before:** :doc:`demos`, :doc:`wired`.

security/tls.py
===============

.. image:: /svg/demo_tls.svg
   :align: center
   :width: 100%

One page served in http on port 8080 and in https on 8443. Its text is in the bytes of the first and not in those of the second. A client that trusts another certificate refuses the
server. Image *openvpn_trixie*::

    cloonix cli nemo demo security/tls.py
    cloonix cli nemo sniff web eth0 --dump tcp port 8080
    cloonix cli nemo sniff web eth0 --dump tcp port 8443
    cloonix cli nemo ssh client "openssl s_client -connect 10.0.0.2:8443 </dev/null"

**History.** Taher Elgamal and his team wrote SSL at Netscape in 1994, so that a card number could
be typed in a browser. The IETF named it TLS in 1999. Eric Young and Tim Hudson wrote SSLeay from
1995, which became OpenSSL in 1998. TLS 1.3, by Eric Rescorla in 2018, removed the old ciphers.

Today: more than nine pages out of ten load over https; Let's Encrypt has given the certificates for
free since 2015.


security/wg.py
==============

.. image:: /svg/demo_wg.svg
   :align: center
   :width: 100%

Two sites with a lan between them that plays the internet. With no tunnel, the page fetched is readable on the three wires; with it, on the wires of the two sites only. Nothing changed on the hosts. Image
*wg_trixie*; on the host, *sudo modprobe wireguard*::

    cloonix cli nemo demo security/wg.py
    cloonix cli nemo sniff gwA eth1 --dump udp port 51820

**History.** Jason A. Donenfeld published WireGuard in 2016; it has been in linux since March 2020.
It negotiates nothing: one exchange of keys, one cipher, and a peer is a public key with a list of
addresses.

Today: it is in most commercial VPNs, in Tailscale and Netbird, in network plugins of Kubernetes;
some four thousand lines, where IPsec has hundreds of thousands.


security/openvpn.py
===================

.. image:: /svg/demo_openvpn.svg
   :align: center
   :width: 100%

Its simplest form, two machines and a key that both have: a private network inside one udp flow, port 1194. Image *openvpn_trixie*; on the host, *sudo modprobe tun*::

    cloonix cli nemo demo security/openvpn.py
    cloonix cli nemo ssh ovs "ip addr show tun0"
    cloonix cli nemo sniff ovs eth0 --dump udp port 1194

**History.** James Yonan released OpenVPN in 2001. It runs as a program, on a tun device, with the
ciphers of OpenSSL; on the wire it is one UDP flow, which crosses NATs and firewalls as any other.
It was the usual VPN one sets up oneself until WireGuard.


security/tinc.py
================

.. image:: /svg/demo_tinc.svg
   :align: center
   :width: 100%

Two nodes exchange the files of their public keys and connect, on port 655. Image *tinc_trixie*; on the host, *sudo modprobe tun*::

    cloonix cli nemo demo security/tinc.py
    cloonix cli nemo ssh na "ping -c3 10.9.0.2"
    cloonix cli nemo sniff na eth0 --dump port 655

**History.** Guus Sliepen and Ivo Timmermans started tinc in the late 1990s. Tell each node how to
reach one or two others: tinc finds the direct paths between all, and goes round a node that falls.

Today: it joins small fleets of servers and homes; ZeroTier, Nebula and Tailscale made products of
the same idea.


security/ipsec.py
=================

.. image:: /svg/demo_ipsec.svg
   :align: center
   :width: 100%

strongSwan on one gateway, Libreswan on the other, agree and carry a ping as ESP, IP protocol 50. Images *strongswan_trixie* and *libreswan_trixie*::

    cloonix cli nemo demo security/ipsec.py
    cloonix cli nemo ssh gwA "swanctl --list-sas"
    cloonix cli nemo sniff gwA eth0 --dump ip proto 50

**History.** IPsec is the standard of the IETF to encrypt IP, with its key exchange IKEv2. On linux
two projects do it: strongSwan, led by Andreas Steffen, and Libreswan, led by Paul Wouters. They
share no code, so pairing them tests the standard.

Today: it joins companies to their sites and to the clouds, and carries the voice of 4G and 5G
phones over wifi.


security/nftables.py
====================

.. image:: /svg/demo_nftables.svg
   :align: center
   :width: 100%

A firewall that keeps the state of the connections, hides a private network, and leads a port to one of two servers. Counters say which rule matched; a connection dies when its line is taken out of the table. Image
*nft_trixie*::

    cloonix cli nemo demo security/nftables.py
    cloonix cli nemo ssh fw "nft list ruleset"
    cloonix cli nemo sniff fw eth1 --dump tcp

**History.** Linux had ipfwadm, then ipchains by Rusty Russell in 1998, then iptables in 2001, with
the tracking of connections. Patrick McHardy presented nftables in 2008, one machine in the kernel
for all the tables; it has been in linux since 2014, and Pablo Neira Ayuso leads it.

Today: it is the packet filter of Debian, Ubuntu, Fedora and RHEL; the rules of docker and of
iptables end up in it.


security/suricata.py
====================

.. image:: /svg/demo_suricata.svg
   :align: center
   :width: 100%

A sensor with two rules: a ping fires the first, a web request for a watched path the second, by its content and not by its port. Image *suricata_trixie*::

    cloonix cli nemo demo security/suricata.py
    cloonix cli nemo ssh sen "cat /var/log/suricata/fast.log"
    cloonix cli nemo sniff sen eth0 --dump icmp

**History.** The Open Information Security Foundation released Suricata in 2010. It reads the
packets, puts the flows back together, and compares them with rules that describe known attacks; its
language is close to that of Snort.


security/ebpf.py
================

.. image:: /svg/demo_ebpf.svg
   :align: center
   :width: 100%

A small program in C, put on the network card of *h2*, drops the pings: they arrive on the wire, and no answer leaves. Taken off, the answers come back. *h2* is a virtual machine: a container may not load such a
program. Images *ebpf_trixie* and *trixie.qcow2*::

    cloonix cli nemo demo security/ebpf.py
    cloonix cli nemo ssh h2 "ip -d link show dev eth0"
    cloonix cli nemo sniff h2 eth0 --dump icmp

**History.** eBPF comes from the filter of tcpdump, of the 1990s. From 2014 Alexei Starovoitov and
Daniel Borkmann made it a way to run checked programs inside the kernel. XDP is the place where such
a program sees a frame first, at the driver.


security/radius.py
==================

.. image:: /svg/demo_radius.svg
   :align: center
   :width: 100%

A server that knows one user is asked with the right password, then with a wrong one, on udp 1812. Image *radius_trixie*::

    cloonix cli nemo demo security/radius.py
    cloonix cli nemo ssh rac "radtest alice secret123 10.0.0.2 0 clownixRadiusSecret 0 10.0.0.10"
    cloonix cli nemo sniff ras eth0 --dump udp port 1812

**History.** Carl Rigney wrote RADIUS at Livingston Enterprises in 1991: a device that guards a
network asks a central server whether a password is good. FreeRADIUS, led for years by Alan DeKok,
is the server here.


security/arp.py
===============

.. image:: /svg/demo_arp.svg
   :align: center
   :width: 100%

A victim, its gateway, an attacker on one lan. The attacker says that the address of the gateway is his, and the victim believes it: a machine in the middle. A fixed entry in the victim stops it. Image
*arp_trixie*::

    cloonix cli nemo demo security/arp.py
    cloonix cli nemo sniff victim eth0 --dump arp
    cloonix cli nemo ssh victim "ip neigh show dev eth0"
    cloonix cli nemo ssh attacker "arpspoof -i eth0 -t 10.0.0.10 10.0.0.1"

**History.** David Plummer wrote ARP in 1982. Who needs the mac of an address asks everybody, and
the owner answers; but the protocol does not say who may answer, and a host believes the last one.
Dug Song made the attack a command in 1999, arpspoof.

Today: ARP is unchanged. The defence is in the switch, which checks the answers against the
addresses DHCP gave, or in a fixed entry for the gateway.
