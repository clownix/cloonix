===============================
Things that could be added next
===============================

.. container:: inshort l3

   **The work on it.** What could be done next: what users need once 102 is
   published, what is left of the lab as a file, then what would make the
   whole lighter, simpler and faster, the new technologies by popularity, 5G
   at the head, and the items of the tree. At the end, what bounds the speeds,
   and what was tried. **Read before:** nothing.

The delivery of version 102, end of December 2026, stops at what the tree
holds now for its functions. No item, key, demo or image is added until it is
out, but what helps who learns or teaches and stays small, as the exercises and the picture of the net; what follows in
this chapter comes after it. The freeze is of the functions only: the speeds go on being measured, explained and made better,
until every difference between two paths, or between two runs of one path, is
understood; the optimisation is frozen after that.

A list to choose from, each entry naming what exists in the tree so nothing
is built twice. Popularity is the number of people who use a technology or
learn it: the new technologies first, then what the items of the tree could
do further, each part in that order. What was given up on purpose, with the
architecture that would bring it back, has its own chapter,
:doc:`todo-maybe`.


Once it is published
====================

What users need from the day of the publication, before any new technology.

  * **A delivery renewed when a part of it is corrected**: the bundle and the toys carry their own libc, libssl and
    libcrypto; *licences/sbom.json* names each part with its version, and Debian corrects some of them every few months. A
    correction wants a new build, and nothing tells it, neither to the author nor to a user. Left: a script of
    *build_tools/vmbuild* that compares *sbom.json* with *trixie-security* of the mirror and says what is behind; the date
    of the build beside the version, in *cloonix list*; the date of the last one in a file of the site, that *cloonix get*,
    which asks the site already, compares and tells. No other command goes to the internet.
  * **Machines whose package manager works where they go**: a delivered qcow2 has one repository, *http://10.117.0.1/<distro>*,
    the mirror that the author keeps on his machine, behind a nat. On the machine of a user nothing answers there: *apt
    install* fails until the public address is written in it, a line that *Images* gives. The containers have the public
    one, by *public_repo.sh* in *allbulk.sh --deliver*. Left: the same for a qcow2, started once on a copy by
    *cloonix-kvm* and changed by its agent.
  * **SELinux**: the machines of the tests on Fedora and Rocky have it off. The toy, the package and the bundle to play with
    it enforcing, and what it refuses to write as a module of the package; for Ubuntu a profile of AppArmor in place of the
    *sysctl* that opens the user namespaces to all programs.
  * **A signed delivery**: *deliver.sh* writes *SHA256SUMS*, that nothing signs, and the packages are installed with *--nogpgcheck*, *--allow-unsigned-rpm* and *--allow-untrusted*. Left: a key, its
    fingerprint on the site and on GitHub, the packages signed by *make_package.sh*, and a repository of apt and one of dnf
    on the site, which also bring the renewal above with the updates of the machine.
  * **In the distributions**: the packages are made, what an official archive asks beyond them and the way into each are at
    the end of :doc:`bin-build`. The first step is the AUR of Arch: a *PKGBUILD* that takes the sources of the site, and an
    account; it also shows what a package built elsewhere than on the builder lacks. Every one of them wants the address of
    a person who answers, which the tree does not give.
  * **An assistant that drives a net**: GNS3 3.1, Cisco Modeling Labs and containerlab have a server of MCP, the protocol
    by which a program of AI calls tools. *cloonix mcp*, in python alone: one json message a line on stdin and stdout, and
    as tools what the client does already, *apply*, *test*, *why*, *dump lab*, *ssh*: a refusal names the word that was meant,
    *why* gives the line that repairs. To settle first: what it may do to the machine that runs the net, *vmount=* and
    *publish=* among them.
  * **A class on one server**: EVE-NG and GNS3 have accounts with roles, EVE-NG a time set for a lab. Here a net has one
    password, and the students of a server have an account of the system each, or a toy each. Left: a canvas that looks and
    changes nothing, with a password of its own; one page for the teacher with the net of each student and what *test* says
    of its lab.
  * **The other gaps with GNS3 and EVE-NG**: the state of a running kvm with its memory, for a return to it in a second,
    where *save* keeps its disk; texts, frames and a background picture on the canvas, beside the note of an item;
    windows, the routers of cisco: left out on purpose in December 2026, with qemu.


First of all: a lab as a file, what is left
===========================================

It is in the tree: *cloonix_apply.py* of the client, the chapter *A lab as a file* of the user book, the
labs to take in *demos/labs*, the tests *debug/check_apply.py* with no net, *debug/sub_apply.py* and
*debug/sub_labs.py* on one. Nothing of it is in C: the file becomes the lines *dump commands* would give,
and what the net has not of them is done.

Left, the most wanted first:

  * **more labs and exercises**: 19 labs and 12 exercises come with cloonix. A directory in *demos/labs* is enough:
    *apply* knows it by its name, the Demo panel lists it, *debug/check_apply.py* reads it; its step goes in
    *debug/sub_labs.py*;
  * **the other kinds of containerlab**: with the routers of the vendors, below;
  * **the running configurations**: *dump lab* takes the files *apply* has put and those changed under */etc* of a
    container. A router that keeps its configuration elsewhere wants a list by image of what to take, as *netlab* has.


