=========
The items
=========

.. container:: inshort l2

   **Level 2, use.** Every item of a net, its options and their bounds: lan, kvm,
   cnt, tap, nat, c2c, phy, air, and the entry of a2b, sat, lte, nr, bt; then the
   names and the limits. **Read before:** :doc:`interface`.

.. image:: /svg/canvas.svg
   :align: center
   :width: 100%


lan
===

A switch and its cables: a bridge of the linux kernel. It appears with its first
cable and disappears with its last::

    cloonix cli nemo plug kvm1 eth0 lan1
    cloonix cli nemo unplug kvm1 eth0

A *plug* onto another lan moves the interface and says so. An eth goes on a lan, a
wlan on an air, never the reverse.

A lan lets everything by, as a wire does: vlans, mpls, lldp, lacp, 802.1x, the
spanning tree of your own bridges. Its bounds::

    1024 ports a lan
    8192 macs learnt; the frames for the others go to every port
    9216 bytes, the longest mtu
    a mac is learnt once, whatever the vlan
    pause frames, 01:80:c2:00:00:01, do not pass

**Look at it.** *dump lans* gives one line per port: its state, the frames its
machine sent and received, the macs learnt behind it. It is the first look at a
network that does not work::

    ~$ cloonix cli nemo dump lans lan1
    lan1         3 ports, 2 macs learnt, stp off
      nat                forwarding,isolated sent 0 received 1 macs 0
      c2 eth0            forwarding          sent 4 received 4 macs 1 02:d4:3c:b9:a9:00
      c1 eth0            forwarding          sent 4 received 4 macs 1 02:d1:3c:b4:f0:00

*isolated*: the taps and the nats of one lan exchange no frame between them.

A lan of two ends is a cable: it learns no mac, *2 ports, a cable*, and a machine that goes from behind one end to behind
the other is found at once. With a third end it is a switch.

**Loops.** Two lans joined twice by your bridges make a loop. *stp=on* gives the
lan a spanning tree; a port then forwards 4 s after its plug, and a cut way is
replaced in 10 s::

    cloonix cli nemo cnf lan1 stp=on

**Long frames.** Set the mtu in the guests, up to 9216; the cable follows it::

    cloonix cli nemo ssh cnt1 "ip link set eth0 mtu 9000"
    cloonix cli nemo ssh cnt1 "ping -M do -s 8972 10.0.0.2"

A tap, an a2b and a c2c carry them; a nat takes them and answers in frames of
1500; a sat, an lte and an nr carry 1500. Under a vxlan, an mpls or an ipsec whose
guests keep 1500, *mtu 1600* on the eths below is enough. For the rates:
:doc:`speed`.


kvm
===

A virtual machine that runs linux, with its own kernel::

    cloonix cli nemo add kvm vm1 ram=2000 cpu=2 eth=2 trixie.qcow2
    cloonix cli nemo add kvm vm2 ram=2G cpu=1 eth=1 trixie.qcow2

**To log in.** *ssh* and the *Shell* of the canvas are root, with no password. On the
*Console* of the canvas, in the images of the site: *root*, password *root*. On the
*Desktop*: *user*, password *user*; most open its session by themselves. One of them, its
screen by *Desktop* in its menu::

    cloonix get trixie_lxde.qcow2
    cloonix cli nemo add kvm desk1 ram=4000 cpu=2 eth=1 trixie_lxde.qcow2

======================  ======================================================
option                  what it does
======================  ======================================================
ram=<n>                 megabytes, or 2G, 512M; 32 at least, the ram and
                        swap of the host at most
cpu=<n>                 1 to the cpus of the host
eth=<n>                 n interfaces, *eth0* and up; none when absent
wlan=<n>                n radios, 4 at most, on the air *kvmwifi*
--persistent            the machine writes in the image itself
--no_reboot             a reboot of the guest ends it
--no_qemu_ga            for an image with no qemu-guest-agent: no *ssh*, no
                        radio, the console only
added_cdrom=<file>      a read only disk: a file of bulk, or a whole path
added_disk=<file>       a second disk, that the guest writes; the same names
mac_addr=eth<n>:<mac>   the mac of one interface; may be repeated
======================  ======================================================

Without *--persistent* a machine starts clean every time: the image does not
change. To keep the disk of a running machine as a new image of bulk, or elsewhere by a whole
path, then to start a machine that writes in it::

    cloonix cli nemo save vm1 mine.qcow2
    cloonix cli nemo add kvm vm3 ram=2G cpu=1 eth=1 mine.qcow2 --persistent

