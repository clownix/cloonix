============
Inside a net
============

.. container:: inshort l3

   **Level 3, understand the inside.** The programs of a net, the one port of the
   command line, the agent of the guests, the ports of a lan. Nothing here is needed to
   use cloonix. **Read before:** :doc:`overview`.

The programs
============

::

    cloonix-main-server    the topology; it starts all the others
    cloonix-proxymous      the only one that listens: the tcp ports, the tls, the
                           sockets of the nat
    cloonix-doorways       checks the password of the command line, carries the shells
                           and the copies to the guests
    cloonix-gui-server     the canvas
    cloonix-suid-power     the one setuid program: containers, namespaces, radios
    cloonix-lan            makes the lans, in the network namespace of the net
    cloonix-kvm            one per virtual machine
    cloonix-snf            one per interface that can be captured
    cloonix-webshark       one per capture open in the browser, it decodes
    cloonix-nat -a2b -c2c -sat -lte -bt-air   one per item; -lte runs the nr too

*cloonix cli nemo dump pid* gives those of a net.


One port for everything
=======================

A command, a shell, a copy, a capture all go through one tcp port, 45211 for *nemo*. The
connection is tls, and each frame in it is signed with the password of the net (an
hmac-sha256): a wrong signature closes the connection. On the machine of the net, the account
that started it goes by a unix socket instead, faster: the same frames, the first one signed, no
tls. The canvas has a port of its own, 4444,
https with a user and a password. What each protection stops: :doc:`safety`.


A shell with no address
=======================

.. image:: /svg/ssh_path.svg
   :align: center
   :width: 100%

A guest is named, not addressed. *cloonix-doorways* holds a pipe to each guest: a virtio
port of a kvm, a unix socket in a container. Take every interface down, flush the routes: the
shell still answers.

At the end of the pipe is the **agent**, the one program of cloonix in a guest. It carries the
shells and the files, answers the pings that make the circle blue on the canvas, makes the radios
of a kvm and its Bluetooth controller, and gives the place on the map to the guest.

The images hold nothing of cloonix. The agent comes with the server:

* **a kvm** gets it on a disc. Once booted, its *qemu-guest-agent* runs the line that mounts the
  disc on */cloonixmnt/cnf_fs* and starts the agent. A guest without *qemu-guest-agent* is made
  with *--no_qemu_ga* and reached by its *Console*;
* **a container** sees it in */cloonixmnt/cnf_fs*, read only. Its first process, *cloonixsbininit*,
  starts the agent and the syslog daemon of the image, waits for the interfaces, then runs the
  init of the image when *CLOONIX_WITH_SYSTEMD=1* asks for it.

The agent uses no library of the guest: one on musl, as alpine, runs it as any other.


The ports of a lan
==================

.. image:: /svg/lan_ports.svg
   :align: center
   :width: 100%

A lan is a bridge of the kernel, in the network namespace *cloonix_<net>*. No program is on the
way of a frame. The names there::

    _b_<lan>                         the bridge of a lan
    _k_<rank>_<obj_id>_<num_eth>     the port of a guest; the last number is 0 for a tap, a
                                     nat, a c2c

*rank* is the place of the net in *cloonix.cfg*, 1 for *nemo*. From the host::

    sudo ip netns exec cloonix_nemo ip link
    sudo ip netns exec cloonix_nemo tcpdump -ni _b_lan1

In a toy, *./nemocmd shell* first.
