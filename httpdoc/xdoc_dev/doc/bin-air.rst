===================
The air and the map
===================

.. container:: inshort l3

   **The processes.** The medium of the wifi: who carries a frame from a radio
   to another, the radios of a container and of a kvm, the map and what a
   machine tells of its place, the bounds. **Read before:** :doc:`flows`.

.. image:: /svg/flow_air.svg
   :align: center
   :width: 100%

The wifi cards are those of *mac80211_hwsim*. The driver gives each frame sent
to a program, the medium, which decides who hears it. In cloonix the medium is
*suid-power-air*, one process per net, started by suid-power (*air_proc.c*) and
apart from it: suid-power waits for the commands it runs, and a medium stopped
for a second loses the beacons. One that ends is started again, the radios made
before being lost; after three lives in a row under 5 s there is no more wifi in
that net, said in the syslog.


The radios of a container
=========================

suid-power makes a radio of *wlan=* from inside *cloonix_<net>*, so that the
radios of a net are a netgroup of their own, then moves it into its container
as *wlan<n>* (*vwifi_radio_move()*).

The kernel knows the owner of a radio, and that of an access point, by the
number of a netlink port, with no look at the namespace of that port. A program
takes a number made of its pid, and two containers have the same small pids: the
end of a program in one could stop the access point of the other. So the pids of
a container with radios begin at a place of its own (*box_utils_cnf()*,
*ns_last_pid*), and the socket that makes a radio has a port made of no pid.

suid-power registers as the medium of the netgroup of its net
(*HWSIM_CMD_REGISTER*). The order to make a radio goes on a pipe that suid-power
waits on; a delete, an air and a capture go on a second one, whose answers come
back on it::

    radio of sta1 --HWSIM_CMD_FRAME--> the medium (vwifi.c)
       for each radio on the same air:  HWSIM_CMD_FRAME to a cnt radio,
                                        the air link to a kvm radio, with
                                        the signal of the link
       to the sender:                   HWSIM_CMD_TX_INFO_FRAME, acked when
                                        the frame is multicast or reached
                                        its receiver, the counts of the
                                        rates tried written back
       the frame, radiotap pcap:        snf/<air>_0_pcap_sock, its capture

Every radio, that of a kvm too, has the regulatory domain *RADIO_REGDOM* of
*radio_wifi.h*, whatever the country of the host: the usual channels, and those
of the cars at 5.9 GHz.

A frame, or a change of address, from a radio deleted less than 10 s ago was
queued before the delete: dropped without a word. From any other radio unknown
to the net it is a WARNING. A container whose delete has started holds no air any
more, for the main server as for suid-power.


The radios of a kvm
===================

The agent makes them in its guest. At each declaration of the backdoor of a kvm
of *wlan=N* (*wifi_air_kvm_radio*), the main server tells suid-power each radio
and its air, then doorways the radios::

    cloonsuid_air_kvm name=<k> idx=<i> mac=<m+i> air=<air>    to suid-power,
                                    "-" for no air; the radio made the first
                                    time, answered cloonsuid_air_kvm_resp_ok
    kvmwifi_on nb=<N> mac=<m>       to doorways, radio i takes m, last byte
                                    plus i
    cloonsuid_air_kvm_del name=<k>  to suid-power when the kvm dies

Doorways asks the agent until it says on or ko. The agent
(*cloonix_agent/src/wifi.c*, raw generic netlink) loads mac80211_hwsim, tells
udev and networkd to leave the radios alone (*/run/udev/rules.d*,
*/run/systemd/network*), makes *wlan0* to *wlan<N-1>*, and registers as the
medium of the guest. It decides the ack of its own radios, without waiting for
the host. The frames go to the host by doorways, then by the **air link**, a
seqpacket socket *<net dir>/sock/air_link* on which suid-power listens
(*glob_include/air_link.h*)::

    radio i of k1 --HWSIM_CMD_FRAME--> cloonix-agent of k1
       to the host:          header_type_wifi_frame: freq, rate, the flags
                             of the rate, 1 when lost, i, frame
       to the radio:         HWSIM_CMD_TX_INFO_FRAME, acked when the frame
                             is multicast or its receiver is a peer of
                             radio i that the rate chain reached by its snr
    doorways (kvmwifi.c)     AIR_LINK_FRAME k1, the payload as it is
    the medium (vwifi.c)     to every other radio on the air of radio i,
                             cnt or kvm, a kvm one with the index of the
                             radio to give it to
                             the frame, radiotap pcap: snf/<air>_0
    doorways (kvmwifi.c)     AIR_LINK_FRAME k2 j, to the agent of k2
    cloonix-agent of k2 --HWSIM_CMD_FRAME--> radio j of k2

**The frames go in bursts.** A message of the air link holds the records of a
turn of its sender, 64 kB at most: a length on 2 bytes, a type, the name of the
kvm, the payload (*air_link_put()*, *air_link_flush()*). The agent and the medium
read 64 frames at most a wakeup, and give the kernel what a burst makes, frames
and tx statuses, in one netlink datagram (*radio_nl_add()*, *radio_nl_flush()*).
What goes to the host leaves by one write of 32 kB at most, the most a virtio
port takes. Of a flow one way, the agent holds the frames 200 us for those behind, 32 at most (*wifi_looks()*); a tcp or a ping,
which hear answers, never wait. A netlink send that fails loses the messages of its datagram, counted
in a WARNING, *frames and tx statuses to the radios did not go*.

