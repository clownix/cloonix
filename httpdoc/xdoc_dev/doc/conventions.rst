========================
Conventions and pitfalls
========================

.. container:: inshort l3

   **The work on it.** The conventions of the code and its pitfalls: a
   message, a helper, a verb added; a client answered; the log; the trace
   flags; the static checks. **Read before:** :doc:`rpc`.

Adding a message
================

.. image:: /svg/add_message.svg
   :align: center
   :width: 100%

Four places, in this order:

1. *lib_rpc_clownix/src/json_interface.c*: the *send_xxx* if a C program
   sends it, its line of *MESSAGES* and of *RECV_DEFAULT* if one receives it
2. *lib_rpc_clownix/include/rpc_clownix.h*: the declaration, a *type_hop*
   value if a new kind of peer
3. the sender
4. the receiver, in the binary that answers it

A receiver is a weak default in the library, which warns and drops, until a binary defines it. The same
holds for *doors_recv_xxx* of *json_doors.c* and *rpct_recv_xxx* of *rpct.c*. A receiver mis-spelled is not a
link error: *debug/deadcode.sh* lists it as dead.

Two halves that disagree fail at run time with a parse error naming the fctident. A value added to
*glob_wire.h* bumps *CLOONIX_WIRE_VERSION* and the copy in the python client; *debug/check_wire.sh* compares
them.


Adding a helper, a setuid operation, a client verb
==================================================

The process of an item, as an a2b has: a *t_helper* in its record, which *helper.c*
connects, asks for its pid each second and ends. One of the whole net: copy
*lan_drv.c*, socket path in argv, retry connecting on a timer, a callback for it
dying in *automates.c*.

A setuid operation: a verb of suid-power, on the socket that exists. Not a
second binary.

A client verb: one entry in *to_json()* of *cloonix/cloonix_client.py*, its
completion in *cloonix_completion.py*, the message in *json_interface.c*.

The options of the client that its usage does not show: *--wait*, *-s*, *--cfg*, *--raw*, *--completion*;
*--via-unix <path>*, straight to a cloonix-cxp-srv; *--complete* and *--complete-usage*, for the tab hook.


Answering a client
==================

.. image:: /svg/answer_rules.svg
   :align: center
   :width: 100%

A client is answered *status_ok* when what it asked for is, *status_ko* when it cannot be, never on
acceptance: an early ok hides the refusal that follows. Five shapes exist:

  * **A message brings the answer.** The record holds *cli_llid* and *cli_tid*, the handler of the reply calls
    *utils_send_status_ok* or *utils_send_status_ko*, and a heartbeat counter turns a reply that never comes
    into a ko: *box.c* for a cnt, *utils_finish_vm_init* for a kvm, *helper.c* on the pid of the process of an
    a2b, a nat, a sat, an lte or a bt, *leg.c* on the answer of cloonix-lan to a plug. *KERR_KO* writes one
    KERR and gives the client the same sentence.
    A start that cannot be is told twice by *SAY_KOUT* of *uml_clownix_switch.c*: whole on the terminal, its first
    line in the syslog.
  * **No message says it.** *ack_pending()* of *ack_pending.c* keeps the client and tests, every 20 ms and as
    soon as the loop has served a message or lost a link (*ack_look_now()*), until the test answers 1; -1 with a reason, an ERROR; -2 with a reason, a WARNING, when a delete or another
    request came meanwhile; or the limit is reached, a ko *TIMEOUT <verb>*. So wait *sniff=* (*snf_state*),
    *add c2c* (*c2c_up_test*), *plug* and *unplug* of a c2c, and *del* of a c2c, a nat, an a2b, a sat or an lte
    (*ack_when_gone()*), so that an add of the same name that follows is taken.
  * **What it asks for wants a state first.** *go_when()* puts the request aside until that state is true, then plays it: a plug on
    a machine that is not up, a *sniff=* or a *link=* on an eth not there yet, the add of a kvm whose name is still that of one
    that ends. 5000 requests wait at most (*WAIT_MAX*): the next gets a ko and a WARNING.
  * **A delete comes while a request on the item is in flight.** *del_when_free()* waits for that request, 10 s
    at most, then deletes, or answers ok when the item went meanwhile. The a2b, the tap, the nat and the phy
    take it.
  * **A plug or an unplug comes while a request on its item is in flight**, or a plug of the same eth waits for
    its machine. *lan_when_free()* waits the same way, then it is redone from the start: the item gone, a plug
    is refused, an unplug ok. An unplug of an eth on no lan is ok, from another lan than its own refused. The
    client moves a cabled eth itself (*cable_first*), and asks again when another client moved it.

The settings the switch holds itself, *x= y=*, *angle=*, *note=*, *mac_mangle=*,
answer at once, the value being set.


