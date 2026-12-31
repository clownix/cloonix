======================
The switching binaries
======================

.. container:: inshort l2

   **The processes.** The switching binaries: the lans and the bridge of
   the kernel, the helpers, the time of an a2b, a profile. **Read before:**
   :doc:`bin-core`.

Everything that touches a packet lives in the namespace *cloonix_<net>*.

.. image:: /svg/helpers.svg
   :align: center
   :width: 100%


The lans
========

A lan is a bridge of the linux kernel, *_b_<lan>*, in the namespace of the net; a name over 12
characters is cut to 4 and a hash (*bridge_of()*), the whole in the alias of the bridge. No program carries its
frames. **cloonix-lan**, one process per net, creates the namespace, lives in it, and makes there what
the main server asks (*lan_drv.c*): a line of text a request on a unix socket, answered by the same line
behind *OK* or *KO*. It speaks to the kernel by rtnetlink (*nl_ask.c* of *glob_include*), so a refusal
comes with the words of the kernel, and runs no other program::

    lan_main.c      the namespace, the requests, the watch of the main server
    lan_bridge.c    the lans, their ports, their spanning tree
    lan_dump.c      the ports and the macs learnt, for dump lans
    port_link.c     the cable of a port, up or cut
    mtu_follow.c    the mtu of a port
    host_link.c     the taps, the phys and the macvlans, taken from the host and
                    given back

The namespace is a file of */var/run/netns*, made as *ip netns add* does, so
that *ip netns exec cloonix_<net>* enters it. *host_link.c* opens a netlink
socket before the process leaves the namespace of the host: a socket speaks for
the namespace it was born in, and a phy or the outer end of a tap is changed by
that one.

A lan is a wire, not a switch with an address, so *lan_bridge.c* gives the bridge::

    forward_delay 0             a port forwards at once, no wait of 15 s
    mcast_snooping 0            a multicast goes to every port, asked for or not
    group_fwd_mask 0xfffc       of each port: lacp, lldp, 802.1x and the others of
                                01:80:c2:00:00:0x cross. The spanning tree of the
                                guests does while the one of the lan is off; pause,
                                01, does not: the kernel refuses it
    an address of its own       random, never the least of those of its ports
    no fdb entry of its ports   the bridge would keep for the machine it is on a frame
                                for the mac of a port, or for its own. The macvlan of a
                                phy has the mac of its one guest: the entry is removed at
                                each plug and each change of that mac. In a toy, a kernel
                                that refuses the removal has it changed (NUD_NOARP)
    fdb_max_learned 8192        the macs a lan keeps, those past it go to all its
                                ports. Looked at each 10 s, a lan that is full
                                is a WARNING, once. Before linux 6.7 no bound
    learning off, two ports     a lan of two ends is a cable: no mac kept, so none at
                                its old place after a tree of the guests has changed.
                                On again with a third port (cable_or_switch())
    isolated                    a port of a tap or of a nat: no frame between two of
                                them, so the host, through a tap, never meets a nat,
                                which is the host itself

*br_netfilter*, which docker loads, gives the frames of every bridge to iptables: at each lan, each
cable and each 10 s, cloonix-lan writes 0 in the three *bridge-nf-call-* of its namespace.

*stp=on*, or *rstp=on*, is the spanning tree of the kernel, 802.1D, with its least times: hello 1 s, max
age 6 s, forward delay 2 s. A port forwards 4 s after its plug, a loop opened is healed in 10 s. At
*stp=off* the bridge goes down and up, so that no port stays blocked.

Three limits come from the kernel:

  * 1024 ports a lan;
  * a mac is learnt once for all the vlans, where a switch learns it per vlan: a machine that bridges two
    vlans of one lan has its macs seen at both places;
  * a multicast is flooded by clones, which keep one stamp: *ptp4l* marks its port FAULTY when a frame
    is stamped twice.

A delete is slow for the kernel, 38 ms a bridge, 18 in a group. So the lans whose delete comes in one turn go as one
group at its end (*lans_leave()*), or before the next request that may name one; each is answered then.

