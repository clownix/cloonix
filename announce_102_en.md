<!-- Announcement of cloonix 102, in English: for the GitHub release page, a mailing list, a forum. The short one first, then the long one. -->

# Short

**Cloonix 102: a laboratory of networks on one Linux computer**

Cloonix builds a network of containers and virtual machines on one PC, joined by cables, wifi, Bluetooth, a satellite, an LTE or a 5G cell. You draw it in the browser or type it; every machine gives a root shell, every cable a packet capture. Free software, AGPLv3.

Try it without root, nothing to install:

```
wget https://clownix.net/downloads/cloonix-toy.tar.xz
tar xf cloonix-toy.tar.xz && cd cloonix-toy
./bin/cloonix try
```

It wants `python3` and `xz`. On Ubuntu 24.04 and later, this line first, until the next boot: `sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0`. The canvas opens at https://127.0.0.1:4444, user `nemo`, password `nemoclown`; the browser warns once about the certificate, accept it.

https://clownix.net

# Long

**Cloonix 102: a laboratory of networks on one Linux computer**

Cloonix is for those who learn networks, teach them, or build them. The daemons in the machines are the real ones, FRR, BIRD, bind, strongSwan, hostapd, unchanged; cloonix gives them machines, cables and radios.

**What you can do with it**

- Draw a network in the browser: a right-click makes a machine, a drag makes a cable, a double-click opens a shell, or the packets of an interface, decoded as Wireshark does.
- Write it as one file, `lab.yml`, with its tests, and play it with one command. The files of containerlab are read too. Nineteen labs come with it: an OSPF ring, two BGP providers, an MPLS core, an EVPN fabric, a firewall and its DMZ, an IPsec tunnel, a satellite, a 4G cell, a 5G cell.
- Ask why a machine does not answer: `cloonix cli nemo why pc1 srv` follows one ping on every cable, there and back, and says in which machine it dies and what that machine lacks: a route, an address, a rule of its firewall. The canvas draws the way.
- Learn by repairing: `cloonix learn` gives twelve networks with a fault, one after the other: a wrong mask, a forgotten return route, a filtered ICMP message that hangs large pages. The text says the symptom, the tests of the lab say when it is repaired. A teacher gives them to a class; on one server each student has his own net, with no root.
- Follow 113 demonstrations that make a course, from the first ping to a 5G registration whose subscriber identity is encrypted on the air.
- Test a network in a CI: the toy runs without root, the results come as TAP.
- Start an image of Docker Hub as a machine of the network, with no Docker on the host.

**What is new in 102**

Cloonix no longer carries QEMU, Open vSwitch, crun or passt. A program of its own drives `/dev/kvm`, another makes the containers, the switches are bridges of the kernel, and the way out to the internet uses the TCP of the kernel. The bundle is 12 MB, brings its own libraries, and asks the host for `python3` alone. It exists as `.deb`, `.rpm`, Arch and Alpine packages.

What it costs: the guests are Linux only; Windows, FreeBSD and Cisco guests left with QEMU.

No service runs while no network is started, and the network configuration of your computer is not touched. One program is setuid root, none in the toy.

**Links**

- First steps: https://clownix.net/start.html
- The demonstrations: https://clownix.net/demos.html
- User documentation: https://clownix.net/build-user/user.html
- What protects the host, and what does not: https://clownix.net/build-user/doc/safety.html
- Source code: https://github.com/clownix/cloonix
- Questions and bugs: https://github.com/clownix/cloonix/issues, with the file that `cloonix report` writes