Things that have bitten
=======================

  * A helper defined between two lines of another function compiles as a
    nested function under gcc and fails elsewhere: check the brace depth.
  * *glob_include/pthexec.c* holds every absolute path of the delivery, relative to */cloonix* in the toy,
    */usr/libexec/cloonix* in the bundle: a new path is one *X* line of *PTHEXEC_LIST* and its prototype in
    *pthexec.h*.
  * A directory of executables that *copy_libs* does not scan is silent at build, fatal at run.
  * A qcow2 only grows; *cloonix-kvm copy <old> <new>* gives one that holds
    what is used.
  * A user namespace refuses what capabilities suggest: *setgroups* denied,
    *chown* to an unmapped id EINVAL, a write refused with the full mask.
  * A text built with a path goes through *snprintf* with the size of its destination.
  * The fields of the network, high byte first, are read and written by *get16 put32* of *glob_include/net_bytes.h*, summed by
    *sum_add*, a checksum changed by *sum_fix*: one copy for all the programs, *debug/fuzz/fuzz.sh big nat* holds it. *sum_add*
    gives 64 bits not folded: kept in 32 bits, one frame in some thousands leaves with a wrong checksum.
  * A port open to the network receives anything: *c2c_wire_rx* returns *c2c_rx_bad* on any mismatch, and the
    datagram is dropped, one warning per period. *debug/sub_c2c_udp_garbage.py* holds the case.
  * A callback of the loop answers what it read or took, 0 only when there was nothing: after eleven 0 *channel.c* leaves
    its file descriptor alone until the next beat, 5 ms. *debug/check_io.sh* refuses one that answers 0 whatever it read.
  * A netlink socket overflows in a crowd of links, and the loop takes its ENOBUFS before the callback sees it: such a socket
    has NETLINK_NO_ENOBUFS, and *nl_lost()* of *nl_ask.c* says that messages were dropped, the state is then read again.
  * A unix socket name is bounded by *sun_path*, 108 bytes, not by
    *MAX_PATH_LEN*: *unix_sock()* of *util_sock.c* refuses a longer one.
  * A fact tested from the wrong namespace is not the fact:
    *if_nametoindex* on a guest tap from the main server sees nothing,
    because the taps live in *cloonix_<net>*; the */proc/<pid>/net/dev* of
    a process of that namespace lists them.


Saying something in the log
===========================

.. image:: /svg/log_levels.svg
   :align: center
   :width: 100%

::

    KOUT            the process cannot continue
    KERR            an error, or an important warning, through the gate below
    KTRC            a normal event a reader may one day want, into the recorder below
    event_trace_fmt a step of an object for the subscribers of one trace kind

Every branch that is not nominal says so with a KERR, WARNING or ERROR first, with the cause
(*strerror(errno)* after a system call). A branch is nominal when it is the expected end of a thing: a peer
that closes, a reset from a client killed, a lookup of an object deleted meanwhile. A request refused because
a delete came meanwhile is a WARNING. Information does not reach syslog by default.

*event_trace_fmt(kind, name, ...)* of *event_subscriber.c* tells a normal step to the clients of *cloonix cli
<net> trace <kind>*; the line is not even formatted when none listens. *trace c2c*, *trace snf* and *trace lan*
are made of it; the storm and the soak of *debug/* subscribe to them.

*cloonix_log()* of *glob_common.h* writes the line on */dev/log*, or on *CLOONIX_LOG_SOCKET* when it is set: a
toy sets it for proxymous, which runs on the host, to the socket of its own rsyslog, so that the syslog of the
toy and *~/cloonix_kerr/<net>.log*, one file per toy, have every line of the net. A socket keeps
*net.unix.max_dgram_qlen* lines not read yet: 512 on a host with systemd, 10 in a new network namespace; the
init of the toy sets 512. A KERR, and the TRACE lines before it, wait 20 ms at most each for room
(*LOG_WAIT_MS*); after a wait in vain no line waits until one passes: a daemon that does not read costs 20 ms
once.

**The gate.** Each KERR call site has its own gate, *glob_include/kerr_gate.h*: 10 lines (*KERR_BURST*) per 10 s
(*KERR_WINDOW_MS*). The others are counted, and the next line of that site ends with::

    [N line(s) of this site not logged]

A site that goes quiet has its count told on a line of its own when its window ends (*kerr_gate_flush()*) and at
the exit of the process (*kerr_gate_exit()*). So a site that repeats is never silent and never a flood. The
loggers of the guest agents use the same gate, kept per format string.

A site is a call and its arguments: *kerr_say()* and *kout_say()* hold the gate, the stamp and the text, once in each
program.

