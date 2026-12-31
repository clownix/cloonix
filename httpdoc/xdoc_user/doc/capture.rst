==================
Seeing the packets
==================

.. container:: inshort l2

   **Level 2, use.** A capture in the browser, in the terminal, in a file; the filters of each.
   **Read before:** :doc:`first-demo`.

.. image:: /svg/snf_chain.svg
   :align: center
   :width: 100%

::

    double-click the dot of an interface             webshark, in the browser
    cloonix cli nemo sniff all icmp                # every cable at once, a line per packet, decoded
    cloonix cli nemo sniff cnt1 eth0               # the bytes of one interface, in the terminal
    the PcapRec button of the header                 one .pcap per green interface,
                                                     in /usr/share/cloonix/pcap
    cloonix cli nemo sniff cnt1 eth0 --pcap | wireshark -k -i -

A *sniff* prints until ctrl-c. The files of *PcapRec*, in a toy, are in its directory, under
*rootfs/cloonix/cloonfs/share/cloonix/pcap*. All of them can run at once on one interface. An air, a sat, an lte, an
nr and a bt are captured by their name: *sniff air1*. The capture of a sat, of an lte or of an nr holds records of
cloonix: webshark decodes them, a wireshark shows their bytes.

**Two languages of filters.** The terminal takes those of tcpdump, *tcp port 80*: the server drops the rest before it
crosses to your machine. webshark takes those of Wireshark, *tcp.port == 80*: it has all the frames and shows some.


In the browser: webshark
========================

Its filter box takes a display filter::

    icmp
    tcp.port == 80
    ip.addr == 192.168.1.1
    ip.src == 10.0.0.0/24 && !dns

A wrong filter turns the box red, with the reason under it. The arrows of the keyboard go from a packet to the next, a
click on a line of its tree opens it. *Stop* freezes the list, *Save* then downloads a .pcap, or writes it on the server, as
*pc1_0.pcap* in your home if you do not change it. The list shows the last 20000 frames; a capture stops at 500000,
with a red line that says so. Closing the panel ends the capture.

Closer filters, by protocol; those of an air are in :doc:`wifi`::

    ospf.msg == 1                  the OSPF hellos
    bgp.type == 2                  the BGP updates
    bfd.sta == 3                   the BFD sessions up
    stp.root.hw                    the bridge elected as root
    lacp.partner.sysid             the partner of a bond
    icmpv6.type == 134             the router advertisements of ipv6
    isakmp.exchangetype == 34      the first message of an IPsec tunnel
    esp.spi == 0xc0ffee01          one direction of a tunnel
    tcp.options.mptcp.subtype == 1 the second path of a Multipath TCP
    tls.handshake.extensions_server_name   the server that a QUIC client asks for
    quic.frame_type == 0x1a        the PATH_CHALLENGE of a QUIC server
    sctp.data_sid == 3             the DATA of stream 3 of an SCTP
    sip.Method == "INVITE"         the calls
    sip.Status-Code == 401         the challenges of the registrations
    rtp.p_type == 0                the voice in G.711 mu-law
    rtpevent.event_id == 11        the key # typed on a phone
    openflow_v4.type == 10         the Packet-In, switch to controller
    openflow_v4.type == 14         the Flow-Mod, controller to switch
    dns.ptr.domain_name            the services that mDNS found
    lldp.tlv.system.name           the names of the neighbours
    ptp.v2.messagetype == 0x0b     the clocks that announce themselves

Also decoded: OSPFv3, IS-IS, RIP, Babel, EIGRP, PIM, VRRP, LDP, MPLS, VXLAN, NHRP, PCEP, RPKI-RTR,
IKE, AH, IPComp, HTTP, JSON. TLS records and SSH are not decoded. Nothing is
decrypted but QUIC, when the ends send their keys in the capture, as in the transport toy.

.. raw:: html

   <div class="shot"><img src="../../img/demo-ospf.png" alt="the lab ospf_ring with the webshark of r1 eth1, an update of the links of a router open" loading="lazy"><p>The lab ospf_ring: the webshark of r1 eth1, its filter ospf, an update of the links of a router open below.</p></div>

