===========================
The logic behind the verbs
===========================

.. container:: inshort l1

   **The way in.** What the server does behind each verb: cnf read from its
   keys, plug and unplug, sniff armed before it opens, dump commands, a cable
   cut. **Read before:** :doc:`client-paths`.

The command line of the user book is written in *cloonix/cloonix_client.py*; what it
sends is one json message of *json_interface.c* per request, the same the
canvas sends. This chapter is where each rule of the command line lives.

.. image:: /svg/interface_logic.svg
   :align: center
   :width: 100%


cnf: the kind read from the keys
================================

*build_cnf()* turns *cnf <name> [<interface>|A2B|B2A] key=value* into one message. No two kinds of object share a key
(*CNF_KEYS*), so the name does not need its kind. A line whose keys are all of a sat (*SAT_KEYS*) is a sat_cnf; one that
names *enb<k>*, *pdn<k>* or *ue<k>*, or whose keys are all of an lte or an nr (*LTE_KEYS*, *NR_KEYS*), an lte_cnf; *show* goes as a sat_cnf,
which the server takes to the item of that name::

    sniff=           snf_add            any interface, any air
    x= y=            item_pos           any item of the canvas
    angle=           item_poseth        an interface of any item
    link=            link_cnf           eth<i> of a cnt or a kvm, up=<0|1>
    note=            item_note          any item, the rest of the line (build_note)
    A2B|B2A ...      a2b_cnf            dir=<0|1> cmd=<name> val=<n>
    <sat key>= show  sat_cnf            [gw<k>|st<k>] <key>=<value> ..., a file
                                        of fade_up, fade_down or delay after
                                        its line (sat_cmd)
    <lte key>=       lte_cnf            [enb<k>|pdn<k>|ue<k>] <key>=<value> ...,
                                        the file of path= after its line
                                        (lte_cmd); those of an nr, and tx= of
                                        a kvm on a bt
    map ...          map_cnf            the place of a machine, lat= lon= of the
    env= fading= bt=                    map itself; an air; the bt of a kvm
    publish=         nat_cnf            publish=<ports>
    cpu= ram=        cnt_cnf            the keys given only
    stp=             lan_cnf            stp=on|off
    mac_mangle=      c2c_cnf            mac_mangle=<mac>

A cap not named keeps its value: *cnt_limit()* starts from the caps in
force (*lim_cpu*, *lim_ram* of *t_cnt*) and overwrites the ones named.


plug, unplug: the cable read first
==================================

*cable_first()* asks *list_commands_req* on the connection of the request,
answered at once, and reads the lan of the interface in the *plug* lines
(*lan_of()*); a wlan without a line is on the air of its kind, *cntwifi* or
*kvmwifi*:

* an *unplug* without a lan gets the lan it is on;
* a *plug* onto the lan it is on answers 0 and says so;
* a *plug* of two items, *plug pc1 r1 eth0*, is a cable between them
  (*join()*): on the lan that one of them has already, else on one named
  after them, *pc1-r1* (*link_name()*); an item with no interface named
  gives its first free one;
* a *plug* of an eth cabled elsewhere is an unplug then a plug; a plug
  refused there puts the eth back where it was. A wlan changes air in one
  move of *wifi_air.c*.

*cable()* asks again, every half second within the ack budget, a plug or
an unplug refused because another client cabled the interface meanwhile,
*is already cabled*, or because the request ahead of it on that item *did not
end in* the wait of the server.

A message given with *rpc* is sent as it is, without this reading.
*cfg_name_is_iface()* refuses a lan or an air named *eth<i>*, *wlan<i>*,
*A* or *B*, so the word after a name is read one way only.


sniff: armed before it opens
============================

*cnf <guest> wlan<i> sniff=* is sent for the air of that radio, read from
*dump commands* the same way, and says so on stderr.

*do_sniff()* reads *dump commands* first: an interface without its
*cnf <name> <itf> sniff=on* line is armed with *snf_add* before the
*pcap_open*, so a nominal sniff is never refused by the server. A wlan is
replaced by its air. The refusal texts of *pcap_relay.c* stay the fallback
of a request from elsewhere.


dump commands: every setting replayed
=====================================

*list_commands.c* writes the adds, the plugs, the sniffs, the settings and
the places of the canvas, in an order where each line finds what it needs.
A c2c is written by the net whose *local_is_master* is set; the far net
writes the same line behind a *#*, so one replay makes one cable. Where each
setting is recorded:

======================  ===================================================
setting                 recorded in
======================  ===================================================
nat ports               *ports* of *t_nat*, on the add line
a2b settings            *cnf_set*, *cnf_val*, *cnf_repsrc*, *cnf_repdst* of
                        *t_a2b*, on the ok of the a2b process
cnt caps                *lim_cpu*, *lim_ram* of *t_cnt*, on the ok of
                        suid_power
stp                     *stp* of the lan in *lan_to_name.c*, on the ok of
                        cloonix-lan
mac_mangle              *c2c_chainlan.c*, *c2c_chainlan_mac_mangle()*
cable cut               *link_down* of the *t_eth_table* of the cnt or kvm,
                        on the ok of cloonix-lan or of cloonix-kvm
sniff of an item        its *endp_type*, *snf_sniffed()*
capture of an air       *wifi_air.c*, gone with the air
places                  *layout_store.c*
======================  ===================================================

A setting is recorded when the process that holds it answers ok, never on
the request: *dump commands* says what is in force.


link: a cable cut
=================

*recv_link_cnf()* of *recv_from_client.c* takes *cnf <name> eth<i>
link=down|up*, *link_cnf {name, num, up}*, for an eth of a cnt or a kvm;
an eth not up yet is waited for as a sniff is (*eth_wait()*). The state
asked being the state already, the ok says *already*.

A cnt: *msg_eth_link()* sends *vhost_link* to cloonix-lan, which sets the
veth on its side down: the end in the container loses its carrier.
*port_link.c* keeps the cut interfaces in *g_cut* (512 at most, a WARNING
past), so a plug or a sniff, which set an interface up, leaves a cut one
down; the birth of an interface (*vhost_up*) forgets it, its name
perhaps of a gone one. The answer of cloonix-lan is waited for as that of
*stp*, 5 s (*msg.c*). A kvm: *kvm_order_link()* of *kvm_order.c* sends
*link <i> down* on the order socket of its *cloonix-kvm*, which takes
the carrier from the virtio-net and stops its vhost: nothing crosses.

On the ok, *link_down* of the *t_eth_table* is set: *dump json* carries it
(*link_down* of each eth, wire 84), *dump commands* writes its *cnf ...
link=down*, and the topology of the canvas its *down* list, a cut cable
drawn dashed and red.