*debug/sub_lan_wire.py* throws each kind of frame in a lan and wants it at the other end, once, as it
left.

*cloonix cli <net> dump lans* shows it all: *lan_dump.c* of cloonix-lan reads the
links and the macs learnt, *lan_dump.c* of the main server gives the ports the
names of their items.


A daemon lost
=============

What the main server does when a process of the net ends unasked::

    cloonix-suid-power   started again. It knows nothing: tell_guests() of suid_power.c
                             gives it the kvms and the containers, cloonsuid_req_known and
                             cloonsuid_box_known, whose pid it takes when it is in the
                             cgroup of that container. A create or a cap asked of the one
                             lost is refused, a delete is asked again. The wlans of the
                             containers are gone. Three lives under 5 s: the net stops
    cloonix-doorways     started again, the guests told to it; the ssh in progress are cut
    cloonix-gui-server   started again, the page of a browser comes back by itself
    cloonix-snf          started again, its clients told
    a nat, an a2b, ...   its item goes, a KERR says so
    cloonix-lan          the net stops: no lan works without it
    cloonix-proxymous    the net stops: it holds the peers of the c2c and the web port
    the main server      each program sees its link close and ends; suid-power unmakes the
                             containers before

The next start cleans what a net killed whole has left, *box_utils_net_left()*
of suid-power: its containers by their cgroup, the files of their namespaces,
their mounts, its directory.

A process that ends closes its link, so a silence is not an end: a main server
stopped for a minute is waited for by the helpers, by proxymous and by
suid-power, a warning said each 20 s; cloonix-lan alone judges that it turns
in a loop (:doc:`bin-core`). A suid-power that does not answer is
waited for by the main server, a warning each 100 s. A doorways silent for
25 s is started again, it holds nothing but the ssh in progress.
*debug/sub_daemon_lost.py* kills or stops them one after the other.


The helpers
===========

All are started by suid-power, none is setuid. Their control link, their watchdog and their stop are
*ctrl_link.c*, in :doc:`flows`. A path found at the start of one means that the holder before it was
killed: it is erased with a warning::

    cloonix-lan    one per net: the lans, above
    cloonix-snf    one per sniffed interface: port_ring.c reads the frames of the
                       port, both ways, pcap_fan.c of the io library gives them
                       to the subscribers of the capture; eventfull.c, a thread
                       of its own, asks the kernel the counters of the port
    cloonix-a2b    the impairment: rxtx.c the threads of a direction, from one tap
                       to the other, circle.c its delay ring, replace.c the
                       address rewrite, sched.c the rate, the loss and its bursts,
                       the delay, the jitter, the frames and the grant of each
                       direction, profile.c the profiles and the DVB-S2 table;
                       the ring of 65535 frames a direction is the bound, a
                       KERR when it drops
    cloonix-sat    the satellite system of a sat, built from sat: a tap
                       per attachment, gateways then terminals; its page is "The
                       sat helper"
    cloonix-lte    the cellular network of an lte, built from lte: a tap
                       per attachment, PDNs then UEs; its page is "The lte helper"
    cloonix-c2c    a lan carried over udp: udp.c, rxtx.c, packet_arp_mangle.c
    cloonix-nat    the nat item: the tcp of the kernel in a namespace of its
                       own, udp, ping, arp, dhcp and ndp
    cloonix-bt-air the Bluetooth air of a bt: the controller of each kvm on it,
                       bt_hci.c, bt_ll.c, and the radio between them, bt_run.c

The capture
-----------

*port_ring.c* opens a packet ring on the port itself, as tcpdump does: a cable not plugged is captured
too. The frame is copied when it passes, for a guest may rewrite it in place. The ring gives the large
segment of a guest whole, its checksum not summed, its vlan tag aside; the snf makes of it the frames of
the cable (*tap_cut_head* of *tap_big.c*), behind vlan tags or mpls labels, in an ip, an srv6, a gre, a
vxlan or a geneve. A segment it cannot cut is shown whole, with a WARNING. The kernel gives a packet
socket neither the sctp left to the offload nor the ufo of an old guest: *intf_sctp_whole* and
*host_ufo=off* take them off. *debug/sub_snf_cut.py* compares the captures of the two ends of a cable.