*fstrim* in the guest gives the room of its deleted files back to the host. A full disk
of the host holds the guest until there is room; the syslog says it.

An image has one machine that writes in it, or many that read it: *--persistent* on an
image in use, by a machine of any net, is refused, and so is the contrary.

The disks are */dev/vda*, */dev/vdb* and up. Cloonix starts the linux kernel it
finds in the image, with no bios and no bootloader: windows, freebsd and cisco
guests do not run. What an image must hold: :doc:`rootfs`. A machine that does not
come up: *cloonix cli nemo why vm1*.


cnt
===

A container: it runs on the kernel of the host, with its own files and its own
network stack. Forty added one after the other take a few seconds on a computer of
two cpus::

    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add cnt cnt2 eth=2 wlan=1 trixie
    cloonix cli nemo add cnt cnt3 eth=1 trixie vmount="/home/joe/data:/mnt"
    cloonix cli nemo add cnt web1 eth=1 docker:nginx

===============================  ==============================================
option                           what it does
===============================  ==============================================
eth=<n>                          n interfaces, *eth0* and up; none when absent
wlan=<n>                         n radios, 4 at most, on the air *cntwifi*
--persistent                     the container writes in the image itself
startup_env="VAR=x [VAR2=y]"     variables given to the image, no space in a
                                 value, 299 bytes in all
vmount="<dir>:<path> [...]"      a directory of the host, read and write, at
                                 that path of the container; may be repeated
mac_addr=eth<n>:<mac>            the mac of one interface
===============================  ==============================================

**The image** is a directory of bulk, or a *.tar.gz* that cloonix extracts at the
first *add*. It does not change, unless *--persistent*, which wants a directory of
your own. *docker:<image>* takes an image of Docker Hub, or of another registry, with
no docker on the machine: :doc:`rootfs`.