How much happened between two lines is a counter in the message, *N dropped so far*. Such a line goes by
*say_due()*: at once, then 10 s after, the gap doubling up to a minute while it goes on.

A block of lines that tells one thing goes through one gate: *KERR_HEAD(passed, ...)* is its first line and sets
*passed*, each *KERR_MORE(passed, ...)* after it is written or left with it. Each line carries its level and its
object, *WARNING lan lan1 history: ...*, so that a grep of a name finds what it belongs to.

**The net name is written once.** KERR, KOUT and KTRC stamp the net, the file and the function, *KERR: nemo
c2c.c:timer_heartbeat line:507 ...*: the text names the object, never the net or the function again. Webshark and
*cloonix-kvm* do the same with the net given in *CLOONIX_NET*.

**Two INFO lines a run.** *INFO started, version ..., doors port ..., https port ...* when the net is ready, which
names a shipped *cloonix_passwd* still in use, and *INFO stopped, all its processes ended* at a clean end, a WARNING
when a process still blocks the stop. Every other KERR begins with ERROR or WARNING.

What makes volume: a message in a library and again in its caller, a message naming the functions on the way rather
than the event, a loss told by both ends of one pipe.


The recorder
============

KTRC writes nothing: its line goes into the recorder of the process, the last 128 in memory, a text past 400 bytes
ending with *[cut]*, a site that repeats keeping one line with its count. The lines not told yet reach syslog as TRACE
lines, *KERR: nemo ack_pending.c:look_all line:59 TRACE add c2c: over after 90 ms (at 14:02:11.318)*, at four moments
only:

  * a KERR or a KOUT of the process, before its line;
  * a crash, before the backtrace;
  * a SIGURG, at the next beat of the loop, after its own line *TRACE asked by a SIGURG*: the tests send one to every
    cloonix process when a test fails (*recorders_ask* of *testitall.py*), and *kill -URG <pid>* does it by hand;
  * every KTRC as it comes, in a build with *KTRC_LIVE* 1, a study.

A nominal run writes no TRACE line. A forked child starts with an empty recorder; a daemon detaches with
*msg_mngt_daemon*, which keeps it. SIGURG is ignored by default: a mistaken one harms no process. *kerr_triage.py*
lists the TRACE lines last, as the steps that led to the faults above them.

A study: add the KTRC where nothing is said, run until the fault comes back, read the TRACE lines before its KERR. An
answer that is needed again goes into the message itself. *lan_history_dump* is the other shape: a ring of 64 events of
the lans, whose last 8 are printed by the anomaly.

**why.** The main server keeps its own last 64 KERR lines, those of the guest agents with them
(*cloonix_log_forward*). *cli <net> why <guest>* gives the ones naming the guest, after what the server knows of it.

**The debug logs of a net**, in */var/lib/cloonix/<net>/log*, in memory, stay under 4 MB each (*log_bound*): past it
a log becomes *<log>.old* and starts again. A log not bounded is a WARNING.


Fixed delays on the object paths
================================

A delay is a guess at a fact: the code looks at the fact instead, every 10
or 20 ms, under a limit in time, seconds on a loaded host, whose end is a
KERR. As typed, medians on a machine of two cpus, and what each waits for::

    any command, its python           12 ms   a module python keeps compiled, no argparse
    plug                              13 ms   the answer of cloonix-lan (leg_plugged() of leg.c)
    add of a container                17 ms   the answer of suid_power, the end of its child by a pidfd
    first ssh of a new container      27 ms   its agent (quick() of llid_backdoor.c)
    del of a container                48 ms   the end of its processes, then box_utils_unmake()
    add a2b, sat, lte, bt             17 ms   the control link of the helper (birth_soon())
    add nat                           27 ms   the same, and the sockets of proxymous
    del of a nat                      12 ms   the end of its process (helper_llid_closed() of helper.c)
    add c2c                           47 ms   its two halves up (c2c_up_test() of c2c.c)
    sniff=on                          23 ms   the socket of the snf
    cloonix start                     50 ms   the links of proxymous, suid_power, doorways, cloonix-lan
    cloonix stop                      63 ms   the end of each process
    del all, eleven containers        73 ms   nothing left, no request in cloonix-lan

*debug/sub_quick_answers.py* prints the time of each answer and holds the
bounds.

A c2c alone is kept by a beat: 20 ms while it is made, 500 ms while its peer does not answer, 1.5 s once it runs. The
time in a step, not a count of beats, is what a WARNING and the destroy judge.