The taps
--------

The a2b, sat, lte, c2c and nat read and write their taps by the *t_tap* of *intf_flags.c*:
*tap_open_vnet* opens one in the namespace of the net while root is still there, its queue 4096 frames, 16384 for a nat;
*tap_watch* gives it to the loop, *TAP_BURST* (64) frames a turn at most. A beat of the loop says what
went wrong: the frames refused, those that the kernel dropped, and a tap gone, which stops the helper.

**Large segments.** A sat, an lte and an nr read frames of 1500 bytes at most, *tap_open_frames*; those that leave in a
beat are joined, as below. The a2b, c2c and nat open theirs by *tap_open_ways* of *tap_big.c*, a queue a thread: the
tcp of a guest comes up to 64 kB in one read, with the size at which to cut it (IFF_VNET_HDR, TUNSETOFFLOAD),
and since linux 6.2 a udp too. Three things are made of it::

    tap_tx_big                  writes a segment as it came: an a2b with nothing set, or a
                                delay alone, which holds it whole
    tap_cut_start tap_cut_next  cut it in the frames the kernel would have made: the
                                wire of a c2c, an a2b that draws a fate for each frame, by
                                a rate, a loss, a jitter, an address changed
    tap_join_tx                 the reverse: consecutive segments of one tcp, or the
                                datagrams of one udp, leave in one write. It joins only
                                what cut again gives the same frames; the order never
                                changes

No machine receives a frame above the mtu that is not made for it. The port of a container has no
checksum offload (*eth_delivery()* of *cnt_eths.c*): the kernel finishes and cuts there what goes to the
container, whose own end keeps the offloads. A kvm added with no agent takes finished frames only
(*plain* of its line). *debug/fuzz/fuzz.sh big* holds the rules of the cut and of the join.

**The mtu of a port.** A machine sets its mtu itself, and a lan drops what is over the mtu of the port it
sends to. The taps have 9216 (*LAN_MTU_MAX*) from their birth. The port of a container cannot: the kernel
refuses an xdp program on the eth of a container when the mtu of the port is over some 3500 bytes. So
that port follows: cloonix-lan listens to the links of all the namespaces that share a veth with its own
(*NETLINK_LISTEN_ALL_NSID*) and gives it the mtu that its other end just took, 1500 at least
(*mtu_follow.c*). A tap of the host follows the same way. *debug/sub_jumbo.py* holds it.


The threads of an a2b and of a c2c
----------------------------------

An a2b has up to four threads per direction, as many as cpus (*ways_lanes()* of *ways.c*), each its queue of
a tap. The kernel keeps a flow on one queue, so a flow is of one thread and its frames keep their order.

In an a2b (*direction()* of *rxtx.c*) a thread reads its queue of one tap and writes the same queue of the
other. The state of a direction belongs to the thread that has its lock (*turn()*):

  * with nothing set, the lock is left at once and the threads carry their flows side by side;
  * with a setting, the first thread that comes owns the direction and reads all its queues, the others sleep until
    nothing is set any more: the delay, the rate and the loss are those of the direction, whatever the flows. A frame
    leaves by the queue of the number of the one it came by: a tap gives a flow back by the queue it was last written
    by, and a flow that changes of queue loses its order, the frames of the old queue behind those of the new one.

A c2c has one thread a direction, a queue of its tap and one udp socket (*rxtx.c*), so the frames leave as they came:

  * *to_peer()* reads the tap, cuts, numbers the frames and fills a burst, 64 datagrams at most (*BURST_NB* of *udp.c*), in
    runs of one size.
  * *from_peer()* reads the socket, a run of datagrams at a time, and writes what it holds at once: it copies nothing and
    wakes nobody. What more threads or more sockets gave is in :doc:`todo`: less, on a true machine.

