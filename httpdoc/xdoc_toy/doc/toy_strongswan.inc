.. image:: /svg/toy_strongswan.svg
   :align: center
   :width: 100%

The demos run on the hosts and addresses of the test environment of strongSwan: the gateways *moon* and *sun* on
192.168.0.0/24, *alice* and *venus* behind moon on 10.1.0.0/16, *bob* behind sun on 10.2.0.0/16, the travellers *carol*
and *dave*, and *winnetou*, the authority that signs the certificates. Each demo plays a page of the strongSwan
documentation and checks at its end that it worked::

    site_to_site.py      Site-to-Site Case: moon and sun join their subnets, the
                         first packet of alice brings the tunnel up
    host_to_host.py      Host-to-Host Case: every packet between moon and sun in
                         ESP, tunnel mode
    roadwarrior.py       Roadwarrior Case: carol and dave, two instances of one
                         connection of moon
    roadwarrior_vip.py   Roadwarrior Case with Virtual IP: addresses of rw_pool,
                         given in IKE_AUTH
    roadwarrior_eap.py   Roadwarrior Case with EAP: EAP-MD5 passwords, a wrong one
                         refused
    eap_identity.py      Roadwarrior Case with EAP Identity: the login asked inside
                         EAP, the IKE identity an address
    passthrough.py       Passthrough/bypass policies: the lan of carol kept out of
                         her tunnel for everything
    certificates.py      Certificates Quickstart: a CA, certificates issued from
                         requests, a CRL that locks dave out
    nat_traversal.py     NAT Traversal: alice and venus behind one masquerade, ESP
                         in UDP 4500
    mobike.py            MOBIKE: a cable pulled under a ping, the SAs moved to the
                         other path with the same SPIs
    route_based.py       Route-based VPN: XFRM interfaces, the routes decide what
                         is encrypted
    ipcomp.py            IPComp: deflate before ESP, a ping of 1228 bytes in ESP
                         packets under 400
    split_tunneling.py   Forwarding and Split-Tunneling: everything through moon and
                         its NAT, then moon-net only
    rekeying.py          IKE and IPsec SA Renewal: new SPIs every 20 s under a
                         running ping
    retransmission.py    Retransmission: an a2b dropping what moon sends, five
                         requests at growing intervals

*security/ipsec.py*, from the course, has strongSwan on one gateway and Libreswan on the other: the toy holds both.

Webshark decodes the exchanges: IKE_SA_INIT in clear, what follows as encrypted payloads, ESP by its SPI and its
sequence, the keepalives of the NAT traversal. It has no key: what is inside a tunnel stays closed.
