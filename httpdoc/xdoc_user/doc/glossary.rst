====================
The words of cloonix
====================

.. container:: inshort l1

   **Level 1, discover.** Every word in a line or two, with the chapter that has the
   rest: first those of cloonix, then those of networks. **Read before:** nothing.

.. image:: /svg/vocab_canvas.svg
   :align: center
   :width: 100%


Cloonix, from a2b to wlan
=========================

a2b
   A cable with loss, delay and a rate, set for each direction, *A2B* and *B2A*.
   :doc:`a2b`.

agent
   The program that cloonix gives to every guest. It carries *ssh*, *scp* and *files*, and
   turns the circle of the guest blue. :doc:`inside`.

air
   The lan of the radios. A frame sent on an air reaches the radios of that air only.
   :doc:`wifi`.

bt
   A Bluetooth air for virtual machines. :doc:`bt`.

bulk
   */var/lib/cloonix/bulk*, the directory of the guest images; *~/cloonix_bulk* for a toy alone on its machine.
   :doc:`rootfs`.

bundle
   Cloonix for every user of a machine, installed once as root: *cloonix-bundle.tar.gz*.
   :doc:`installation`.

c2c
   A cable to another cloonix net, on this machine or another one. :doc:`items`.

canvas
   The web page of a net, *https://127.0.0.1:4444*, user *nemo*, password *nemoclown*.
   :doc:`webgui`.

cloonix.cfg
   The file of the nets: names, ports, passwords. :doc:`configure`.

cnf
   The verb that changes a setting: *cnf cnt1 eth0 sniff=on*. :doc:`interface`.

cnt
   A container: a guest on the kernel of the host, a small circle. :doc:`items`.

demo
   A python file that builds a network and shows one thing at work. :doc:`demos`,
   :doc:`learn`.

dump
   The verb that reads a net: *dump topo*, *dump commands*. :doc:`clients`.

eth<i>
   A network interface of a guest: a dot on its circle, green when it can be captured, cyan
   when not.

guest
   A machine of a net: a container or a virtual machine. :doc:`items`.

header, buttons
   At the top of the canvas: *Demo*, *Reach*, *Map*, *Traffic*, *PcapRec*, *Tune*, *History*. :doc:`webgui`.

host
   The computer that runs cloonix, yours.

image
   The files of a guest, in bulk: *trixie* for a container, *trixie.qcow2* for a
   virtual machine. :doc:`rootfs`.

item
   What you create on a net: kvm, cnt, lan, air, nat, tap, phy, c2c, a2b, sat, lte, nr, bt.
   :doc:`items`.

KERR
   A line of warning or error of cloonix in the syslog. :doc:`troubleshooting`.

kvm
   A virtual machine: a guest with its own linux kernel, a large circle. :doc:`items`.

lan
   A switch and its cables, a grey disc, a dot when it has two ends. :doc:`items`.

lte
   A cellular network in one item. :doc:`lte`; from zero, :doc:`cellular`.

map
   The plane of a net, in metres, where a machine is heard by its distance and moves.
   :doc:`radio`.

nat
   The way from a net to the internet. :doc:`items`.

net
   One cloonix server and all it holds, *nemo* in this book. :doc:`configure`.

nr
   A 5G network in one item. :doc:`nr`; from zero, :doc:`fiveg`.

package
   A step of the course, a few demos on one subject: :doc:`learn`. Also cloonix as a *.deb* or
   an *.rpm*: :doc:`installation`.

phy
   A real interface of the host brought into a net. :doc:`items`.

plug, unplug
   The verbs that put an interface on a lan, and take it off. :doc:`interface`.

port
   Of an item: one of its interfaces, one cable each. Of TCP or UDP: the number that names a
   program of a machine, :doc:`wired`.

sat
   A satellite system in one item. :doc:`sat`; from zero, :doc:`satellites`.

server
   *cloonix-main-server*, one per net. :doc:`inside`.

