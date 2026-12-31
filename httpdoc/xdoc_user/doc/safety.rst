==========================
Safety and attack surface
==========================

.. container:: inshort l3

   **Level 3, understand the inside.** What holds as installed, with the test that shows it,
   what to do in a few minutes on a machine that others reach, what is not protected.
   **Read before:** :doc:`installation`.

**The password of a net is its key.** Who has it is root in each guest, and acts on the host as the
account that started the net: a container can be given any directory of that account. The shipped
passwords are public and the two ports listen on every address of the host: change the password
before a stranger can reach the net.


What holds as installed
=======================

.. image:: /svg/security.svg
   :align: center
   :width: 100%

There is nothing to do for these:

.. list-table::
   :header-rows: 1
   :widths: 40 36 24

   * - protection
     - what it stops
     - the test that shows it
   * - The password signs each message of the command line (hmac-sha256) and opens the canvas; a
       wrong one is refused, its address said in the syslog. On the machine of the net, by the
       socket that your account alone can open, the first message alone is signed
     - somebody on the network without the password
     - *sub_open_ports.py*
   * - tls on the two ports, a certificate made on your machine
     - somebody who listens on the network
     - *sub_web_cert.py*
   * - 256 connections on one port, 128 on the other; when they are taken, the oldest that has not
       shown the password gives its place
     - a flood that would keep you out
     - *sub_open_ports.py*
   * - The canvas answers its own pages only, and says so to the browser (*Origin*, a content
       security policy)
     - a page of another site, open in your browser
     - *sub_open_ports.py*
   * - One setuid program, *cloonix-suid-power*, with a fixed list of requests; the directories of
       a net are closed to the others
     - another account of the machine
     - *sub_suid_refusals.py*
   * - A container is in a user namespace: its root is your account, with no disk of the host among
       its devices
     - a container that wants to be root of the host
     - *sub_escape_cnt.py*
   * - The system calls and the sockets that a lab does without are refused to a container (seccomp)
     - a container that looks for a fault of the kernel
     - *sub_escape_cnt.py*
   * - *cloonix-kvm* leaves root before it reads an image, then keeps the system calls and the files
       it needs (seccomp, landlock)
     - a virtual machine that would have taken hold of it: no file of your home read or changed, no
       socket made, no program started
     - *check_kvm.py*
   * - An image that names another file as its base is refused when that file is no disk
     - an image made to read your files
     - *check_disk.py*
   * - The nat refuses to a guest the two ports of a net that still has its shipped password
     - a guest that wants to command the net it is in
     - *sub_open_ports.py*
   * - The shell of root in a guest is given to its root alone
     - a simple user of a guest
     - *sub_guest_users.py*
   * - *cloonix-webshark*, which reads the frames of the guests, reads no file of yours but its
       captures, writes none, starts no program of the host (landlock)
     - a frame made to break a dissector
     - *sub_webshark_confined.py*
   * - *cloonix get* checks the sha256, follows no link that it finds in bulk, and is never sent
       from https to http
     - another account that lays a trap in bulk, a detour on the way of an image
     - *check_get.py*

The tests are in the directory *debug* of the `sources <https://github.com/clownix/cloonix>`_, for
anyone to run. Those in *sub_* want the nets *nemo* and *mito* started, and the images *trixie* and
*trixie.qcow2*; the others no net::

    cd debug
    ./sub_open_ports.py
    ./sub_escape_cnt.py
    ./check_kvm.py
    ./fuzz/fuzz.sh 60

The last gives damaged frames, images, requests and settings, a minute each, to the programs that
read them; it needs *clang* and *libclang-rt-dev*.


On a machine that others reach
==============================

.. image:: /svg/hardening.svg
   :align: center
   :width: 100%

Each step stands alone, but three wants two.

**One, the passwords.** In *cloonix.cfg*, net by net: :doc:`configure`. Nothing slows somebody who
tries them on port 45211, some thousands a second: let the machine choose a long one::

    python3 -c "import secrets; print(secrets.token_hex(12))"

**Two, a group.** Once the group *cloonix* exists, only root and its members start a net. It holds
at once, with no new login::

    sudo groupadd cloonix
    sudo usermod -aG cloonix bob

*sudo gpasswd -d bob cloonix* takes him out, *sudo groupdel cloonix* opens cloonix to all again.

**Three, the passwords and the key read by that group alone**::

    sudo chown root:cloonix /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg /usr/share/cloonix/cert/cloonix_key.pem
    sudo chmod 640 /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg /usr/share/cloonix/cert/cloonix_key.pem

A session opened before step two is told *cloonix_config.py is there but not readable by this
shell*: log out and in again, or type *newgrp cloonix* in that terminal.

**Four, an image removed by its owner only**. Every net still uses every image::

    sudo chmod 1777 /var/lib/cloonix/bulk

A new installation undoes steps three and four: do them again after it.

**Five, tls or nothing.** The client goes on in clear, and says so, with a server that has no tls. In
its environment, this refuses instead::

    export CLOONIX_REQUIRE_TLS=1

**Six, your own certificate**, then step three for its key. *CLOONIX_TLS_DIR* names another
directory that holds the pair::

    sudo cp my_cert.pem /usr/share/cloonix/cert/cloonix_cert.pem
    sudo cp my_key.pem /usr/share/cloonix/cert/cloonix_key.pem

**Seven, the firewall.** Let in 45211 for the command line and 4444 for the canvas, from the machines
that need them. What cloonix listens on::

    ss -ltnp | grep cloonix


What is not protected
=====================

* **As installed**, every account of the machine starts a net, reads the passwords, so opens the nets
  of the others, and can replace an image: steps one to four.
* **A guest behind a nat** reaches the internet, the network of the host, and by 10.117.0.1 the ports
  of 127.0.0.1 of the host. Those of cloonix are open to it once the password of the net is yours.
* **What you play from somebody else.** A demo is a program run by your account: read it first. A lab
  file can give files of yours to its machines: *apply* names those outside its directory, and with
  *--dry* does nothing else. An image can name another disk of yours as its base, and its guest reads
  that disk.
* **One password a net**: no accounts, and no record of who did what.
* **The certificate is not checked** by the command line: tls hides the messages from who listens, not
  from who puts himself in the middle. A message sent in clear can be sent again by who heard it.
* **A c2c** travels in clear between its two nets.
* **The network of the host**: who holds a net can put any of its Ethernet interfaces in a lan.
* **The kernel of the host** is the one of the containers, and runs the virtual machines: cloonix
  does not close its faults. Keep it up to date.
* **What stays root**: *cloonix-suid-power*, *cloonix-lan*, which makes the lans and reads no frame,
  and the start of each program that opens an interface.
* **The images** and their *SHA256SUMS* come from the same site: the sum says that a copy is whole,
  not who made it. The bundle can be made again from its sources, the same byte for byte:
  `Building from the sources <../../build-dev/doc/building.html>`_.

**What is inside**: cloonix carries a few parts of debian, openssl, the libc and the other libraries under its programs.
*/usr/libexec/cloonix/cloonfs/share/cloonix/licences* has the licence of each, its version in the name, and
*sbom.json*, the list in the CycloneDX format: a scanner that reads it says if one of them has a known hole. In a toy
it is *rootfs/cloonix/cloonfs/share/cloonix/licences*, with a package */usr/share/doc/cloonix/licences*.

Landlock wants linux 5.13, and 6.7 to refuse the tcp ports to webshark. In a toy nothing is root of
the host: whatever breaks gives the account of its user, no more. The root of a container is there the
root of the toy, the system calls above refused to it all the same.