**No init.** A container runs an agent and a syslog daemon, the program of the image too
when it comes from docker, nothing more. Its syslog is read from the host too, in
*/var/lib/cloonix/<net>/cnt/<name>/rootfs/var/log/*. To run the systemd of the image::

    cloonix cli nemo add cnt sysd1 eth=1 trixie_systemd startup_env="CLOONIX_WITH_SYSTEMD=1"

The host carries about two dozen of those before a limit is raised (:doc:`system`).
Without systemd it carries hundreds. Demo: *cloonix/systemd.py*.

**A cap on the cpu and the ram** of a running container: *cpu* in percent of one
core, *ram* in megabytes, 0 for no cap. A toy has none (:doc:`cloonix-toy`). Demo:
*cloonix/limit.py*::

    cloonix cli nemo cnf cnt1 cpu=25 ram=100
    cloonix cli nemo cnf cnt1 cpu=0

A process killed for lack of memory is said in the syslog. A process has 1024 files open
at most, 524288 when it asks for them (*ulimit -n*).

**Checksums.** A tcpdump run inside a container shows its own tcp in segments of up
to 64 kB with checksums not yet finished, as on any linux; the cable carries whole
frames. *ethtool -K eth0 tx off* inside it shows the frames there too.

A net started by root has no container: start it as a user, without *sudo*.


The interfaces
==============

**Capture.** An interface is born not capturable, a cyan dot on the canvas;
*sniff=on* makes it green. A *sniff* or a double-click does it by itself::

    cloonix cli nemo cnf cnt1 eth0 sniff=on
    cloonix cli nemo cnf cnt1 eth0 sniff=off

Each capturable interface has a process of its own: keep it for those you watch.

**Cut a cable.** The guest sees *NO-CARRIER* and nothing crosses, as with a cable
pulled out, so OSPF, a bond, a VRRP see a real failure. A cut cable is dashed red
on the canvas, whose menu cuts and mends it too::

    cloonix cli nemo cnf cnt1 eth0 link=down
    cloonix cli nemo cnf cnt1 eth0 link=up


Place and note on the canvas
============================

::

    cloonix cli nemo cnf cnt1 x=300 y=200              # the centre of the item
    cloonix cli nemo cnf cnt1 eth0 angle=90            # eth0 at 90 degrees, clockwise from the top
    cloonix cli nemo cnf tap1 angle=270                # an item of one interface
    cloonix cli nemo cnf cnt1 note="gateway, eth0 1.1.1.1/24"
    cloonix cli nemo cnf cnt1 note=                    # the note removed

The server keeps them: every browser shows them, *dump commands* writes them. A note
is one line of 100 bytes at most, on any item or lan, alone on its command. The
place on the *map*, in metres, is another thing: it is for the radios
(:doc:`radio`).


tap
===

.. image:: /svg/tap.svg
   :align: center
   :width: 100%

An interface in the host, joined to a lan::

    cloonix cli nemo add tap tap1
    cloonix cli nemo plug tap1 lan1
    ip link show tap1

In a toy the tap is in the container of the toy, not on this machine: the host and the real
network are reached by a nat only.

Give it an address and the host talks to the guests of *lan1*; put it in a bridge that
holds a real cable and the guests are on the real network. Both are written out in
:doc:`recipes`. Demo: *cloonix/tap.py*.


nat
===

.. image:: /svg/nat.svg
   :align: center
   :width: 100%

The way out of a net, for tcp, udp and ping, in ipv4 and ipv6, with no privilege on
the host::

    cloonix cli nemo add nat nat1
    cloonix cli nemo plug nat1 lan1
    cloonix cli nemo cnf cnt1 eth0 ip=dhcp

*ip=dhcp* asks the nat for an address, whatever the image; *ip=10.117.0.20/24 gw=10.117.0.1* chooses one.

* The nat gives **10.117.0.10/24** to the first machine that asks, 10.117.0.11 to the next, a hundred in all, and to
  each always the same. An address of 10.117.0.0/24 taken by hand is given to nobody.
* The gateway is **10.117.0.1**. The name servers are those of the host, three at most, 10.117.0.1 for one that is on
  its 127.0.0.1; 9.9.9.9 and 2620:fe::fe when the host has none.
* 10.117.0.1 is also the host: a server on 127.0.0.1 of the host is reached there, a
  local mirror for instance. The two ports of a net are not, as long as it has its shipped password.
* An ip packet that a guest sends in fragments is not carried.

**A port back in**, written as docker's *-p*, tcp unless */udp*, 16 at most::

    cloonix cli nemo add nat nat2 publish=8080:80 publish=5353:53/udp
    cloonix cli nemo add nat nat3 publish=127.0.0.1:8081:80
    cloonix cli nemo cnf nat1 publish=9090:80
    cloonix cli nemo cnf nat1 publish=none

*8080:80* leads the port 8080 of the host to the port 80 of 10.117.0.10, or of the last
machine that spoke to the nat when nobody has that address. The port is open on every
address of the host; *127.0.0.1:* before it keeps it to the host. A *cnf* replaces the
whole list and cuts no open connection. A port already taken is refused. The guest sees
an ipv4 peer by its address, an ipv6 one as 10.117.0.1. Demos: *cloonix/nat.py*,
*cloonix/nginx.py*.


c2c
===

.. image:: /svg/c2c.svg
   :align: center
   :width: 100%

A cable to another cloonix net, on this machine or on another one. One line, on one side
only, makes both ends; the last word is the distant net::

    cloonix cli nemo add c2c nemo2fido fido
    cloonix cli nemo plug nemo2fido lanf
    cloonix cli fido plug nemo2fido lanf

Between two machines, the block of each net in *cloonix.cfg* gives addresses that the
other machine reaches, *cloonix_ip* and *c2c_udp_ip*; the two blocks are in the file of the
machine where the line is typed (:doc:`configure`).

Its edge on the canvas is green when it carries, amber when tcp works and udp does not, which
means a *c2c_udp_ip* the far side cannot reach or a firewall, red when neither does.
When the far side does not answer for 20 s the cable is taken down, then made again on
the same lans when it comes back. When the far side refuses it, its *cloonix_passwd* not being the one
written here, the c2c is deleted after some tries and the syslog says why.

A net serves five c2c at a time, a sixth is refused. The ttl does not change across it. In a toy, the host
is to allow it larger sockets first: the section *The wifi and the c2c of a toy* of :doc:`cloonix-toy`. One mac address
for all that crosses::

    cloonix cli nemo cnf nemo2fido "mac_mangle=02:11:22:33:44:55"


a2b
===