The c2c forces the buffers of its socket to 4 MB, the only thing it keeps *CAP_NET_ADMIN* for, then leaves it; in a toy
they have what the kernel gives anybody. *udp_dropped* and *rcvbuf*, on the line *all* of *c2c/<name>.stats*, are those of
the socket.

A send that finds no room waits 20 ms at most, then drops the rest of its turn, with a count.

The loop of a c2c keeps the pair of proxymous, the probes and the opening of the udp socket.

The loop of a helper keeps its control link: a setting is changed between *ways_lock* and *ways_unlock*,
all the threads out of their turn. A thread never logs: it counts, and a beat of the loop says it each
second (*thread_say* of *ways.c*).


The counters
------------

Each thread that carries frames counts for itself (*flow_stat.h* of *glob_include*), and the loop writes a
line for each, every second that frames passed, in a file of the net that goes with its item::

    a2b/<name>.stats         A2B<n> B2A<n>; all: the frames that waited at each look, the lost ones
      of a sat               sat; all: the BBFrames, the frames heard, lost, waiting
      of an lte or an nr     lte or nr; all: the slots, the blocks, those lost, what waits, the
                             beats that came late
    c2c/<name>.stats         to from; all: udp_dropped rcvbuf
    nat_m/<name>.stats       nat-engine nat-back<n> nat-relay; all: the tcp, the udp, a side full
    snf/<name>_<eth>.stats   snf
    snf/air.stats            air, the medium of the wifi; all: the tx statuses sent again or left,
                             the us waited for them, the frames read too late

    cpu_ms                        of the thread
    turns empty sleeps preempted  its turns, those with nothing read, the times it left the cpu
    reads in bytes                the reads, their frames, their bytes
    big cut                       the large segments read, those cut in frames
    writes out full               the writes, their frames, those refused or a queue found full
    wait_ns read_ns work_ns       where its time went, taken one turn in 64
    lock_ns write_ns

They cost 4 ns a frame. A *cloonix-kvm* has its own, *sock/vm<id>_stats* (:doc:`bin-guest`); proxymous writes its
own in */dev/shm/cloonix_<net>/proxymous.relay*, doorways in *log/doorways.relay*: the bytes each way of the two ports
and of the guests, the times a reader was stopped because the other side was behind, and for how long.
*debug/flowprof.py* reads them all. *testbigflows.py* prints under each flow what it says, and by hand, with a
flow running, ten seconds of the whole machine::

    ./flowprof.py 10

A thread near 100% of a cpu is the bound of the flow. *debug/sub_flow_stats.py* holds the counters against the
pings that cross them.


Test points
-----------

A test point is a place of a program where a measure is read. Each program with the common loop counts what it does
by name: how many times, the time it took, the longest (*points.h* of *glob_include*). It is always on: a clock read
before and after, and a file written each second that something moved::

    log/server.points  log/suid_power.points  log/doorways.points
    sock/lan.points    sock/gui_server.points
    a2b/ nat_m/ c2c/ snf/        <name>.points, beside the .stats of the item
    /dev/shm/cloonix_<net>/proxymous.points

    process cpu_ms 412 reads 9120 ... sleeps 8120 preempted 31 rss_kb 4576
    msg:cnt_add nb 12 us 3456 max_us 789

The loop counts by itself its timers, its channels and the messages it serves. The rest is one line of C where the
work is done::

    timer:<file.c>:<function>    a timer
    read:<channel> write:<channel>   a channel; what it serves is in it
    msg:<message>                a message served
    queue:<channel>              the most bytes that waited in it; in a radio, the packets
    bytes:<type>                 what the canvas sends to its pages
    cli:<verb> cli:ko_<verb>     from a request to its ok, or to its refusal
    cnt:<step> net:<step>        the steps of a container, of the start of a net
    held:ctrl                    a request that waited behind others in suid_power
    wait:stats                   the snf: the kernel, asked for the counters of its port, behind its lock
                                 of the links
    tick:late                    a radio: how late its tick comes, past 1 ms
    tick64:<part>                a radio: where the time of a tick goes, taken one tick in 64
    canvas:topology              the topology made again for the pages
    boot:<step> exit:sampled chain:<queue>   of a kvm, from its own counters

