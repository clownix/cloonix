.. image:: /svg/toy_frr.svg
   :align: center
   :width: 100%

A router of FRRouting is a set of daemons, one per protocol, each speaking
to its neighbours on the lans. Every daemon hands the routes it learnt to
*zebra*. For each destination *zebra* keeps the route of the lowest
administrative distance, the rank of its protocol, and writes it into the
forwarding table of the kernel. *vtysh* is one shell over all of them, in the
syntax of a hardware router.

The code goes back to GNU Zebra, begun
by Kunihiro Ishiguro in 1996, continued as Quagga in 2003 and forked as
FRRouting in 2017 under the Linux Foundation. Data-centre switches, cloud
routers and Kubernetes clusters run it.

The toy carries the three routing demos of the bundle and plays 27
examples of the FRR User Guide, each section of the guide on containers
and checked at its end: BGP and its communities, a route server, BFD,
OSPF and OSPFv3, IS-IS with VRFs and with segment routing, OpenFabric, RIP
and RIPng, Babel, EIGRP, router advertisements, policy routing, PIM, VRRP,
EVPN over VXLAN, LDP and MPLS, segment lists of pathd and the Pola PCE,
SRv6, L3VPN over SR-MPLS and over SRv6, NHRP. Several need kernel modules
on the host: :doc:`../using`.
