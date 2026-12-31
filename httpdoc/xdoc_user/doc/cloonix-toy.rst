===========
Cloonix toy
===========

.. container:: inshort l1

   **Level 1, discover.** Cloonix with no root, in one directory of your
   account: the download, the start, the canvas, and what a toy cannot do.
   **Read before:** nothing; for the words, :doc:`overview`.

The toy is the whole of cloonix inside a container that your account creates.
Nothing is installed: erase the directory and it is gone. It holds::

    <net>cmd      start, stop, shell
    bin           the client
    config        the certificate
    rootfs        the root of the container that holds cloonix

.. image:: /svg/toy_flow.svg
   :align: center
   :width: 100%


Install and start
=================

What the toy uses of the host, on debian and ubuntu; the line of the other distributions: section *What a toy uses* of
:doc:`system`::

    sudo apt install python3 wget xz-utils uidmap

When debian answers that you are not in the sudoers file: the section *By a package* of :doc:`installation`.

Ubuntu 24.04 and later refuse the container of the toy. This line opens it until the next boot; for good, and for SELinux
on Fedora and Rocky, the section *Unprivileged user namespaces* of :doc:`system`::

    sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0

Then, with no root::

    wget https://clownix.net/downloads/cloonix-toy.tar.xz
    tar xf cloonix-toy.tar.xz
    cd cloonix-toy
    ./bin/cloonix try

*try* sets the toy to its directory (*./setup.sh*), starts the net, makes a first network, tests it and opens the canvas.
It downloads nothing: with no image yet, its machines are made of the files of the toy itself, a shell, *ip*, *ping*,
*tcpdump* and little more. The image *trixie* is a Debian, that most labs and demos want::

    ./bin/cloonix get trixie

The same start by hand, with no network made, is::

    ./setup.sh
    ./nemocmd start

The images are in */var/lib/cloonix/bulk* when *setup.sh* finds it, shared with the other users and with an installed
cloonix; else in *~/cloonix_bulk*, that it makes, for all your toys. No *sudo* is needed.

.. container:: callout login

   *https://127.0.0.1:4444*, user *nemo*, password *nemoclown*, or
   *https://<ip>:4444* from another machine. The browser warns once about the
   certificate: *Advanced*, then *Proceed* or *Accept the Risk and Continue*. When
   another net *nemo* ran on this machine, take the address, the user and the
   password of the line *The canvas:* that *try* prints.

.. container:: callout warn

   The canvas answers on every address of your computer, and this password is
   public: who has it has a root shell in each machine of the net. On a network
   you share with others, change it before *try*
   (:doc:`configure`).

The *Demo* button plays the demos, *cloonix/cnt.py* of the package 0 first: two
containers and a ping. A demo fetches the image that it lacks. *Delete all*, in the header, erases every object and
keeps the server. To end::

    ./bin/cloonix stop

*./bin/cloonix start* starts it again, on an empty canvas, and says its address, its user and its password. To keep a
network: the end of :doc:`first-demo`.


On a computer with Windows
==========================

WSL2 is a linux inside Windows 10 and 11. In a PowerShell, once::

    wsl --install -d Ubuntu

Then the lines above, in the terminal of that Ubuntu, in your home there and not under */mnt/c*. The canvas opens in the
browser of Windows, at the same address. The kernels of WSL2 have what a toy asks, some of it as modules: *./bin/cloonix check*
gives the *modprobe* line of one that is not loaded. The wifi wants the kernel 6.18, MPLS is in none.

This is read in the configuration of its kernels 5.15, 6.6 and 6.18. WSL2 is not among the machines that the tests of
cloonix play.


What setup.sh says
==================

It writes the command *./nemocmd* and prints what the host allows. *try* types it for you and shows none of this; it says
*This toy has one user id only* when the ranges of ids below are missing::

    /dev/kvm usable as <user>
    /dev/vhost-net usable as <user>
    /dev/net/tun usable as <user>
    trixie.qcow2 exists in bulk, kvm demos should work
    user namespace: <user> onto 0 and subuid 100000+65536 onto 1..,
                    written by newuidmap/newgidmap of the host: every daemon runs
    mac80211_hwsim loaded wifi emulation should work

*./bin/cloonix check* says the devices and the modules at any time, with the line that repairs. One that is missing stops
its own demos only.

The net is *nemo*, or the first of the config that nobody runs on this machine: thirty students on one server type
the same line, each in his own toy, and each has his own net, its address and its password at the end of *try*. When
all are taken, *try* makes one more, *of_<user>*. A name of yours, typed the first time, is made too::

    ./bin/cloonix try alice

*./bin/cloonix learn* goes on: networks to repair, one after the other (:doc:`exercises`).

