=================
The core binaries
=================

.. container:: inshort l2

   **The processes.** The core binaries: the main server, doorways, cxp-
   cli, proxymous. **Read before:** :doc:`rpc`.

The processes of every net, whether or not it has a guest.

.. image:: /svg/core_bins.svg
   :align: center
   :width: 100%


cloonix-main-server
===================

Source: *cloonsrc/uml_cloonix_switch*. The only process holding the topology; no two helpers talk to each other directly. At
start (*uml_clownix_switch.c*) it reads *cloonix.cfg*, checks the work directory, creates the proxyshare directory, refuses if
another instance holds the lock in it, makes there the dirs of the sockets and the logs, and forks the helpers.

::

    kvm_automaton.c       the launch of a cloonix-kvm and its end
    kvm_order.c           the order socket of each: link, save, reset
    recv_from_client.c    every command a client can send, in one switch
    cfg_store.c           the topology, the only place it is stored
    machine_create.c      adding a kvm or a cnt, end to end
    suid_power.c          the client half of the privileged channel
    lan_drv.c             the process of cloonix-lan, its link, the lines it is sent
    msg.c                 what is asked of it: each request until its answer
    snf.c nat.c ...       one file per helper it manages: a2b, c2c, sat, lte, bt too
    helper.c              what they share: the birth, the beat and the end of a process
    leg.c                 an end of an item on a lan, the eth of a cnt or of a kvm,
                          a side, a tap, a phy, a nat: its plug, its unplug
    ack_pending.c         the clients that wait, for a state or for a free item
    automates.c           the state machines that survive a helper dying
    qcow2_hdr.c           the qcow2 overlay of a kvm, header only
    pcap_filter.c         the capture filter grammar
    list_commands.c       dump commands, the lines that replay the net
    slowperiodic.c        the images of bulk for the canvas and dump images,
    bulk_scan.c           read by a thread of its own, never by the loop
    targz.c               a cnt image given as bulk/<n>.tar.gz: extracted once into
                          bulk/<n>_targz by a clone, the add parked until it is there;
                          a tree to redo that a container stands on is set aside as
                          .<n>_targz.<pid>.old, erased once nothing stands on it

Every helper is started the same way, *lan_drv.c* at *timer_connect* being the
model: write the socket path, fork the helper with it in argv, retry
connecting on a timer until it answers or a count runs out. A password
goes in the environment, *CLOONIX_PASSWD* (*utils_execv_passwd*), never in
argv, which ps shows to every user: doorways and the gui server get it so.

A net without *cloonix-lan* or *cloonix-proxymous* can do nothing: the loss
of either stops it whole, an ERROR naming the one lost, and *cloonix start*
makes it again. *cloonix-lan* that hears the server no more for 20 s, its own
stalls taken off, sends it a SIGQUIT, whose handler writes where it was, and
the net ends; it waits for one that a signal has stopped or that its disk
holds (*/proc/<pid>/status*, T or D).

**The loop never reads bulk**: a busy disk would hold every client. *slowperiodic.c* asks a walk of *bulk_scan.c* every 10 s, at
a canvas subscription and at each *dump images*, of a thread that fills one buffer, which the loop reads between two walks. A *dump
images* is answered by a walk begun after it, or by a ko naming bulk after 10 s. That thread, as the watcher of the loop, makes
syscalls and string work only, no malloc, no stdio: a clone of the loop (*pid_clone_launch*) inherits any lock of libc held at that
instant, and a clone that forks would wait forever for it.

**Nor does it write a disk that others fill**: the lines of *dump last* are kept in memory at a *del all* and written by a clone.
Their *rename* over the file of before waited 5.9 s in the journal of an ext4 at 100%, the whole server with it. A *cloonix stop*
writes them itself: nobody waits for the loop any more.