A container is made by a child of *suid_power*, that writes the time of its steps in a page it shares with the loop: *fork*,
*left* (what a previous one left), *dirs*, *root* (its mounts), *box* (*cloonix-box*, its namespaces), *netns*, *eths*, then
*radios*, *program* (its first program runs: the ok), *agent* (from the ok to the first answer of its agent). It ends by
*radios_del*, *end* (its processes), *cgroup*, *umount*, *files*, *eths_del*, what is left to wait of the kernel for its eths.

*debug/points.py* reads them all, with the *.stats*, the *.relay* and the counters of a *cloonix-kvm*, on the bundle and
on toys::

    ./points.py                  since the start of each program
    ./points.py 10               over ten seconds

**In a run of tests** *steps.sh* starts it beside the steps. It looks each second, since the files of an item go with it.
At the end of *results_outputs.log*, after the duration of the steps, comes the table *TEST POINTS*:

- for each program, the ones that took the most cpu first, its ten dearest points: how many times, the mean, the sum,
  the longest and the step where it was;
- the ten longest that held a loop: all that a loop serves waited behind;
- the ten longest waits: a command as its user feels it (*cmd:* of the *client*, timed in *testitall.py*), a request, a
  container that starts;
- the memory of each program at the end, the number of files of the bundle and their size;
- *DEARER*, *BIGGER*, *GROWN*.

*/tmp/points_<suite>.txt*, which comes back with the rest, has every point and the size of each file of the bundle.

A mean, the memory of a program and the size of a file are kept from run to run in *points_<suite>.hist*
(:doc:`autotest`). *DEARER* is a mean past its usual, the median of the last ten runs, by half and by two and a half
times its usual spread, used 20 times at least, and that cost 0.1 s in the run. When the whole machine is slower, the
usual is taken as much longer. *BIGGER* is a program that holds a quarter more memory than usual, and 2 MB. *GROWN* is a
file a tenth bigger than the run before, and 20 kB.

A time measured by a loop is not a cpu: it counts the moments where the kernel ran something else. *tick:late*, *wait:stats*, *cli*,
*cnt* and *cmd* are waits, their sum is that of requests side by side.

**To add one**, where the loop runs, not in a thread that carries frames (*flow_stat.h* is for those)::

    uint64_t t0 = point_now();
    ...
    point_note("cnt", "netns", point_now() - t0);

The kind says what it is: a new kind of wait goes in *WAITS* of *points.py*, what is no time in *SIZES*. The name is one of a
few words, never that of an item: a program keeps a bounded number of names, what comes after is *others*. *debug/sub_points.py* checks
it, and that what is counted is told.


cloonix-nat
-----------

The path of a tcp is in :doc:`flows`. The threads::

    the loop     the control link, and the link to proxymous
    the engine   nat_engine.c: reads the tap of the lan, does all but the bytes of a tcp
    the back     as many as cpus, 4 at most (NAT_BACK_MAX): give to the lan what the tcp
                 of the kernel sends to the guests. Each has its queue of the inner tap,
                 and copies a flow under the lock of nat_tcp.c
    the relay    nat_relay.c: moves the bytes

