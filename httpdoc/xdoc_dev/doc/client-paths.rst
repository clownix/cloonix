===========
The ways in
===========

.. container:: inshort l1

   **The way in.** How a client reaches a net: the cloonix client, the web
   port, the path into a guest, and what runs as whom. **Read before:** the
   chapter *Inside a net* of the user book.

Every command ends in **cloonix-main-server**, the only process that changes the topology; a shell or a file goes from
**cloonix-doorways** to its guest. One tcp port carries the commands and
every conversation with every guest; one byte pipe per guest carries every session into it.

.. image:: /svg/client_paths.svg
   :align: center
   :width: 100%


The cloonix client
==================

Every verb speaks the doors protocol over *cloonix_port*. **cloonix-proxymous** binds the tcp socket, ends the tls and relays
the bytes unread to doorways, on *proxy_pmain.sock*: one tcp connection is one unix connection. The client of the account that
started the net, on the same machine, goes to that socket by itself, *doors_<port>.sock* in the 0700 directory
*/dev/shm/cloonix_<net>*: the same frames, neither tls nor relay, the first one alone signed (:doc:`rpc`). A frame is a 48 byte
header and a payload; its type says where it goes::

    doors_type_switch   a command, a capture: to the main server
    doors_type_dbssh    a leg into a guest

One conversation is one connection, and doorways knows it by the number of its channel, *dido_llid*. That number is in front of
each message on the byte pipe of a guest: twenty shells and a file copy into one guest share its pipe.

On the tcp port each frame carries an hmac-sha256 keyed with *cloonix_passwd*, which **cloonix-doorways** checks. On a mismatch it
closes the connection, with a WARNING in the syslog; the client is given no reason, and says that the password may be wrong.

Most of a command is the start of python. So *cloonix* starts *python3 -S*, no module of the site is looked for, and
*cloonix_client.py* imports at its head only what every command uses; *re*, *json*, *ssl*, *threading* and the other files
come where they serve, *check_start()* of *debug/check_coherence.py* looks at it. A bundle and a package compile the *.py*
when they install: with an older *.pyc* each command takes twice the time. *cloonix -* plays the lines of stdin in one
client (*do_lines()*).

One file of *cloonix/* a subject, loaded by the verb that needs it (*load_sibling()*)::

    cloonix_client.py       the verbs, the message of each, the doors, ssh, scp, sniff
    cloonix_config.py       the nets of the installation
    cloonix_completion.py   the words the client accepts, for the tab and the word that was meant
    cloonix_lab.py          the lines made of several requests: cnf ip=, open, wait, test, ssh all,
                            save of a container, sniff all, outage
    cloonix_apply.py        a lab as a file: apply, dump lab
    cloonix_why.py          why                 cloonix_reach.py   dump reach
    cloonix_files.py        files               cloonix_atop.py    dump drawing
    cloonix_demo.py         demo                cloonix_check.py   check
    cloonix_try.py          try                 cloonix_learn.py   learn
    cloonix_report.py       report              cloonix_get.py     get
    cloonix_oci.py          get docker:<image>, the images of a registry

The leg request carries the wire version of the client, *wire=<n>*.
*check_wire_version* in *doorways/src/llid_traffic.c* logs a difference,
with the guest the leg goes into, once per distinct version and lets every leg through; from 76 the numbering
only grows, so a difference is a hint for a broken interface, never a gate.

A demo is the same client, running where it was typed.


The web port
============

**https** ends at proxymous, which hands the plaintext to the gui server on *proxy_pjsweb.sock*. What the browser asks becomes rpc
to the main server, over *proxy_pmain.sock* (:doc:`gui-server`).


Into a guest
============

The client opens a *doors_type_dbssh* leg naming a guest and a cookie::

    DBSSH_CLI_DOORS_REQ name=<vm> cookie=0000cxp wire=<n>

doorways looks the name up and joins the leg to the agent socket of that
guest. A name of no guest is refused at once, *KO_name_not_found*, and so
is a kvm added with *--no_qemu_ga*: it has no agent, doorways never knows it. A guest
whose agent does not answer yet, just added or relaunched, keeps the leg
waiting: *llid_traffic.c* tries again each 20 ms, and after 12 s, within
the 15 s a client waits by default, refuses it, *KO_bad_connection* or
*KO_ping_to_agent*, with a WARNING. The value of the cookie is not used. The bytes
enter the guest by a unix socket given to its cloonix-kvm, seen as
*/dev/virtio-ports/net.cloon.0*, or by a socket bind-mounted into a
container. **cloonix-agent** passes them to
*/cloonixmnt/tmp/unix_cloonix_cxp_sock*, where **cloonix-cxp-srv** runs the
command, opens a pty, or serves a transfer. The opcodes are in
*glob_include/cxp_wire.h*::

    EXEC PTY PUT GET PUTTREE GETTREE LIST

One operation per connection; an unknown opcode is answered *unexpected
first opcode N*.

The two consoles of the canvas take one route: **cloonix-dtach** attaches
to a session on the host, the serial line of the guest wrapped in dtach at launch
for a kvm, and a session that **cloonix-suid-power** forks on demand running
*cloonix-box exec* for a cnt. Only the fork is privileged; the socket is chowned to
the user and left 0600. The shell of a cnt runs with the
*no_new_privs* of its box, as all the rest of the cnt: root has
its capabilities, a setuid program such as sudo gives nothing to another user.


What runs on the server, and as whom
====================================

A demo played from the canvas: the gui server resolves the name under
*/usr/share/cloonix/demos*, reads the file from its own disk, hands the text
to proxymous, which runs it on the host as the user of the net. Nothing a
browser sent is executed.

**cloonix-suid-power** and **cloonix-lan** are the two root processes of a
net. The first is installed setuid, drops to the caller's uid at boot, takes
root per request, speaks a fixed
vocabulary. There is no "run this command" among its verbs.

Everything a browser sends that becomes part of a path goes through
*web_name_ok*: a name, not a path. No route accepts a program.
