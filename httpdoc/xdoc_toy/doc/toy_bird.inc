.. image:: /svg/toy_bird.svg
   :align: center
   :width: 100%

At an internet exchange, the networks of many operators meet on one lan.
Rather than a BGP session from each member to every other, each member
opens one session to a **route server**, which passes on the routes of
every member to the others and forwards no packet itself: the traffic goes
from member to member across the lan. BIRD is the route server of most
large exchanges. It was begun in 1998 at Charles University in Prague by
Martin Mares, Pavel Machek and Ondrej Filip, and CZ.NIC has maintained it
since 2009. It has a configuration language of its own, its filters written
as small programs.

The toy carries *routing/bird.py* and plays 13 examples of the BIRD User's
Guide on containers: OSPF, RIP, Babel, BFD, BGP with TCP-AO or TCP-MD5,
the origin validation of RPKI, static routes, the kernel protocol, pipes
between tables, router advertisements, MRT dumps, the aggregator and an
L3VPN over MPLS.