**The peers.** The medium knows the addresses of each radio: its mac, the vifs of
a cnt radio, the senders of the frames of a kvm radio. It tells each kvm radio
the addresses of the others of its air, the fading, and the snr of each link, 255
off the map (*AIR_LINK_PEERS*, relayed as *header_val_wifi_peers*), at each
change. Doorways keeps the last list of each radio, for an agent that comes back.
Until the next list, the agent adds the senders of the frames it is given: a list
that comes late costs no ack.

What may come out of order is waited for. A list before the ask of the switch is
kept for it. The peers of a kvm that doorways does not know yet are kept
(*early_note()*) and given at its add (*kvmwifi_born()*); a name still unknown
after 10 s is a WARNING. An agent restarted answers *wifi_off* and is asked
again; when the server looks for it again (*kvm_order_agent_again()*), the frames of
its radios are dropped for ten seconds, without a warning.

**The state of the radios** is in */run/cloonix_wifi* of the guest, written each
second it changed: the counters of the agent, the bursts of frames it gave the radio and the pauses of 1 to 20 ms
between two frames among them, then per radio its address, its
frequency, the frames sent, lost by the snr or sent to no peer, given and refused,
then its peers with their snr. A refusal is an -EINVAL of hwsim: another channel,
or a receiver it does not know. *wifi_state()* of the demos prints it at a
failure. The medium counts too, in *snf/air.stats* of the net (:doc:`bin-switch`): its reads, its frames, its writes to
the kernel, the tx statuses sent again and the time it waited for them.


What the map decides
====================

The main server holds the machines of the map (*map.c*). *map_cnf* sets a place, a
speed and a heading, or a path; the server tells the medium the place of each
machine at each change, every 100 ms while it moves and every 5 s for all, then the
settings of the airs::

    cloonsuid_air_map id=<n> name=<m> x=<x> y=<y> z=<m> power=<dBm>   or ... off
    cloonsuid_air_env id=<n> air=<a> env=<0..2> fading=<dB>      air "-": none
    cloonsuid_air_show id=<n> air=<a>          its radios and links, | a line
    cloonsuid_air_<what>_resp id=<n> ok [text]   to the client that asked,
                                               id 0 for none, 5 s at most

Between two machines (*glob_include/radio_wifi.c*, compiled in the medium and in
the agent; the places and the path loss are *map_move.c*, shared with the lte and the bt)::

    the signal     the power of the sender less the path loss of the air at their
                   distance, the height counted (spot_metres()); the snr is over
                   -94 dBm
    a unicast      goes down the rate chain of HWSIM_ATTR_TX_INFO, each attempt
                   through or not by the snr of its rate (radio_chain()); the
                   other radios hear it by their own snr
    off the map    heard by all at AIR_SIGNAL

Three rules are there for hwsim. It gives a frame to its medium before it knows that it waits for the status: a status that comes
first is refused, *EINVAL*, and sent again (*hwsim_status_again()*), at once for 2.5 ms, then by the turns that come, for 1.3 s
(*hwsim_status_due()*); */run/cloonix_wifi* counts them. An addba request in the clear leaves with a delayed
block ack policy (*radio_addba_delayed()*), so that its receiver declines it: hwsim
gives no status of a frame of a block ack agreement to the rate control. And a
frame is given to its receiver at a legacy rate, an mcs as the ofdm rate under it
(*radio_rx_rate()*): hwsim drops the index of a high mcs.


Who tells a place, who is told
==============================

::

    cnf <lte> ue<k> at=<m>   the UE follows the machine
    cnf <m> map gps=on       the machine is told its place, as by a GPS
    cnf <m> map follow=on    the machine tells its place, the map follows
    cnf <m> map ais=<mmsi>   a ship, heard by the machines with gps=on
    cnf <m> map adsb=<icao>  an aircraft, heard by the machines with adsb=rx

**A UE at a machine** is a link of *map.c*: the server gives the UE the place, the
speed, the heading, the height and the climb of the machine, as a cnf of llid 0 on
the control link of the lte, when the machine parts by 5 cm from what the UE was
told, and every 5 s. A place given by hand to the UE, or the machine gone, ends the
link (*map_lte_hand()*)::

    a2b_param_config 0 <id> <lte> lte ue<k> x=<m> y=<m> speed=<km/h> heading=<deg> alt=<m> climb=<m/s>
    a2b_param_config_ok 0 <id> <lte>      or _ko 0 <id> <lte> <why>

**gps=on.** Every second *map.c* turns x and y into degrees around *cnf map lat=
lon=* (*move_latlon()*) and writes a GGA and an RMC of NMEA 0183::

    main server   doors_send_command <m> "gps_nmea $GPGGA,...*cs $GPRMC,...*cs"
    doorways      header_type_ctrl header_val_gps, the sentences
    agent         udp 127.0.0.1:10110, "$GPGGA,...*cs\r\n$GPRMC,...*cs\r\n"

