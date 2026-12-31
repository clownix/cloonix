=======================
Developer documentation
=======================

:Version: |version|
:Date: |today|

This book is for the person who changes cloonix: the processes, the sockets
between them, and what each binary of the delivery is for. The
`user book <../build-user/user.html>`_ is for the person who runs it; its
chapter *What cloonix emulates* gives the goal the code serves: the
emulation, on one computer, of the communications in most use, the cable,
wifi and Bluetooth, the satellite, LTE and 5G.

.. image:: /svg/dev_reading.svg
   :align: center
   :width: 100%

The chapters go from the outside in: how a client reaches a net, what the
server does with a verb and what flows where, then each process, then the
rules of the work on it. Each chapter opens with a box naming its part and
the chapter to read before it, and names the source files it describes.


The way in
==========

From the client to the server, and what the server does with a verb.

.. raw:: html

   <div class="tiles acc-green">
   <a class="tile i-pointer" href="doc/client-paths.html"><b>The ways in</b><span>the cloonix client, the web port, the path into a guest, what runs as whom</span></a>
   <a class="tile i-shell" href="doc/interface-logic.html"><b>The logic behind the verbs</b><span>cnf read from its keys, plug and unplug, sniff armed before it opens, dump commands</span></a>
   <a class="tile i-layers" href="doc/flows.html"><b>Signalling and data flows</b><span>every socket and every flow: a command, a lan, the canvas, a guest, a capture, the nat, the c2c</span></a>
   <a class="tile i-chat" href="doc/rpc.html"><b>The event loop and the rpc</b><span>the loop of every daemon, the text rpc they all speak, the wire version</span></a>
   </div>

The processes
=============

The binaries of a net, what each owns and its bounds.

.. raw:: html

   <div class="tiles acc-blue">
   <a class="tile i-shield" href="doc/suid-power.html"><b>cloonix-suid-power, the privilege boundary</b><span>the one setuid binary: a container made, its console, the uid map, its guards</span></a>
   <a class="tile i-server" href="doc/bin-core.html"><b>The core binaries</b><span>the main server, doorways, cxp-cli, proxymous</span></a>
   <a class="tile i-lan" href="doc/bin-switch.html"><b>The switching binaries</b><span>the lans and the bridge of the kernel, the helpers, the time of an a2b, a profile</span></a>
   <a class="tile acc-cyan i-wifi" href="doc/bin-air.html"><b>The air and the map</b><span>the medium of the wifi, the radios of a container and of a kvm, the map, GPS, ships, aircraft</span></a>
   <a class="tile acc-amber i-sat" href="doc/bin-sat.html"><b>The sat helper</b><span>a whole satellite system in C: its part in the main server, its capture, its bounds</span></a>
   <a class="tile acc-purple i-cell" href="doc/bin-lte.html"><b>The lte helper</b><span>a whole cellular network in C: its part in the main server, the capture of the air, its bounds</span></a>
   <a class="tile acc-blue i-cell" href="doc/bin-bt.html"><b>The bt helper</b><span>an air of Bluetooth Low Energy in C: why the kvm only, the controller, the files, the tests</span></a>
   </div>

Around them
===========

The guests, the build, the canvas, and the conventions of the code.

.. raw:: html

   <div class="tiles acc-amber">
   <a class="tile i-vm" href="doc/bin-guest.html"><b>The guest-side binaries</b><span>cloonix-kvm, the box, dtach, and the insider agents</span></a>
   <a class="tile i-wrench" href="doc/building.html"><b>Building from the sources</b><span>the lines that build the bundle, the packages, the toys, the guest images, these books</span></a>
   <a class="tile i-box" href="doc/bin-build.html"><b>The build chain and elfset</b><span>the scripts that make a delivery, the specialised toys, a build failure read</span></a>
   <a class="tile i-pointer" href="doc/gui-server.html"><b>cloonix-gui-server and the canvas</b><span>no tcp port, one thread per connection, the routes, the bounds, a demo played</span></a>
   <a class="tile i-code" href="doc/conventions.html"><b>Conventions and pitfalls</b><span>a message, a helper, a verb added; a client answered; the log, the trace flags, the static checks</span></a>
   </div>