One file a subject:

  * *nat_pkt.c*: a frame read and checked once, the headers written back.
  * *nat_lan.c*: the machines of the lan and their macs, arp, dhcp, the router advertisement,
    dhcpv6. It answers for 10.117.0.1, its router address and the /64 of the host only, never for an
    address that a machine tests or has, and takes only the frames sent to its mac.
  * *nat_tcp.c*: the tcp given to the kernel, and back. *is_shut()* refuses to a guest, at any address
    of the host, the two ports of the nets of *cloonix.cfg* whose password is the shipped one.
  * *nat_udp.c*: one socket of the host for each address and port of a guest, so that a peer met
    through another one can answer. Datagrams of one size go in one send (UDP_SEGMENT, UDP_GRO), and to
    a kvm as one frame from linux 6.2. Those over the mtu go in fragments; those that a guest cuts are
    not taken, said once a minute.
  * *nat_icmp.c*: the pings, by the ping sockets of the host; where its *ping_group_range* forbids them
    a KERR says it, and the guests ping the nat only. An icmp error got for an udp goes to the guest.
  * *nat_host.c*: the sockets asked of proxymous, the published ports, the nameservers of the host, asked each
    10 s. *host_dns()*: a guest keeps for ever the one that the dhcp gave it; when the host has another, what goes
    to the port 53 of the former goes to it, by a socket of its own.

The line *all* of its counters has what is of no thread: the times a side did not take what was for it
(*host_full*, *guest_full*), the segments sent again, the datagrams, the frames lost.
*debug/fuzz/fuzz.sh nat* gives the engine frames of all kinds, damaged.


The time of an a2b
==================

*sched.c* gives a packet its due time when it arrives (*frame_in* of *rxtx.c*):

  1. *sched_can_enqueue* draws the loss.
  2. *sched_release_usec* adds the wait for a grant (*damams*), the jitter and the delay in force;
     *circle_put* stores that time, in a ring in order: a packet never passes the one before it.
  3. *sched_mngt*, each ms while frames wait and at each arrival, adds the tokens of the rate, holds
     everything during a silent period or until the next frame starts (*framems*), then writes every head
     whose time has come while the tokens allow. A direction with nothing set and nothing waiting is
     *sched_clean*: its frames go straight.

With *reorder=1* a head not due yet is held aside (*circle_hold*), sorted by due time, 4096 frames at
most, a KERR past them: the packets behind it leave at their own time. *refresh* sets what is in force,
the *cnf* values or those of the profile at that instant. All of a direction is in its *t_side*::

    cnf_*          what cnf set, delay in usec, rate in bytes/s, tokens in millibytes
    loss delay ... in force: the profile where it names the key, else cnf_*
    ge_*           the bursts: lost and clear stretches drawn around their means
    dama_*         the time of the pending grant, and when it lapses
    frame_idx      the frame of the last pass that sent

A profile with *rate=* or *gain=* sizes the queue for its highest rate with
the formula of *rate=*, *qsize_of*; a rate of 0 there empties the bucket,
*bsize* 0, so nothing leaves. The queue is two frames of 1518 bytes at
least, the bucket one.


A profile
=========

.. image:: /svg/flow_profile.svg
   :align: center
   :width: 100%

*profile.c* keeps per direction one array of points per key, *delay*, *rate*, *loss*, *gain*, sorted by
time, and a cursor per key that moves with the clock. *gain* becomes a rate at each look, through the
modcods of EN 302 307 table 13, *g_modcod*. A profile is parsed whole before it replaces the one in place:
a refusal changes nothing.

The clock of a net is the *epoch* that the main server adds to the message (*profile_epoch* of *a2b.c*),
kept while any a2b has a profile. All read the same monotonic clock of the host, so *(now - epoch) %
period* is the same instant of the scenario for all of them.

The bounds, *glob_common.h*::

    MAX_A2B_PROFILE_LEN   40000   the text, comments cut by the client or the page
    MAX_A2B_CNF_LEN       40300   the cmd of an a2b_cnf that carries one
    MAX_A2B_PROFILE_NAME  160     the name, a line of dump commands holding it
    MAX_RPC_MSG_LEN       50000   the sigdiag line to the a2b, the text within it

A ko of the a2b carries its reason after the name, *a2b_param_config_ko
<llid> <tid> <a2b> <why>*, and the main server sends *cnf <a2b> refused:
<why>*: the line of a profile, or the range of a value.