.. raw:: html

   <div class="shot"><img src="../../img/demo-frrmix.png" alt="routing/frrmix.py with a webshark panel listing the BGP session of a border" loading="lazy"><p>routing/frrmix.py: sixteen routers in four autonomous systems, the webshark of b42 eth2 listing a BGP session that opens.</p></div>


In the terminal: sniff
======================

::

    cloonix cli nemo sniff cnt1 eth0
    cloonix cli nemo sniff cnt1 eth0 udp port 5060
    cloonix cli nemo sniff cnt1 eth0 --bytes icmp or arp
    cloonix cli nemo sniff cnt1 eth0 --line "tcp and not port 22"

*sniff* prints until ctrl-c. An interface that is not capturable is made so first. The
filter works in the server, so what it refuses does not cross to your machine. Five forms::

    --dump    hexadecimal and ascii, the default
    --bytes   one line per packet, the bytes apart
    --line    one line per packet, hexadecimal end to end
    --count   every second, packets, Mbit/s, packets dropped; a total at ctrl-c
    --pcap    a capture file, for a file or for wireshark -k -i -

::

    No. 23     Time 1785794120.183937 (+0.000000)   Length 522 captured of 522
    0000   02 62 e7 bd 02 00 02 5e b6 4f 03 00 08 00 45 00   .b.....^.O....E.

A gap in the packet numbers is packets dropped because your connection was too slow.

*sniff all* reads every cable of the guests at once, 64 at most: the way of a packet from top to
bottom, and where it stops. With *--pcap*, one file, the interfaces named in it::

    ~$ cloonix cli nemo sniff all icmp
      0.000000  pc eth0   10.0.1.2 > 10.0.3.2 icmp echo request seq 1  98 bytes
      0.000001  r1 eth0   10.0.1.2 > 10.0.3.2 icmp echo request seq 1  98 bytes
      0.000017  r1 eth1   10.0.1.2 > 10.0.3.2 icmp echo request seq 1  98 bytes
      0.000018  srv eth0  10.0.1.2 > 10.0.3.2 icmp echo request seq 1  98 bytes


The filters of sniff
====================

They are the common part of the filters of tcpdump::

    ip  ip6  arp                  the protocol of the frame
    tcp  udp                      over ipv4 or ipv6
    icmp  icmp6  igmp
    ip proto 89   ip6 proto 89    a protocol number
    vlan  vlan 10                 a tag; what comes after is read inside it
    mpls  mpls 16400              a label; each mpls word reads one label deeper
    host 10.0.0.1                 either end, and its arp
    src host   dst host           one end
    net 10.1.0.0/16               either end inside; src net, dst net
    host 2001:db8::1   net 2001:db8:3:3::/64
    port 5060                     either port, tcp or udp; src port, dst port
    portrange 5060-5070           src portrange, dst portrange
    less 100   greater 300        the length of the frame
    and  or  not  ( )             && || ! too

Two terms side by side mean *and*, and *and* comes before *or*. Put quotes around brackets,
*!*, *&&* and *||*. Absent: byte offsets, *ether host*, the extension headers of ipv6.
Only the first fragment of a packet has its ports. On an air the filter lets every 802.11 frame
by: use the display filters of webshark (:doc:`wifi`)::

    udp port 5060                        sip signalling, no rtp
    host 10.0.0.1 and not icmp           one machine, without the pings
    (tcp or udp) and dst host 10.0.0.2   what goes to one machine
    ip proto 89                          ospf; 50 is esp, 112 vrrp, 132 sctp
    vlan 10 and icmp                     the pings of a vlan; icmp alone sees none of a trunk

A wrong filter is refused with the reason: *bad filter: 'http' is not something this filter
understands*.


When a capture stays empty
==========================

::

    cloonix cli nemo dump lans lan1        # do the counters of its port move?
    cloonix cli nemo why cnt1              # does the guest run?

A lan is a switch: the frames between two other machines do not reach the interface you watch. A
port *down* has its cable cut: *cnf cnt1 eth0 link=up*. To see a lan from the host::

    sudo ip netns exec cloonix_nemo tcpdump -ni _b_lan1