The work on it
==============

The demos, the tests, an investigation, and what comes next.

.. raw:: html

   <div class="tiles acc-red">
   <a class="tile i-play" href="doc/demo-rules.html"><b>Writing a demo</b><span>the rules every demo follows, from the tree to the voice, and the two checkers</span></a>
   <a class="tile i-check" href="doc/autotest.html"><b>The autotest: the suites in four kvm</b><span>the quick run of every day, the long one, the fast one on every distro, what comes back</span></a>
   <a class="tile i-capture" href="doc/starved-proxymous.html"><b>A starved proxymous</b><span>a process ready to run that gets no cpu: from the symptom to the cause, the lines that say it</span></a>
   <a class="tile i-steps" href="doc/todo.html"><b>Things that could be added next</b><span>what users need, then by popularity, 5G at the head; what was tried</span></a>
   <a class="tile i-box" href="doc/todo-maybe.html"><b>Things set aside</b><span>systemd inside the toy, with the architecture that would bring it back</span></a>
   </div>

The shape of it
===============

.. image:: /svg/process_tree.svg
   :align: center
   :width: 100%

One net is one process tree rooted at **cloonix-main-server**, the only
process that knows the topology. Four properties hold everywhere:

  * **One event loop.** Every daemon is built on the loop of
    *lib_io_clownix*; a callback runs to completion; nothing is locked. The
    threads beside it are stated in their chapters: one that watches the
    loop, those that carry the frames in the a2b, the c2c and the nat, the
    one that asks the counters of a port in the snf, one for each browser
    connection in the gui server.
  * **Every peer is a unix socket** in */var/lib/cloonix/<net>*, except the
    doors port and the web port, which are tcp so that a client on another
    machine reaches them.
  * **One text rpc**, json lines with a *fctident*, spoken by every process.
  * **One privilege boundary**, *cloonix-suid-power*, the single setuid
    binary of the delivery.


How a net starts
================

::

    cloonix start nemo
      -> cloonix-main-server            reads cloonix.cfg, forks
           -> cloonix-suid-power        the privileged half, starts for it:
                -> cloonix-lan          creates the namespace cloonix_nemo, makes the lans in it
           -> cloonix-doorways          the hmac and the legs, behind proxy_pmain.sock
           -> cloonix-proxymous         the two tcp ports, tls, the sockets of the nats, the c2c udp relay
           -> cloonix-gui-server        the canvas

A net that is up has all of them. The loss of cloonix-lan or of
cloonix-proxymous stops the net; the main server starts the three others
again. A guest adds one **cloonix-kvm** or one **cloonix-box**, started
by suid-power; its interfaces are ports that cloonix-lan plugs into the lans.


Where the code is
=================

.. image:: /svg/source_map.svg
   :align: center
   :width: 100%

Under *cloonix/cloonsrc*, one directory per binary, plus::

    lib_io_clownix     the event loop, the sockets, the timers, KERR
    lib_rpc_clownix    the rpc, one pair of halves per message
    glob_include       structures, paths, the wire and cxp definitions

Each has a *Makefile*, that *build_cloonfs* runs.
Three greps orient in any of them::

    grep -n "int main" src/*.c
    grep -n "rpct_recv" src/*.c
    grep -n "string_server_unix" src/*.c

Every daemon ends its *main* in *msg_mngt_loop()* after *msg_mngt_daemon()*; the
main server detaches once the net is ready, *everything_is_ready()*.


.. toctree::
     :hidden:
     :numbered:
     :maxdepth: 1

     doc/client-paths.rst
     doc/interface-logic.rst
     doc/flows.rst
     doc/rpc.rst
     doc/suid-power.rst
     doc/bin-core.rst
     doc/bin-switch.rst
     doc/bin-air.rst
     doc/bin-sat.rst
     doc/bin-lte.rst
     doc/bin-bt.rst
     doc/bin-guest.rst
     doc/building.rst
     doc/bin-build.rst
     doc/gui-server.rst
     doc/conventions.rst
     doc/demo-rules.rst
     doc/autotest.rst
     doc/starved-proxymous.rst
     doc/todo.rst
     doc/todo-maybe.rst