**A request that comes during a del all** is not refused: *recv_hold_during_del_all* of *recv_from_client.c* keeps it, and every later
one of the same client. *held_play* replays them when the last del all ends, whose ok means a net that takes new objects at once
(*g_del_all_done*); at a stop of the net they are refused. The list is bounded (*MAX_HELD*).

**add phy** takes any ethernet interface of the host by its name. *phy_unfit()* of *phy.c* reads */sys/class/net/<if>* and refuses one that
is not there, not ethernet, that has a *master*, or that is itself a bridge or a bond.


cloonix-doorways
================

Source: *cloonsrc/doorways*. It listens on *proxy_pmain.sock*, where proxymous delivers what arrived on *cloonix_port*, checks the
hmac, and relays between that client and the unix socket of the main server: the process holding the topology never listens on tcp.
*dispach.c* holds the clients and what each asked, *llid_traffic.c* the sessions into the guests and their pace, *llid_backdoor.c*
the link to the agent of each guest: made, pinged, made again. The close of that link is said only of a guest still known 10 s
later (*BACKDOOR_CLOSE_GRACE_MS*): a delete stops the guest and forgets it in the same turn.


cloonix-cxp-cli
===============

Source: *cloonsrc/cxp_cli*::

    cloonix-cxp-cli <ip:port | unix_socket> <passwd> <vm> [command...]

A shell in a guest or one command in it, over a *doors_type_dbssh* leg: the C end of the cxp protocol of *cxp_wire.h*, with nothing of
ssh but the verb. An *ip:port* target is wrapped in tls, unverified, and spoken to in clear with a warning when it does not answer the
hello, unless *CLOONIX_REQUIRE_TLS=1*. A *<passwd>* of *-* is read from *CLOONIX_PASSWD*, which is how the gui server and the *cloonix*
script inside a toy run it. Its exit is that of the command, 255 when its leg is cut under it.


cloonix-proxymous
=================

Source: *cloonsrc/proxymous*. The one process that stays on the host in the toy, hence its four jobs:

  * **The web door.** *jsweb_relay.c*, *proxy_tls.c*: accepts https on
    every address, terminates TLS, splices the plaintext to
    *proxy_pjsweb.sock*. The same *proxy_tls.c* ends the tls of the doors
    port in *set_config.c*, where the first byte of a connection tells a
    client hello from a plain frame. The connections of the two ports are
    those of *relay_peer.c*: their number, the one that gives its place,
    the end of the answer of one that closes. OpenSSL never sees a descriptor: the
    bytes go through a pair of memory BIOs, and after every operation the
    write BIO is emptied towards the peer. The https port opens once the
    gui server has bound its socket, and closes at the stop of the net one
    beat before the gui server stops, on *transbox_web_close* from the
    main server: a browser that reconnects finds no port rather than a
    relay with no server behind it.

    .. image:: /svg/tls_bios.svg
       :align: center
       :width: 100%

  * **The host side of the nats.** *nat_host.c* listens on a unix socket per
    nat, *nat_p/<nat>_sock*, and gives to *cloonix-nat* the sockets it
    opens on the host as the user: tcp, udp and ping, ipv4 and ipv6, a few
    of each kept ahead of the need. It holds the published ports the same
    way, bound here, given bound, so a port of the host already taken is
    known at once. It says also what the dhcp of the nat tells: the
    nameserver and the search domains of the *resolv.conf* of the host, the
    one of systemd-resolved first, the prefix of the host in ipv6. The messages are in *glob_include/nat_sock.h*.
  * **Demos.** *demo_exec.c* runs the text the gui server read from its own
    disk.
  * **The udp relay of the c2c.** *udp_proxy.c*: one relay per c2c keyed by
    its name, five at most (*MAX_C2C*), binding the first free port at
    or above *c2c_udp_port_low* over a hundred and sending it back to the
    switch; the unix sockets carry the port, *dgram_c2c_<port>_tx.sock* and
    *_rx.sock*. A sixth c2c is refused naming the five.