Next to it: the routers of the vendors
======================================

*vm_create/vendors*: *get_srlinux.sh* gets SR Linux of Nokia, public and free,
*get_ceos.sh* makes an image of the cEOS-lab a user has downloaded from Arista
with a free account; *lab_srlinux.py* and *lab_ceos.py* put each in BGP with
FRRouting. They stand on *start=* and *init=* of *cloonix get*. Played with a
stand-in for each, frr behind the names of its commands; not yet with the real
images, which docker runs as the root of the host, and cloonix as a user with no
privilege: what they ask beyond that is not known. A router that does not
start writes what it says in *~/<name>_report.txt*.

Left: that first run; the two labs among the demos and in the user book once
they pass; then cRPD of Juniper, a container too, SONiC-VS, and XRd of Cisco.


Lighter, simpler, faster: the whole of cloonix
==============================================

No new technology here: what a user would feel on every net, whatever it
holds. The gain first, then what exists and what it takes.

  * **A net saved whole**: *dump commands* rebuilds the items, the cables and
    the settings, not what was typed inside the machines. A file holding both,
    the script and what each guest changed, the overlay of a kvm
    (*vm/<name>*, a qcow2) and the upper layer of a cnt, both there already:
    *cloonix cli nemo save all lab.tar*, *cloonix cli nemo load lab.tar*. A
    teacher gives a lab half done, a bug report carries its network.
  * **A bundle of 7 MB**: of its 10.9, the voice of the demos is 3.8, opus at 12 kbit/s for 43 minutes: fetched by *cloonix
    get voice*, or by the page at the first sentence, it leaves the bundle. The agent of the guests, 0.38 compressed on the
    disc of a kvm and again for the containers, is for eight tenths the libc in it: with the one of musl, some 0.06 each,
    for one more package on the builder.
  * **No libzstd nor libz**: 960 kB of the bundle made on Debian, there for the libcrypto of Debian alone, which can shrink the
    certificates of a tls with them; no program of cloonix asks for it. *slim_libs* would leave these functions out, the
    libssl told so.
  * **The common code once**: *lib_io_clownix* is in each of 13 programs, 60 to 90 kB of it: one shared library would make
    them 0.8 MB less, some 0.35 in the bundle, and the memory of a net smaller. The functions of it that a program
    replaces by its own, weak ones today, are the thing to look at first.
  * **The memory given back after a flow**: after 77 minutes of floods, in the run of 186, *cloonix-doorways* held 54 MB
    and *cloonix-main-server* 47, of memory already freed: the libc keeps it for the process. The a2b and the snf set
    *M_TRIM_THRESHOLD*; the same for those two, or *malloc_trim()* at the end of a flow, its cost measured on *scp* first.
  * **The voice says what the demos show**: nine sentences of *demos/voice* and of the transport toy give a number that is no
    more that of the demo, in *snf*, *nr*, *numerology*, *squid*, *bearer*, *cc_loss* and *sctp_streams*: written again, then
    their clips by *debug/demo_voice.py*.
  * **A host of ARM**: x86-64 is the one host of today, and the portable
    computers of ARM, the Mac in a virtual machine of linux among them, are
    outside. In the C of cloonix, *cloonix-kvm* and *small_math.c*, which gives way to a libm, are written for a processor:
    its start, its tables, its interrupts and its serial line are to be done
    again for ARM; the builder kvm, the images of the guests and the names in
    *x86_64* of *pthexec.c* are the rest. The toy with containers alone would come first.
  * **What a demo looks like, before any installation**: the pages show four
    networks and a film of 35 seconds, a ping followed. *PcapRec* running under *demo_test.py* gives one
    capture for each demo, a file to open in Wireshark, beside its text; a
    browser driven during a demo, its voice already in the tree, gives a film
    for each package of the course.


New technologies, by popularity
===============================

.. image:: /svg/roadmap.svg
   :align: center
   :width: 100%