**follow=on.** The flight code of a drone sends its GGA and RMC to a port of the
guest; once a second the agent sends the last of each to the server, which places
the machine (*map_gps_from()*). A place by hand ends it. A fix of a machine without
*follow=on*, of a bad checksum or farther than *MAP_MAX_M* is dropped, with a WARNING
once a minute; those of a machine just deleted are a TRACE line::

    agent         udp 127.0.0.1:10111 in, header_type_ctrl header_val_gps_from "$GPRMC,...*cs $GPGGA,...*cs"
    doorways      doors_send_event <m> "gps_from $GPRMC,...*cs $GPGGA,...*cs"
    main server   doorways_mngt.c, map_gps_from(<m>, the sentences)

**A ship.** *gps_tick()* writes its AIS message 1 (*ais_report()*, ITU-R M.1371) every
2 s while it moves, every 10 s when still, and its message 5 (*ais_static()*) every
6 min (*MAP_AIS_STATIC_MS*). They are added as *!AIVDM* after the fix of each machine
with *gps=on* within 40 km (*MAP_AIS_RANGE_M*).

**An aircraft.** Each second *adsb_second()* writes its squitters of downlink format 17:
its position even and odd, in CPR (*cpr_enc()*), its height by steps of 25 ft, its
velocity, its vertical rate, and from time to time its name (*MAP_ADSB_ID_MS*). They go
raw to each machine of *adsb=rx* in the radio horizon of the two (*horizon_m()*); the
agent gives them to tcp 127.0.0.1:30001, connects again each second while nothing
listens, and closes a reader that does not take a second of them at once::

    main server   doors_send_command <m> "gps_nmea $GPGGA,...*cs *8D4840D6...; *8D4840D6...;"
    agent         udp 127.0.0.1:10110 the sentences, tcp 127.0.0.1:30001 "*8D4840D6...;\n"

What goes past a bound waits or is not heard, with a WARNING once a minute:
*MAP_AIS_MAX* ships a second, *MAP_ADSB_MAX* aircraft, 32, a command of
*MAP_NMEA_LEN*, 32768 bytes.


The capture of an air
=====================

*cnf <air> sniff=on* asks it; it lives as long as the air, which is gone with its last
radio. The medium serves *<air>_0_pcap_sock* itself (*pcap_fan.c*, :doc:`flows`) and says
so: *cloonsuid_air_snf air=<a> on=<0|1>*, *cloonsuid_air_snf_resp air=<a> on=<0|1> [why]*.
The client is answered then, *ko* after 10 s. An air asked before its first radio is
served when the radio comes.

Each frame has a radiotap header with its frequency and its signal. The messages of the
cars, ethertype 0x8947, go to *packet-geonw.c*: the headers of GeoNetworking, the area,
BTP, and the header of a CAM or a DENM; the rest of the unaligned PER stays bytes.


The bounds
==========

The medium is never paused: one slow guest would stop every air of the net. A frame
that finds its way full is dropped and counted, one WARNING per ten seconds, five in
the agent::

    cnt radio -> the medium       hwsim keeps a frame until its tx status: a
                                  socket sends no more than its buffer; past
                                  200 frames of a radio hwsim frees the oldest.
                                  The netlink socket of the medium holds 4 MB
                                  (RADIO_MEDIUM_RCVBUF); in a toy, what rmem_max
                                  gives, said when short; the same in the agent
    the medium <-> doorways       the air link, 4 MB of socket buffer a side
                                  (AIR_LINK_BUF), then a queue of 2 MB
                                  (AIR_LINK_QUEUE)
    doorways -> agent of k        the backdoor of k past msg_tx_queue_high()
    agent of k -> doorways        the virtio port past 8 MB (VIRTIO_TX_HIGH)
    the medium -> client, canvas  as for an eth, see A capture of flows

A frame that the agent drops is not acked, and 802.11 sends it again. A drop at
doorways is a frame lost after its ack.


The commands
============

*plug <guest> wlan<i> <air>* moves a radio to an air, any air for any radio:
*cloonsuid_air_cnt* for a cnt, *cloonsuid_air_kvm* for a kvm, answered ok once the
medium has moved it, ko after 3 s for a kvm. A radio moved is no longer acked by those
it left, as a station out of range.

*dump json* carries the airs as *vwif_air* and the capture of each as *vwif_endp*, the
endp_type of an eth (14 eths, 15 ethv). *dump commands* replays the airs that are not
the default ones, *cntwifi* and *kvmwifi*.

The interface of *plug*, *unplug*, *cnf* and *sniff* is an *int num* on the wire: *eth<i>*
is *i*, *wlan<i>* is *WLAN_NUM_BASE + i*, 256 (*glob_common.h*). The main server turns it
into the number after the eths of the guest (*wifi_air_num()*, *wifi_air.c*) and writes it
back as the user gives it (*wifi_air_iface()*). A plain number past the eths of a guest is
a wlan too, as a client of the wire 76 sends it.
