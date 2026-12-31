.. image:: /svg/toy_housekeeping.svg
   :align: center
   :width: 100%

A lan keeps itself in order with protocols that nobody configures. Its boxes tell their neighbours who they are: **LLDP**.
Its clocks elect a reference and follow it: **PTP**. Its machines find each other's names and services with no server:
**multicast DNS** and **DNS-SD**. The programs are lldpd by Vincent Bernat, linuxptp by Richard Cochran, and Avahi. The
toy plays each one, and shows where its view of the lan is late or wrong::

    lldp_map.py          three linux bridges and four hosts, lldpd on all: the
                         cabling plan rebuilt from their LLDP tables and
                         compared with the cabling of the demo
    lldp_moved.py        a box stopped: its shutdown LLDPDU, forgotten at once;
                         a cable moved: learnt at the other end in a couple of
                         seconds, kept stale at the old one until its TTL
    ptp_bmca.py          three clocks running ptp4l elect their grandmaster:
                         smallest identity, then a better priority1, then a new
                         election when the winner stops
    ptp_asymmetry.py     the cable 15 ms one way and 5 ms back: an offset of 5 ms
                         between two clocks that are one, removed by
                         delayAsymmetry
    mdns.py              names in .local resolved by avahi and nss-mdns, and a
                         machine claiming a name already taken, renamed h2-2
    dnssd.py             a web site and a printer published, found by
                         avahi-browse with host, port and TXT, the site fetched
                         from what was found, the printer withdrawn

The containers share the clock of their host. So *ptp4l* measures and does not steer, *free_running 1*, and the offset it
finds between two containers is its own error. A clock that does not steer stays UNCALIBRATED, where another would go to
SLAVE. *pmc* reads what it knows::

    cloonix cli nemo ssh c1 "pmc -u -b 0 'GET PARENT_DATA_SET' 'GET CURRENT_DATA_SET'"

LLDP frames go to 01:80:c2:00:00:0e, an address that a switch does not forward: a cable carries the LLDP of its two ends
only. The switches of *lldp_map.py* are linux bridges inside containers, and do the same. A lan of cloonix is the cable
between them, and lets those frames pass.

Webshark decodes the four: *dns.ptr.domain_name*, *lldp.tlv.system.name*, *ptp.v2.messagetype == 0x0b*.