sniff
   A capture of an interface or of an air, in the terminal. :doc:`capture`.

tap
   An interface of the host joined to a lan. :doc:`items`.

toy
   Cloonix with no root, in one directory: *cloonix-toy.tar.xz*. :doc:`cloonix-toy`.

webshark
   The capture viewer of the canvas, with the dissectors of Wireshark. :doc:`capture`.

wlan<i>
   A radio of a guest, an orange dot. :doc:`wifi`.


Networks, from anycast to VRRP
==============================

anycast
   One address in several places, each client served by the nearest: the lab *anycast_web*.

ARP
   The question *who has this IP address?* on a lan, and the answer with the mac address.
   :doc:`wired`.

BGP
   The routing protocol between operators. :doc:`demos-routing`.

BLE, GATT
   Bluetooth Low Energy, and the way a device reads and writes the values of another.
   :doc:`bt`.

broadcast
   A frame for every machine of a lan, to the mac *ff:ff:ff:ff:ff:ff*.

CI
   A machine that tests each change of a repository. :doc:`ci`.

DHCP
   Four messages that give a machine its address, its gateway and its DNS server.
   :doc:`wired`.

DNS
   The servers that turn a name into an address. :doc:`wired`.

frame
   What crosses one hop: an Ethernet frame on a cable, an 802.11 frame in the air.

gateway
   The router to which a machine sends what is not for its lan. In a satellite system, the large
   dish joined to the internet.

ICMP
   The messages of IP itself: ping, the errors of a router.

IP address, prefix
   The address of a machine, *1.1.1.1*, and the number of its first bits that name its network,
   */24*. :doc:`wired`.

IPsec, ESP
   The encryption of packets between two gateways, a tunnel; ESP is ip protocol 50. :doc:`demos-security`.

kernel
   The heart of a linux system. The containers share that of the host, a virtual machine has its own.

layer
   One header of a packet, and the device that reads it. :doc:`wired`.

localhost, 127.0.0.1
   The address by which a machine speaks to itself. A browser of another machine takes that of the host in its place.

mac address
   The address of a network card on its lan, 48 bits.

MPLS, LDP
   A label before the packet, that the routers of a core read in place of the address; the protocol that gives the
   labels. The lab *mpls_ldp*.

mtu
   The longest packet an interface sends in one frame, 1500 bytes unless set.

NAT
   The rewriting of private addresses into a public one, at the edge of a network. :doc:`wired`.

OSPF, IS-IS
   The routing protocols inside one operator. :doc:`demos-routing`.

packet
   A piece of a message, with the addresses of its sender and of its destination.

root, sudo
   The account that may do everything on a linux; *sudo*, before a command, runs it as root, after your own password.

router, routing table
   A machine that joins networks and sends each packet out by the interface its table names.
   :doc:`wired`.

shell, terminal
   The window where commands are typed, and the program that reads them. *exit* leaves it.

spanning tree
   The switches agree to close the ports that make a loop. :doc:`demos-switching`.

ssh
   A shell on another machine. *cloonix cli nemo ssh cnt1* opens one in a guest, with no address and no password.
   :doc:`clients`.

switch
   A device that joins the cables of a lan and sends each frame to the port of its destination.

TAP
   The lines *ok 1*, *not ok 2* of a test, that other tools read. :doc:`ci`.

TCP, UDP
   The two transports: a conversation repeated until it is whole, or single datagrams.
   :doc:`wired`.

TTL
   The counter of a packet that each router lowers, against loops.

VLAN
   A tag that carries several networks on one cable, the trunk. :doc:`demos-switching`.

VRRP
   Two routers behind one address of gateway, the second ready to take it. The lab *vrrp_gateway*.

The others are in bold in the chapter that explains them: the radio, GPS, ships, aircraft, cars and drones in
:doc:`radio`; :doc:`wifi`; :doc:`satellites`; :doc:`cellular`; :doc:`fiveg`; video and calls in :doc:`media`.
