.. image:: /svg/toy_bind.svg
   :align: center
   :width: 100%

A name server does one of two jobs. **Authoritative**, it holds a zone, the
names of one domain and their records, as a primary that is edited, or as a
secondary that copies the primary by zone transfer after each NOTIFY.
**Resolver**, it answers the clients by asking the authoritative servers
from the root down, and keeps the answers in its cache. BIND does both, and
its zone file is the format every other server reads. It was written at
Berkeley in 1984 and rewritten as BIND 9 in 2000; the Internet Systems
Consortium keeps it.

The toy carries *address/dns.py* and plays 12 examples of the BIND 9
Administrator Reference Manual on containers: a primary and its secondary,
a resolver walking a lab internet from its own root, forwarding and
selective forwarding, load balancing, DNSSEC signing and validation,
dynamic update and its journal, NOTIFY and incremental transfers, catalog
zones, a DNS firewall with response policy zones, and TSIG keys.