Shared code, where it lives
===========================

  * **rm_tree()**, *lib_io_clownix/src/file_read_write.c*: the one recursive delete of the switch. A mount point is
    emptied and kept, a link unlinked, not followed. The switch erases the work dir at its stop; after a crash it is left
    to be read until the next start.
  * **unix_sock(), timed_connect(), is_unix_sock()**, *util_sock.c*: the
    parts of the four unix client connects.
  * **serve_push_ws()**, *web/web_http.c*: a websocket that pushes, topo and
    images; **ws_handshake()** of *web/web_ws.c* opens every websocket.
  * **demos/lib/demolib.py**: the plumbing under the commands that a demo writes out: the run of a line, the waits, the
    output for the canvas. No cloonix command is built there. The constants of a demo (*WIRING*, *LAYOUT*, *ETHS*,
    *ROOTFS_CHOICES*, *GATEWAY*, *ALL*) are read as *DEMO.<name>*. *demos/lib* holds no demo.


Static checks of the demos and the books
========================================

Run by *debug/check_tree.sh*, phase 2 of *debug/top_testitall.sh*, after the
three books are built: their build writes *doc/gen*, the pages made from the
demos. No server needed::

    debug/check_demos.py      tree, summary line, commands printed, images,
                              guest sources, capture filter words, the
                              angle= of an eth facing its lan, each
                              HISTORY in its section of the book,
                              the watch of the drone demos played on
                              four flights
    debug/check_docs.sh       binaries named, versions, capture filter words
    debug/check_doc_words.sh  judgement and filler words
    debug/check_cli.py        verbs as the client reads them
    debug/check_coherence.py  every kind of item, kvm cnt tap nat a2b sat
                              lte nr bt c2c phy lan air, known to every layer:
                              the words of an interface of the client and
                              of the server, the name check, del, sniff,
                              dump commands, the tab, the user book, the
                              web, the tests, the soak, the demos; every
                              specialised toy listed and played; every
                              cnt_ and kvm_ builder of vm_create and
                              create_ of toy_targz executable
    debug/check_doc_cli.py    every *cloonix cli* line of the books and pages,
                              parsed offline by the client's own code
    debug/check_site.py       links of the pages, figures named and present,
                              every svg well-formed and shown by its book
    debug/check_wire.sh       the wire constants of client and server, none
                              moved since 76
    debug/check_box.py        cloonix-box alone: what it hides, a root whose
                              links lead outside, its refusals, its end
    debug/check_disk.py       the disks of cloonix-kvm alone, among them the
                              images made to read a file of the user
    debug/check_kvm.py        cloonix-kvm whole, *kvm_fake.c* in the place of
                              /dev/kvm: its start, its orders, its screen, a
                              reset, and what is left to who got hold of it
    debug/check_install.py    *install_cloonfs* over a config of the user,
                              under a net that runs
    debug/check_apply.py, check_get.py, check_oci.py, check_packages.py,
    debug/check_public_repo.py, check_host_check.py
                              a lab.yml, *cloonix get*, the images of docker,
                              the packages, the containers of the site,
                              *cloonix check*, each on a place
                              made by the test
    debug/check_kerr.py       every path out of the normal one says so in a
                              KERR, the waived ones named
    debug/kerr_triage.py --selftest
                              the stall rule both ways, the texts it reads
                              found in the C
    debug/check_dissectors.py the dissectors of the sat and the lte know every
                              record and message
    debug/check_io.sh         each opener of lib_io_clownix opens, carries
                              and refuses; a second watch of one fd refused
                              (by gcc alone, the hmac of openssl stubbed);
                              the loop asleep until its next timer, nothing
                              late or lost;
                              the turns of an a2b in a random order, each
                              frame out once, whole, in its time
    debug/check_untar.py      the images extracted as tar does, a damaged
                              archive refused
    debug/check_nat_lan.py    the dhcp and the ndp of a nat
    debug/check_canvas.js     where node is: the drawing of the canvas, the
                              page of webshark

With clang, *debug/fuzz/fuzz.sh [secs] [target]*, in the quick run for ten seconds each, gives garbage, under ASan and
UBSan, to each reader of what comes from outside a daemon: the doors frames, the rpc decoders, the frames of an agent, a capture filter, the cnf lines
of the lte, the sat and the a2b, the segments of a tap, the datagrams of a c2c, the frames given to a nat, the disk of a
kvm, its bus and its devices driven by a guest that lies, the requests of a browser. What comes from
outside never ends a daemon: it is refused with a KERR and its channel closed. A KOUT is for a state of its own that
cannot be.

The figure of a demo in the user book is drawn from the *LAYOUT*, *ETHS* and
*WIRING* of the demo itself, or for a demo written out from the lines of its
*run()* calls, *cnf x= y=*, *angle=*, *add*, *plug* and *ip addr add*; the
angle check of *check_demos.py* reads the same::

    debug/demo_svg.py ../demos/routing/babel.py
    debug/demo_svg.py --missing
