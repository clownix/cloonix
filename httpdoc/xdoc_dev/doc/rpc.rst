==========================
The event loop and the rpc
==========================

.. container:: inshort l1

   **The way in.** The event loop of every daemon, the text rpc they all
   speak, the wire version. **Read before:** :doc:`flows`.

Every binary is built on two libraries.

.. image:: /svg/event_loop.svg
   :align: center
   :width: 100%


lib_io_clownix
==============

Set up, register callbacks, call the loop, never return.

  * **A callback runs to completion.** No preemption, no locking. A callback that blocks stops the process: a
    *read* on a pipe with nobody writing, a long loop, a disk. Slow work is forked, *pid_clone.c* in the main
    server, and so is every tree its loop would make or remove for a request (*cprootfs_clone*, *rmdir_clone*); the
    end of the child comes by a pidfd, no timer looks for it. When the machine has no process left, it ends as a child that
    failed: the request is refused, the net goes on. Each daemon has a thread beside its loop that watches it, the main
    server a second one that reads bulk: syscalls and string work only.
  * **An llid is not a file descriptor.** It indexes the channel table and
    is not recycled the moment it closes, so a late callback carrying a
    dead llid is detected.
  * **A queue leaves on EPOLLOUT.** What a channel has to send waits in its queue for the socket to take it: a
    stream socket up to 64 chunks in one writev, any other fd a write a chunk, so that a seqpacket, a tap or a
    pipe keeps its records (*tx_try_send*). *watch_tx_queued* sends at once when nothing waits and queues the
    rest, bounded by its caller. A process that batches what a turn gives sends it from a callback called before
    each wait (*channel_turn_end_add*). *sock_bufs_set* gives a socket its buffers.
  * **KOUT kills the process, KERR does not.** *KOUT* for a state that
    cannot be true; *KERR* for something wrong the process survives.
  * **The loop sleeps until its next timer.** With nothing to do it waits in *epoll_wait*, 1 s at most
    (*wait_ms_get*), and the beats of that sleep are given at its end: a timer is due on its beat whether the loop
    slept or not. A permanent timer is set by *clownix_timeout_every*, due at the next multiple of its period, so
    that those of a daemon wake it together. The callback of *msg_mngt_heartbeat_init* is called at each beat with
    events and once after the last, never at rest. A new timer of less than 500 ms that never stops is a daemon
    that never sleeps: it is slowed when nothing moves. ``rest_check.c`` of *debug*, run by *check_io.sh*, holds
    all this.
  * **A hang-up is not an end.** *EPOLLHUP* comes with *EPOLLIN* while bytes
    are left in the socket, but only when *EPOLLIN* was asked for: a channel
    whose reading is stopped by its flow control is read again before it is
    closed. ``hangup_check.c`` of *debug* holds this.
  * **A channel is told to epoll when it changes**, not at each turn: what it
    waits for is computed at each turn, and *epoll_ctl* called for a
    difference; all of them once a second, with a WARNING for an fd closed
    and opened again behind its channel.
  * **A forked child leaves the epoll of its parent alone.** They share it: a
    channel the child takes out is out for the parent too, which then hears
    nothing on it. *channel_delete* does it in the process of the loop only.
  * **A beat is 10 ms, and a beat is not a clock.** The timers count beats; a process that was not scheduled
    misses some without noticing, and goes on from now, with no burst of beats. What judges a peer by its silence
    measures it on *CLOCK_MONOTONIC* (*stall_detect.h*) and credits back the stretches during which it was not
    running itself, up to a cap.
  * **A stall says its cause.** Four lines tell a loop that was late; how to read them is in
    :doc:`starved-proxymous`::

        this loop did not beat for ...
            what the thread of the loop did in the gap: cpu, switches, major
            faults, KB of disk; then the machine, from /proc/stat
        late loop, ...
            at most once per 10 s, above 2 s: epoll_wait back late, or the
            worst turn, its slowest callback, its message or its timer
        the callback of ... took ...
            a TRACE line, from 200 ms
        at 399 ms state S, syscall 230 ...
            a turn past 300 ms read where it is by the watcher of the loop
            (channel_watch_start): D is a wait of the kernel, the disk most
            often; ausyscall 230 names the syscall

    The watcher times its own sleeps too: late with the loop, the whole process had no cpu; in time, the loop alone
    was held. A callback is named by its channel (*channel_cb_label*), a timer by its file and its function.
  * **KERR never blocks long.** It sends on a non-blocking socket of its own and waits 20 ms at most for room; a full
    socket drops the line, and the first line that passes says how many were lost. *KOUT* waits one second. A control
    byte in a line becomes *?* (*cloonix_log_clean*).