A cable with delay, loss and a rate, both ways or each direction apart: two sides, *A* and *B*, a lan on
each::

    cloonix cli nemo add a2b cable
    cloonix cli nemo plug cable A lanA
    cloonix cli nemo plug cable B lanB
    cloonix cli nemo cnf cable delay=100 loss=100            # 100 ms and 1 %, both ways
    cloonix cli nemo cnf cable A2B rate=1000 B2A rate=100    # kB/s, each its own

Its other settings, a satellite link and a profile played in time: :doc:`a2b`. Demo: *cloonix/a2b.py*.


sat, lte, nr, bt
================

Each is a whole system in one item, with a chapter of its own.

====  ============================  =================================  =========
item  what it is                    its interfaces, each on a lan      chapter
====  ============================  =================================  =========
sat   a satellite system            *gw1* to *gw4*, *st1* to *st28*    :doc:`sat`
lte   a cellular network            *pdn1* to *pdn4*, *ue1* to *ue28*  :doc:`lte`
nr    a 5G network                  *dn1* to *dn4*, *ue1* to *ue28*    :doc:`nr`
bt    a Bluetooth air               nothing: a kvm joins by *bt=*      :doc:`bt`
====  ============================  =================================  =========

A server goes on the lan of a gateway, of a PDN or of a data network; a machine goes on
the lan of a terminal or of a phone, which is its modem.


phy
===

.. image:: /svg/phy.svg
   :align: center
   :width: 100%

A real interface of the host brought into the net, in one of two ways.

**Absorbed**: the host no longer has it, until the *del*. The item is named with *_0*::

    cloonix cli nemo add phy enp6s0
    cloonix cli nemo plug enp6s0_0 lanx
    cloonix cli nemo del enp6s0_0

At the *del*, or when the net stops, the card goes back to the host with its mac; its
addresses are to be given again.

**Macvlan**: the host keeps it, the net gets another interface on the same cable, *_1*,
then *_2*. Its lan holds one guest only, a cnt, a kvm or an a2b, and no tap, nat, c2c or
other phy::

    cloonix cli nemo add phy enp6s0 --macvlan
    cloonix cli nemo plug enp6s0_1 lanx

A tab after *add phy* lists the network cards of the server. A veth or a vlan is taken by
its name, a bridge or a bond too, with *--macvlan* only. Refused: an interface that is not
ethernet (*lo*, a tun, wireguard), or that is already a port of a bridge: name the bridge.
Demo: *cloonix/phy.py*.

A wifi card does not work here: it sends frames under its own mac only, and nothing comes
back to the guests. Use a **nat**.


air
===

.. image:: /svg/wifi_cloonix.svg
   :width: 100%

The lan of the radios. A guest gets radios with *wlan=<n>*. Those of the containers start
on the air *cntwifi*, those of the kvm on *kvmwifi*; *plug* moves a radio to any air, and
containers and kvm can share one::

    cloonix cli nemo add cnt sta1 eth=1 wlan=1 trixie
    cloonix cli nemo plug sta1 wlan0 air1
    cloonix cli nemo unplug sta1 wlan0
    cloonix cli nemo sniff air1

A frame sent on an air reaches the radios of that air only; unplugged, a radio is heard by
nobody. An air is captured as a whole: *sniff* of a wlan is a *sniff* of its air.

The radios of the containers want a module of the host, *mac80211_hwsim* (:doc:`system`); those of a
kvm want nothing of it. hostapd and wpa_supplicant run on them unchanged; iwd does not run in a container, which has
neither the ciphers nor the keys of the kernel. A machine placed on the map is heard by its
distance: :doc:`radio`. The frames: :doc:`wifi`.


Names and limits
================

A name of an item or of a lan::

    letters, digits, _ - .          nothing else, no leading - or ., no ..
    59 characters at most           and 61 less those of the net: 57 in nemo
    15 characters for a tap         it is an interface of the host
    refused                         bulk, cloonix, lan, all, cntwifi, kvmwifi
    refused for a lan or an air     eth<i>, wlan<i>, A, B, gw<k>, st<k>, pdn<k>,
                                    dn<k>, ue<k>: the names of the interfaces
    one name, one item              a lan and an air included
    mac_addr=                       not all zero, its first byte even

The counts::

    eth of a kvm or a cnt           32 at most
    radios of a cnt or a kvm        4 at most
    airs captured at once           32
    sniffs of one capture           16, then "too many sniffs of it already"

A refusal gives the rule that was broken.