*setup.sh* works once per extraction: a second net is a new extraction in another directory. The
directory may be moved, its net stopped: the next start sets it to its new place. A *sudo* typed
before these commands changes nothing: the toy is still made for you and runs as you.


The command line
================

The toy carries the client. With its *bin* first in the PATH of the terminal, every line of
this book works as written; *cloonix start* is *./nemocmd start*. In a new terminal, type the first two lines again::

    cd cloonix-toy
    export PATH=${PWD}/bin:${PATH}
    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo ssh cnt1

*./nemocmd shell* opens a shell inside the container of the toy.

The server of a toy sees one directory of the host, that of the images,
under the name */root/bulk_host*. So a directory to share with a container is
made in bulk, and *vmount=* names it */root/bulk_host/<name>*.


What a toy does not do
======================

==========================  ====================================================
not in a toy                why
==========================  ====================================================
*cloonix/limit.py*          a toy has no cgroup of its own: *cnf cpu= ram=* of a
                            container is refused
*cloonix/systemd.py*        for the same reason systemd does not start in a
                            container
*cloonix/phy.py*            it copies the bundle of the host into a guest
*cloonix/realnet.py*        it does the same
*tap*, *phy* on this host   the toy has a network of its own, without the cards
                            and the bridges of the host: use a *nat*
==========================  ====================================================

The four demos are left out of its list. A container asked with
*startup_env=CLOONIX_WITH_SYSTEMD=1* starts without systemd, and
*/run/cloonix_no_systemd* in it says why. When systemd matters, start the toy
this way, on a host that has a systemd user session::

    systemd-run --user --scope -p Delegate=yes ./nemocmd start

*cloonix/c2c.py* joins three nets: start *mito* and *fido* first, from the
bundle or from two other toys, the tarball extracted in two more directories, *./bin/cloonix start mito* in one and
*./bin/cloonix start fido* in the other.

The bundle and a toy run on one machine with two different nets.


Daemons that drop their privileges
==================================

named, dnsmasq, postfix, mosquitto, nginx, haproxy and asterisk start as root,
then take another user. In a toy the kernel allows it only when the host has the
tools *newuidmap* and *newgidmap*, and a range of ids for your account in
*/etc/subuid* and */etc/subgid*. Most distributions have both. When one is
missing, *setup.sh* says which, and gives the line that adds the ranges::

    user namespace: <user> onto 0 only, because /etc/subuid has no line for <user> (uid 1000)

    sudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 <user>

The line of *What a toy uses*, in :doc:`system`, installs the tools. The ranges are 65536 ids at least and must not cover those of another
user. Then extract the toy again in another directory, and there *./bin/cloonix try*. *cat config/idmap*, in the toy, says
*subuid* when it has the ranges, *single* when it has not.

Without the ranges those daemons die, and their demos say so and stop: *address/dns* and *dhcp*, *cloonix/nginx*,
*services/proxy*, *smtp*, *mqtt* and *asterisk*, *satellite/internet*, *leo*, *priorities* and *sensors*. Everything else
works.


The certificate
===============

*setup.sh* takes the certificate of the cloonix installed on the machine, else
the one of the toys, *~/.cloonix_cert*, that the first of them makes, so that the browser warns
once for all. On anything but a private machine, put your own in
*config/cloonix_cert.pem* and *config/cloonix_key.pem*, and change the password
(:doc:`configure`).


When the start fails
====================

The reason is on the terminal; :doc:`troubleshooting` has the fix of each. The
logs::

    ~/cloonix_kerr/<net>.log
    <toy>/rootfs/root/cloonix-init-starter.log
    <toy>/rootfs/cloonix/cloonfs/var/log/syslog

*./nemocmd stop* clears what a failed start left.


The wifi and the c2c of a toy
=============================

Both want sockets of 4 MB, and a toy has no more than the host allows, some 200 kB: a tcp loses
packets there and slows down. The syslog says it. To give them, on the host, before the start::

    sudo sysctl -w net.core.rmem_max=4194304 net.core.wmem_max=4194304


Removing the toy
================

::

    ./bin/cloonix stop
    cd ..
    unshare --map-root-user --map-auto rm -rf cloonix-toy
    rm -rf ~/cloonix_kerr ~/.cloonix_cert ~/cloonix_bulk ~/.local/state/cloonix

*unshare* is there for the files that the daemons of the containers wrote under
other ids; without the ranges of ids above, *rm -rf* alone. The last line erases all that a stopped toy leaves outside its
directory: the logs, the certificate, the images, the list of the exercises done.

Twelve more toys carry one subject each: `Toy demos <../../build-toy/toy.html>`_. Their machines are made of the files of
the toy, no image is wanted. *./bin/cloonix try* plays the first demo of the subject, then says what to type for the others;
the labs and the exercises of *cloonix learn* are in the plain toy.