The map and what moves on it are in the tree (:doc:`bin-air`): a station that
walks, cars, a copter, ships, aircraft, a phone that goes from its wifi to the
cell. What a radio still to come would stand on: *map.c* of the main server,
*glob_include/map_move.c* and *radio_wifi.c*, *gps=on* and *follow=on*.
Each new technology comes with its chapter of the user book, written
from zero for a reader new to the field.

  * **5G, further**: the item *nr* and the EN-DC of the lte are in the tree
    (:doc:`bin-lte`). What they do not have::

        the radio     a numerology per cell; a second pattern, the slot formats
                      of the DCI; n257, n260, n261, 400 MHz past the 133
                      resource blocks; the beams of the CSI-RS inside those of
                      the SSB
        the network   an area of RRC_INACTIVE of several cells, the context
                      fetched over Xn; several PDU sessions a UE; a slice with a
                      share of the resource blocks; xn_ms= beside ng_ms=
        EN-DC         the split bearer of option 3x; an en-gNB at 30 kHz; a
                      change of secondary node; the leg kept across a handover
                      of the master
        the core      the exchanges between its functions, the SBA, as records of
                      the capture; the core of Open5GS behind the gNBs

    Simu5G, the simulator of LTE and NR of Pisa on OMNeT++, holds the TDD of NR
    and its numerologies; Open5GS its NGAP by asn1c, 478k lines, twice S1AP.
  * **Video and calls, further**: *services/hls.py*, *dash.py*,
    *webrtc.py* and *live.py*, a live stream and the delay its segments
    set, are in the tree, the chapter *Video and calls* of the user book.
    Low-latency HLS and its partial segments, which ffmpeg does not
    write: a packager of its own, or the CMAF chunks of DASH, *-ldash*;
    the congestion control of a call, the Google congestion control of
    rtpgccbwe in GStreamer lowering the rate of VP8 under an a2b; a
    browser in a kvm of a desktop calling a container; a conference of
    several calls through an SFU, mediasoup or Janus.
  * **Bluetooth**: BlueZ in the guests on */dev/vhci*, cloonix the
    controller and the air: in the tree, the item *bt*, the kvm only, the
    demos *cloonix/bt.py* and *bt_gatt.py* (:doc:`bin-bt`). Left: the demos
    of IP over BLE (RFC 7668) and of the range, the air holding 4 connections a
    controller already; BNEP and the classic radio, BR/EDR.
  * **QUIC, further**: the transport toy holds HTTP/3, the Initial packets
    opened, the head-of-line blocking, the migration and 0-RTT, the
    webshark opening their packets. Multipath QUIC, RFC 10069 of November
    2026: the twin of *cellular/phone.py*, where MPTCP keeps a transfer on
    the cell when the wifi goes, on picoquic of Christian Huitema, an
    author of the RFC, built as *vanetza_build.sh* builds Vanetza. QUIC
    through a geostationary hop, where a PEP splits TCP and cannot split
    QUIC, its headers encrypted: the entry *Demos over a geostationary
    hop* below. What a network sees of QUIC: the server name Suricata logs
    from the Initial, curl back on TCP when nftables drops udp 443, the
    HTTPS record of a zone announcing h3. DNS over QUIC, RFC 9250, on the
    knot of *address/knot.py*, *kdig +quic*. QUIC in the kernel, in
    net-next for Linux 7.5, *IPPROTO_QUIC*, SMB and NFS over it, in a kvm
    of that kernel.
  * **IPv6-only networks**: the large mobile networks give their phones
    IPv6 alone; NAT64 and DNS64 reach the IPv4 internet, 464XLAT gives
    IPv4 to the applications that need it. tayga, a NAT64 on a TUN, or
    Jool in the kernel; the dns64 module of unbound, *address/unbound.py*;
    clatd on the phone. On the lte, a PDN of IPv6 alone, the entry *IPv6,
    further*; *cellular/dualstack.py* the start.
  * **Network operations**: what an operator reads of a network, a
    chapter of every course of networking: SNMP of net-snmp, FRRouting
    answering through AgentX; YANG over NETCONF, netopeer2 and sysrepo;
    the flows that Open vSwitch exports by itself, sFlow and IPFIX set by
    *ovs-vsctl*, to a collector of nfdump or pmacct. The ovs toy holds the
    switches.
  * **The ISP edge**: how a home reaches its ISP: PPPoE to a BNG,
    accel-ppp or the pppoe-server of rp-pppoe, its login checked by RADIUS
    as in *security/radius.py*; a /56 delegated by DHCPv6-PD; the
    carrier-grade NAT of RFC 6598 on 100.64.0.0/10 when IPv4 runs short.
    *address/dhcp.py* and *cloonix/nat.py* show the side of the home.
  * **The radios of 802.15.4**: 6LoWPAN, Thread and Zigbee, Matter on
    Thread: the radios of the smart home. Linux holds mac802154_hwsim as it
    holds the mac80211_hwsim of the wifi of cloonix: the radios in the
    guests, cloonix the air; wpan-tools to set them, OpenThread for Thread
    and its border router to IPv6. A radio of the map beside the wifi,
    Bluetooth and LoRaWAN.
  * **Trackers**: LoRaWAN, an item for the radio, its spreading factors,
    its airtime and its duty cycle, ChirpStack behind its gateways.
  * **Tor**: a private Tor network made by chutney, directory authorities,
    relays, a client and an onion service in containers: a circuit of three
    hops seen lan by lan, each relay removing one layer of encryption.
  * **CAN**: the bus inside the cars and the copters: SocketCAN of Linux,
    vcan and vxcan, a pair of interfaces across two network namespaces as
    a veth is, can-utils; the cars of *wifi/cnt_v2x.py* with their bus, the
    DroneCAN that ArduPilot speaks to its peripherals. vcan and vxcan are
    modules of the kernel of the host, which a container cannot load: a
    warning as for the modules of the other demos.
  * **Aircraft, further**: tar1090, the map of readsb in a browser,
    behind a web server of the image; the surface position of an
    aircraft on the ground, its own CPR of 90 degrees and its movement;
    the replies of Mode S to an interrogator.
  * **Less used**: Modbus and OPC UA, the protocols of industrial
    control, and an attack on them, for students of security; the Bundle
    Protocol of RFC 9171, the networking of space links that waits for a
    contact, on the passes of a sat; P4 on bmv2, a data plane programmed,
    beside *security/ebpf.py*.