.. image:: /svg/stall_credit.svg
   :align: center
   :width: 100%

::

    msg_mngt_loop()                     never returns
    clownix_timeout_add(beats, cb, ...) a one-shot timer, one beat is 10 ms
    clownix_timeout_every(beats, cb, d) the same, due at a multiple of beats
    string_server_unix(path, cb, name)  listen, one line per message
    string_client_unix(path, err, rx)   connect to one
    proxy_traf_tcp_server(port, cb)     listen on tcp, every address
    msg_delete_channel(llid)            close and forget

An opener returns 0 when it has no channel: no socket, an fd that has a
channel already, epoll refusing it. A socket it made is closed then; a fd
given to *msg_watch_fd* stays the caller's.


lib_rpc_clownix
===============

.. image:: /svg/rpc_frame.svg
   :align: center
   :width: 100%

A message is one line of json with a *fctident*::

    {"fctident":"add_vm","tid":42,"name":"k1","vm_id":3, ... }

*json_interface.c* holds a *send_xxx* for each message a C program sends, none for what the python client alone
sends or reads. What is received is one table, *MESSAGES*: a line gives the *fctident*, the function that takes it, the
fields in the order of its arguments; the lists have a decoder of their own, in *g_msg*. The reader the parsers share -- a key lookup on one flat object,
*json_get_int*, *json_get_str*, *json_escape*, the *fctident* -- is
*glob_include/json_min.c*, one copy for *json_interface.c*, *json_doors.c*
and *rpct.c* alike. *tid* is an echo the answer carries back unchanged. A list is
emitted inline, never in a second message.

A message a decoder cannot read never ends the process: no *fctident*, a
line that is not one object, a count out of its range, a list it cannot
parse. *doors_io_basic_decoder* returns -1 for a *fctident* it does not
know and *DECODE_REFUSED* (-3) for a known one it cannot read, its KERR
naming it; the main server answers both with a *status_ko*.
*doors_json_decoder* and *rpct_decoder* return -1. On a channel, a frame
whose length is 0 or past its maximum closes it with a KERR.

On the doors port a header goes in front of the line: 14 bytes of magic and
fields, a 32 byte hmac-sha256 keyed by *cloonix_passwd* padded to 32, two
bytes of end magic. A wrong digest closes the connection. See
*doorways_sock.c* of lib_io_clownix and *frame()* of the python client. The hmac
authenticates; the tls proxymous ends on the port encrypts.

On the unix socket of the net the first frame is signed, the next ones are not: nobody else writes in that
connection, and the hmac was more than half of what a copy or a capture cost. The client asks for it by
*DOORS_UNSIGNED* (*glob_wire.h*), behind the zero that ends its first frame: what is signed there cannot be added on
the way. A server that knows the word answers with zeros in place of the hmac, and the client then sends the same; one
of before does not see it, and each frame stays signed. The client never says it in tls.

*rpc_clownix.h* carries the enum of every kind of peer, used to route a
*hop* message without a table of sockets per feature::

    type_hop_lan, type_hop_endp, type_hop_doors,
    type_hop_suid_power, type_hop_gui_server, type_hop_nat_main,
    type_hop_proxymous, type_hop_c2c, type_hop_a2b, type_hop_snf


The wire version
================

*glob_include/glob_wire.h*::

    CLOONIX_WIRE_VERSION       what this build speaks, sent in the leg request
    CLOONIX_WIRE_VERSION_MIN   76, where the numbering was fixed

Bump *CLOONIX_WIRE_VERSION* when values are added; never move or remove a
value; move *MIN* only when the promise is broken on purpose, and write the
reason in this section, beside *MIN*. The python client carries the same number and the same
enums, checked by *debug/check_wire.sh*. The check at run time is a log
line, not a refusal.