What the items of the tree could do further, by popularity
==========================================================

The fourth medium is in the tree: the *lte* item, *cloonix-lte*, its
chapters in both books and the package *Cellular* of the demos. What it
leaves out is listed at the end of the chapter *lte* of the user book; each
entry below names what it would take.

The lte was compared in December 2026 with two projects of github:
Simu5G 1.8.0, of the University of Pisa and the OMNeT++ team, a simulator
of LTE and NR in C++ on OMNeT++ and INET, under LGPL-3, and Open5GS of
2026-12-03, a core of EPC and 5G in C, under AGPL-3.0. The entries below
say what each holds. Left out: the traffic applications, MEC and CoMP of
Simu5G, the guests running real applications.

  * **The voice, further**: the dedicated bearer of QCI 1 is in the tree,
    *bearer=* of a PDN, RLC UM in *lte_rlc.c*, served first, its packets
    dropped past the delay budget; a demo of a call through the lte, the
    Asterisk of *services/asterisk.py* behind the PDN *ims*, its RTP on the
    bearer in the webshark; the bearer set up by the IMS at each call, a
    P-CSCF and a PCRF over Rx, instead of before by *bearer=*.
  * **A call heard in the Demo panel**: the panel plays the narration clips;
    a recording of a call (MixMonitor, 8 kHz wav) played the same way would
    let the user hear the a2b of *voice_quality.py* clean, at 5% loss, then
    through the jitter buffer.
  * **A ladder of the SIP dialogs in webshark**: the dissectors give the
    Call-ID, the CSeq and the tags of each message, what sngrep draws as a
    ladder in a terminal of the pbx. Webshark draws one for the messages of a
    sat and of an lte, *Sky* of *webshark.html*.
  * **Demos over a geostationary hop**: CUBIC and BBR side by side through
    600 ms of round trip; a performance enhancing proxy, PEPsal, splitting
    tcp at both ends; QUIC 0-RTT against tcp and tls; a voice call through
    the rain fade of *geo_rain.prof*.
  * **IPv6, further**: *ipv6=on* of a PDN gives IPv4v6 and a /64 each,
    *lte_ip6.c*; a PDN of IPv6 alone, the PDN type the UE asks followed by
    the MME; the DNS in IPv6, in the PCO and in the RDNSS of the router
    advertisements; a /56 delegated by DHCPv6 to the modem; the addresses
    of the PGW and of its pool as keys, *ip6=* and *pool6=*.
  * **Carrier aggregation**: one carrier per cell; a UE served by a primary
    cell and secondary cells at once, as on commercial networks.
  * **Bearers and their QoS, further**: one dedicated bearer a UE, the one
    of its PDN, as Simu5G holds several, each its TFT and its LCID; the
    guaranteed bit rate held by the cell, an admission; *bearer=off*
    ending it at once, a deactivate EPS bearer context request in an E-RAB
    release, not at the next attach.
  * **Sectors, further**: *az=* and *tilt=* of a cell give the
    horizontal and the vertical pattern of TR 36.814, three cells at one
    place the sectors of a site; the three sectors of a site in one key;
    the height of the mast as a key.
  * **Sidelink**: the PC5 of LTE-V2X, the cars of *wifi/cnt_v2x.py*
    talking over the cellular radio without a cell; D2D in Simu5G.
  * **RRC re-establishment**: after a radio link failure a UE returns to
    idle and connects again, *rlf* in the events; the re-establishment of
    TS 36.331 under T311 keeps its context, as Simu5G does.
  * **A profile from a measured link**: the delays, the losses and the
    attenuations recorded on a real link, written as a profile and replayed.
  * **switching/ovn.py in the ovs toy**: the toy carries only *ovs_demo/*;
    the OVN demo of the bundle would bring *ovn_trixie* merged beside
    *ovs_trixie*, as the strongSwan toy merges *libreswan_trixie*.
  * **Asterisk 24**: the LTS of October 2026 replaces 22 at its first
    point release, a version and a sha256 in *get_sources.sh*.
  * **os-ken on Open vSwitch 3**: the *vsctl* of os-ken, 3.0.1 to 4.1.0,
    calls *ovs.db.idl._uuid_to_row*, gone from the python of Open vSwitch
    3; *rest_qos* of the toy puts it back. A fix sent to os-ken would let
    the toy drop it.
  * **The encodings of the standard**: the RRC, S1AP and X2AP in ASN.1
    PER, read by the dissectors of wireshark instead of *packet-lte.c*.
    Open5GS holds S1AP made by asn1c, *lib/asn1c/s1ap* and its common
    part: 253k lines, 1.2 MB of code and tables, the lte 213 KB, both
    compiled with -Os; its allocator is *ogs_malloc*, one header stubs it.
    Its tests hold the S1AP of an eNodeB, *tests/common/s1ap-build.c*.
    srsRAN 4G holds the RRC, in C++ under AGPL-3.0, *lib/src/asn1/rrc.cc*;
    X2AP is in neither. An encoder written for the eleven S1 messages of
    *lte.h* and the S1 Setup keeps the lte small, the asn1c of Open5GS
    checking its bytes in *debug/*.
  * **Open5GS as a check, further**: *debug/check_nas.py* gives every NAS
    message of the capture of the selftest to the NAS decoder of Open5GS
    built in ~/open5gs by *open5gs_nas.sh*; its S1AP decoder the same once
    the encodings above are in; the values of the fields checked too, the
    QCI and the ports of a TFT among them.
  * **A core of Open5GS behind the cells**: the MME, the SGW and the HSS of
    Open5GS in a guest, the cells reaching it on a lan of S1 instead of the
    core inside *cloonix-lte*: S1AP in the encoding above over an SCTP
    of the lte, its lans carrying frames it builds as the ARP and DHCP of
    the modem; GTP-U over UDP; an lte with its own core off. The packages
    of Open5GS come from its repository of the openSUSE build service, the
    MongoDB of its HSS from mongodb.org: not from trixie, so not by the
    *needs* of a toy. A UE is added by *open5gs-dbctl add <imsi> <k> <opc>*
    with its *imsi=*, *k=* and *opc=*; the network of Open5GS is 999/70 by
    default, that of the lte 001/01. An attach accepted by Open5GS checks
    the NAS and the S1AP of the lte.


The speeds: what bounds each path
=================================

A number alone, *since 146*, *the runs of 173*, is that of a state of the
tree, one for each handover, all of them of version 102 and of December 2026.

*testbigflows.py* writes under each maximum the cpu of every process and
thread while it was measured (*debug/flowprof.py*, also alone:
*./flowprof.py 10*), and a LOW line beside the figures of a usual run. What
bounds each path, in the runs of 173, in a machine of 4 cpus; the rates are
in the chapter *The speed of a net* of the user book::

    a lan of two cnt      no thread: the kernel of the host, its softirq
    a2b, tcp              two of its threads, 95 and 97% of a cpu
    a2b, small frames     its one thread that has the flow, 94%
    c2c, one thread then  one of its threads, 100%, the next 44%
    nat, from a cnt       the engine, 97 to 100%
    nat, to a cnt         no thread, its four backs at 48%
    udp sent by a kvm     its vcpu, 98 and 99%, one datagram after the other
    udp to a kvm          its vcpu, 99%
    air of two kvm, udp   the two vcpus of the sender, 99%
    air of two kvm, tcp   no thread; 0.9 Gbit/s there, 1.2 its usual

The c2c of those runs has one thread a direction, and so it is again since 181: every other way was slower on the
machines of the author, the table below says it.

**The udp of an air toward a kvm** had 200 Mbit/s until 182. In the run of 183: 1732 from a container, 1023 between two kvm,
where the two vcpus of the sender are the bound. The loop of *channel.c* leaves a file descriptor alone until its next beat,
5 ms, when its callback answers 0 eleven times, and the links that carry the frames of a kvm between doorways and the medium
answered 0 always: a callback answers what it has read.

**The delay of an air under tcp**, 10 to 14 ms, comes from the kernel: mac80211 lets each tcp have 8 ms of its rate on
the way (*tx_sk_pacing_shift* 7), as for a true radio, and they wait to be read by the medium. That is read in the source of
linux, not measured apart.


What was tried, and what became of it
=====================================

The figures of 174 to 187 are of a sandbox of two cpus, but where the
machines of the author are named: good for a ratio of the cpu a frame costs, not for a rate, nor for what depends on
one thread waking another. There the c2c misled three times.

.. list-table::
   :header-rows: 1
   :widths: 34 52 14

   * - tried
     - measured
     - kept
   * - vhost looks for the next datagram before it sleeps, 50 us on the queue of sending of a kvm, 10 us on
       the one of receiving (VHOST_SET_VRING_BUSYLOOP_TIMEOUT of *v_net.c*)
     - with 0 on receiving, 968 Mbit/s of udp from a container to a kvm instead of 2900; with 50, 360 to 460
       between two kvm instead of 890. One tcp to the nat pays for it: 16 to 18.8 Gbit/s instead of 20
     - yes
   * - the datagrams that wait leave an a2b or a c2c in one write, as the segments of a tcp do
       (*tap_join_tx*, 174)
     - a2b 0.85 then 1.8 Gbit/s, c2c 0.44 then 1.05
     - yes
   * - the c2c otherwise than with one socket and a thread a direction: up to four threads each way (175); one that
       only reads the socket, the others write (176); 19 sockets of one port, *SO_REUSEPORT*, each its frames by their
       number (177); what the reader holds while others write waits for what comes behind it (177)
     - in the sandbox each looked better, 5 to 50 % less of cpu or of datagrams lost. On the machines of the author, 4
       cpus: tcp 9.4 to 9.6 Gbit/s with the way of 174, then 6.5 to 8.5, once 9.8 in a toy; udp 4.4 to 4.6, then 2.6
       to 3.9; 64 byte frames 521000 to 554000 a second, then 155000 to 442000. Those that write spent 50 to 64 % of
       their time waiting for their turn, the one of 174 none. Back to it in 181, 300 lines less
     - no
   * - a tx status that hwsim refuses because it comes first, sent again once every cpu had left the kernel (176)
     - the whole air stopped 40 ms each time: tcp between two containers 1500 then 37 to 55 Mbit/s. Since 178 it goes
       again after 10 us, 20, 40 and so on, for an eighth of the time at most, and one with 32 frames of its radio
       behind it is left at once: hwsim keeps 100 frames with no status, and a tcp has more on their way
     - no
   * - a frame and its virtio header in one read and one write of the tap (*tap_big.c*, 176)
     - cpu a frame: a2b udp 1441 then 1358 ns, c2c udp 993 then 880, c2c 64 bytes 2056 then 1747
     - yes
   * - the large segments of tcp left whole in an a2b that has a delay and nothing else (176)
     - 1011 then 808 ns of cpu a kB with four flows
     - yes
   * - the words of the serial line and the addresses of the pci left in the coalesced ring of kvm (176)
     - 600 then 490 exits in the start of a played guest; with it, guests of a nested, emulated kvm started again by
       themselves (2 boots of 5), none of 5 without it: too few to be sure of the cause, for a gain nobody would see
     - no
   * - the callbacks of the links of an air and of a Bluetooth answer what they read, no more 0 (183)
     - 1500 frames one after the other through the medium, 0.1 ms between two: half of them in more than 3.7 ms, then in
       less than 0.05. No true kvm nor radio in the sandbox: the rate is not measured
     - yes
   * - the frames that an agent gives to the radio of its guest paced, against the bursts (183)
     - the bursts come from the row above: without it nothing left to pace
     - no
   * - the memory of the frames that wait in an a2b kept up to 16 MB, no more 4 (183)
     - a segment of 54 kB through a delay of 5 ms, the memory alone: 15 to 21 then 10 us at 10 Gbit/s, its pages no more
       cleared again; 11 at 2 Gbit/s, before and after. In the run of 181 one took 12 us, in those of 180 about 4
     - yes
   * - what each direction of an a2b, a c2c and a nat writes in cache lines of its own, and its own draw in place of
       *rand()* (183)
     - both directions of an a2b at once, the memory alone: delay 190 then 110 ns a frame, loss 150 then 88, jitter 290
       then 130. One direction alone, and an a2b with nothing set: the same
     - yes
   * - the daemons compiled with *-Os*, or with *-flto* (183)
     - the 13 daemons, installed: 902 kB less with *-Os*, 435 with *-flto*; in the bundle 372 and 124. The cpu a frame
       not measured
     - no
   * - the ring of af_packet on a tap in place of its reads and writes (176)
     - the reader 0 to 15 % less cpu, the sender 5 to 90 % more
     - no
   * - the counters of the threads (*flow_stat.h*, 175)
     - 4 ns a frame
     - yes
   * - a client that waits looked at as soon as the server has served a message, no more at the next beat
       (*ack_look_now()*, 175)
     - plug 93 then 60 ms, del of a nat 88 then 56, add c2c 208 then 93, start of a net 156 then 125, stop
       240 then 148
     - yes
   * - a request put aside until the state it asks for is true, no timer that looks again (*go_when()*), and no
       poll of */proc/net/dev* for a tap (176)
     - in the server, without the client: add of a container 53 to 68 then 10 to 26 ms, unplug of the last of a lan
       33 to 37 then 0.5, del of a plugged nat 35 then 1.1
     - yes
   * - the client without the modules of the site, each module loaded where it serves, the process ended at once (177)
     - as typed, add of a container 46 then 25 ms, a plug 37 then 17, the completion of a net 46 then 21; python alone
       takes 14
     - yes
   * - the list of 20 MB of *dump commands*, which each plug asks first, no more cleared for each (177)
     - 960 then 45 us in the server
     - yes
   * - the base64 of a capture not looked at byte by byte (177)
     - for each Gbit sniffed, doorways 395 then 243 ms of cpu, the client 471 then 303
     - yes
   * - the backdoor of a kvm looked at after 20 ms, not 3 s, and its qemu-ga asked at once, not after 1.1 s (176)
     - a guest up in 2 s was said ready after 4.1 s; what it is now has not been measured
     - yes
   * - the addresses that a program adds up at its start packed (*-z pack-relative-relocs*, 176)
     - webshark 4.7 then 3.6 MB
     - yes
   * - the images extracted by the server itself, *gz.c* and *untar.c*, no more by tar and gzip (179)
     - an image of 87 MB, 11010 files, the same tree: 2.1 then 0.9 s of cpu, 6.3 then 2.5 s in all, the machine busy.
       The bundle has no bash, tar nor gzip any more, nor the libraries they alone asked for
     - yes
   * - the agent and the exec server of the guests one static program, no libc and no loader beside them (179)
     - 2.5 then 1.0 MB, on the disc of a kvm as for a container
     - yes
   * - what webshark uses of glib and of pcre2 written in it, *glib_min.c* and *regex.c*, 2000 lines, the two
       libraries out (179)
     - 2 MB less installed, 0.8 in the bundle; 10 to 25 % less cpu for the same frames; the same rows, trees and filters
       as before on 28 captures and 300000 damaged frames
     - yes
   * - the agent of a container bound from the install, no more copied in each (179)
     - 2.4 MB less written for each, the add of 25 at once 25 to 38 then 23 to 30 ms, medians of a busy machine
     - yes
   * - the exported names (*-rdynamic*) of five programs out: the frames of a crash give their offset, that the debug tables
       name (179)
     - 486 kB less for four of them; the code nobody calls goes too
     - yes
   * - the gate, the stamp and the text of a KERR and of a KOUT written once in each program, no more at each of their
       1900 sites (187)
     - the 16 daemons 4.09 then 2.95 MB, the gui server 428 then 286 kB; 0.44 MB less in the bundle; the memory of two nets
       with one of each item 31.2 then 28.8 MB, with the row on libcrypto. The same lines word for word; the cpu of a frame
       through an a2b the same, four of them by turns
     - yes
   * - the agent without *sscanf*, *syslog* nor the local time of the libc (187)
     - 1030 then 840 kB, twice in the bundle, 0.16 MB less there
     - yes
   * - libssl and libcrypto linked again from their archives with the functions that cloonix calls, *slim_libs* (187)
     - 6.0 then 4.8 MB, 0.35 in the bundle
     - yes
   * - its AES-GCM for the processors with AVX-512 left out of libcrypto (187)
     - 0.7 MB installed, 0.05 in the bundle; who asks for it has to be read in each version of openssl
     - no
   * - libgcc_s the same way, for the six functions that the libc looks for (187)
     - 187 then 47 kB, but the archive hides its functions: none is exported
     - no
   * - webshark without the descriptions of its fields, that no page shows, its branches of an unset variable and the
       tables that unwind its stack, that nothing reads (187)
     - 3.16 then 2.77 MB, 0.13 in the bundle
     - yes
   * - noVNC with only what the screen of a kvm sends and asks (187)
     - 45 then 24 files read by the page, 0.07 MB less in the bundle
     - yes
   * - the clips of the voice repacked with no loss, six frames of 20 ms a packet, the fewest pages (187)
     - 0.09 MB less in the bundle, for 846 files changed
     - no
   * - the socket of the agent of a container just born tried each 10 ms, no more 50, and the first ping it hears
       answered, no more thrown away with what a port of a kvm may have kept (186)
     - add of a container then an ssh into it, as typed: 174 then 97 ms, medians of 90 on a busy machine
     - yes
   * - the eths of a container deleted while its processes end, no more after its namespace (186)
     - del of a container 62 then 56 ms, same medians; the kernel alone takes 15 to 25 of them (*cnt:eths_del*)
     - yes
   * - a lan of two ports learns no mac, a cable (179)
     - 925 then 867 ns of cpu for a frame of 64 bytes, medians of 12 runs in turn; nothing seen with large ones
     - yes
   * - the threads of a2b, c2c and nat look 20 us more before they sleep, when the last wait was short (179)
     - alone, the slowest tenth of the sends 9.5 then 2.1 us, up to 70 % more cpu for the reader; in the flows no gain
       seen, old and new cross each other
     - no
   * - the libm out (181): put in the programs that use it, it calls the private words of the loader (179); so
       *small_math.c*, the 21 functions asked of it, by the x87 of the processor, 200 lines
     - 965 kB less installed, 0.45 MB in the bundle; the results within 2 units of the last place, 94 to 100 % the same bits,
       *debug/math_check.c*; the selftests of the sat, the lte and the bt pass, that of the lte in the same time, and
       the profile of the sat holds none of them
     - yes
   * - the bridges of the lans deleted in one turn go as one group, *IFLA_GROUP* (181)
     - for the kernel 38 ms a bridge, 18 in a group: *del all* of 55 containers on as many lans 2.9 then 1.0 s
     - yes
   * - a tx status still refused after 2.5 ms kept aside, sent again by the turns that come, for 1.3 s (184)
     - on a loaded host the cpu of a guest can be taken for longer than 2.5 ms between the two steps of hwsim. The status
       lost was that of the answer to an association: the access point kept its station out, with no message
     - yes
   * - the toys packed with the filter of xz for the programs of x86, *xz --x86* (183)
     - the bird toy 18.38 then 17.97 MB. The tar of busybox, that of alpine, does not read it: "corrupted data"
     - no
   * - no libcrypto in the programs that cipher nothing, a2b, c2c, nat, sat, lan, snf, bt-air, suid-power: the one function
       of the doors that the io library called is a weak name (183)
     - 0.4 MB of memory less for each; two nets with one of each item 33.6 then 30.6 MB
     - yes
   * - *cloonix cli nemo why pc1 srv* played on random networks of 1 to 3 routers with one fault each, of 36 kinds, the
       lines it proposes typed as they are (183)
     - the machine and the cause named 60 then 95 times of 100, another machine accused 20 then 2, the network repaired by
       its lines alone 31 then 99; half a second when all is well, 1.2 when it is not, as before
     - yes
   * - the gains of a fading made for the UEs that a TTI concerns, no more for all; the bearing of a UE taken once for
       all the beams of a cell (186)
     - 28 UEs with *fading=eva70*: at rest 53 then 2.8 % of a cpu; an nr with *scs=60*: at rest 9.1 then 3.7 %. The same
       numbers to the last bit in the selftests
     - yes
   * - the frames that a sat, an lte or an nr gives to a lan in a beat joined, as those of an a2b (187)
     - cpu of the item for a MB: lte of 140 Mbit/s, tcp 5.0 then 4.6 ms, udp 4.3 then 3.9; sat of 60, udp 6.2 then 5.8. The
       writes 5 to 29 times fewer; what is left is the way to the socket of who receives, that the kernel does in the write
     - yes
   * - the taps of an lte read by its beat while frames cross, no more a wake for each (187)
     - the same lte, udp 3.9 then 3.3 ms of cpu a MB, tcp the same: its frames come together already. No flow is faster,
       the radio sets the rate
     - no
   * - the rows of webshark out of the view not in its page (187)
     - 50 packets more with 5000 rows kept 22 then 2.5 ms of the browser, with 20000 129 then 2.4. Of 5 s of a tcp of 30
       Mbit/s the page had 4600 to 8900 packets at its end, then all of the 14000
     - yes
   * - the constants of a fading kept by band; *pow* not called for *pf=1* (186)
     - no difference seen above that of two runs
     - no
   * - SNOW 3G by tables, *cipher=eea1* of an lte (175)
     - 100 Mbit/s for a UE: 480 % then 5 % of a cpu, so no more than 17 Mbit/s before
     - yes
   * - the client of the same account by the socket of doorways, neither tls nor relay (175)
     - scp of 200 MB: 807 then 578 ms of cpu to a guest, 933 then 704 from it
     - yes
   * - on the unix socket of the net the first frame of the doors signed, no more each one, *DOORS_UNSIGNED* (187)
     - a file of 300 MB: scp to a container 375 then 622 MB/s, from it 351 then 719, by ssh 350 then 719, doorways 280
       to 320 then 92 to 107 ms of cpu; a capture counted by the client, the whole chain, 4.8 then 2.8 ms of cpu a MB
     - yes
   * - *sniff --pcap* reads the socket of the snf itself, no more by the server (187)
     - 6.1 then 1.4 ms of cpu a MB at 1 Gbit/s; at 2 Gbit/s half of the frames in the file, then all
     - yes
   * - the counters of its port asked by a thread of the snf, no more by the loop that takes the frames (187): the
       kernel answers behind its lock of the links, 360 to 420 ms when 32 lans are deleted
     - 900 Mbit/s captured while lans come and go: 50 to 58 then 86 to 94 % of the frames in the file; 5 wakeups a
       second more
     - yes
   * - 8 or 16 MB in place of 4 for a receiver of a capture that is behind (187)
     - same measure: 72 to 87 %, 92 to 96, as with 4: 86 to 94
     - no
   * - the ssh client sends 50 kB a frame, no more 16 (187)
     - 300 MB into a container: 535 then 756 MB/s, 368 then 295 ms of cpu; from it, the same
     - yes
   * - an a2b with a delay sleeps until its next frame is due, 0.25 ms at least, no more a ms at each look (187)
     - the mean of a ping with *delay=5*: 5.6 then 5.3 ms, its shortest the same; 200 Mbit/s of udp in that delay: 2.3
       then 3.1 ms of cpu a MB
     - no
   * - the kernel and the initrd of a kvm copied fewer times before they start (175)
     - 195 then 95 ms from its launch to its kernel, with no guest
     - yes
   * - the offloads of a container off at the end of the lan only (:doc:`bin-switch`)
     - *testbigflows.py* gives both, *cnt lan, offload on* and *off*. On at the two ends, a container receives
       checksums not finished, and an af-packet ips hands them on
     - yes
   * - an a2b that cuts a segment straight into the packet of the far side (175)
     - no difference seen above that of two runs
     - no
   * - io_uring on a tap (175)
     - 6 % of the read alone
     - no
   * - the frames joined by the kernel on the bridge side of the veth of a container (GRO, 146)
     - the lan of two containers from 20 Gbit/s to 8: the queue of a veth that joins holds 256 frames
     - no
   * - the frames of that veth given to a cpu by flow (RPS, 146)
     - no frame out of order any more, but that lan from 16 Gbit/s to between 8 and 14
     - no
