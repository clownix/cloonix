=====================
Installing the bundle
=====================

.. container:: inshort l1

   **Level 1, discover.** Cloonix for every user of a machine, installed once
   as root: the package or the bundle, the guest images, the removal. With no
   root at all: :doc:`cloonix-toy`.

Two forms of the same installation. Afterwards each user runs his own nets,
as ordinary processes. The host is an x86-64 machine, with *python3*, 3.9 or later, for the command
line, and linux 5.19 or later for the containers (*uname -r*).


By a package
============

The bundle in the form each manager knows, with its libraries: one package
serves every release of a distribution::

    debian, ubuntu   sudo apt install ./cloonix___LAST___amd64.deb
    fedora, rocky    sudo dnf install --nogpgcheck ./cloonix-__LAST__-1.x86_64.rpm
    opensuse         sudo zypper install --allow-unsigned-rpm ./cloonix-__LAST__-1.x86_64.rpm
    arch             sudo pacman -U cloonix-__LAST__-1-x86_64.pkg.tar.xz
    alpine           sudo apk add --allow-untrusted ./cloonix-__LAST__-r0.apk

They are on https://clownix.net/downloads.html, their sha256 in *SHA256SUMS*. Type the line in the directory where the
browser has put the file. On any other distribution, take the bundle. Then each user types *cloonix try* (*First run*, below).

A debian installed with a password for root gives *sudo* to nobody: *<user> is not in the sudoers file*, or *sudo: command
not found*. This line, which asks the password of root, gives it to your account; then log out and in again::

    su - -c "apt install -y sudo && usermod -aG sudo $USER"

* The configuration is */etc/cloonix/cloonix.cfg*. An upgrade keeps it as you
  changed it.
* The machine makes its own https certificate at the installation.
* *Cloonix* is in the menu of the desktop: it opens a terminal on *cloonix try*.
* On Fedora and Rocky, cloonix is tested without SELinux: :doc:`system` has the line, if it refuses something.


By the bundle
=============

.. image:: /svg/install_bundle.svg
   :align: center
   :width: 100%

It carries its own libraries and runs on any distribution::

    wget https://clownix.net/downloads/cloonix-bundle.tar.gz
    tar xvf cloonix-bundle.tar.gz
    cd cloonix-bundle
    sudo ./install_cloonfs

What it writes::

    /usr/bin/cloonix                             the client, a link; every other
                                                 /usr/bin/cloonix* is erased
    /usr/libexec/cloonix/cloonfs                 binaries, libraries, etc/cloonix.cfg
    /usr/libexec/cloonix/insider_agents          the agent given to each guest
    /usr/share/cloonix/demos                     the demos
    /usr/share/cloonix/pcap                      the captures of PcapRec
    /usr/share/cloonix/cert                      the https certificate, made on this machine
    /var/lib/cloonix/bulk                        the guest images, writable by all
    /var/lib/cloonix/<net>                       the work directory of a net

One binary is setuid root, *cloonix-suid-power*. Every account of the machine
can start a net, and can read the passwords and the key of the certificate:
the section *On a machine that others reach* of :doc:`safety` closes that, in
a few minutes.

A second install keeps the *cloonix.cfg* you changed, adds the nets of the
new one that it has not, and puts the new one beside,
*/usr/share/cloonix/cloonix.cfg.shipped*. It keeps the certificate
too, unless that one ends within 30 days. To make a new one::

    sudo CLOONIX_REPLACE_CERT=1 ./install_cloonfs

A directory of your demos that has the name of a shipped one is put aside, and
the installation says where.

An installation, by either form, and the removal of the package are refused while a net
runs, and say so. One machine has the package or the bundle: the last installed takes the
place of the other, with the *cloonix.cfg* that it brings. When you have changed yours, copy it
before.


Guest images
============

The installation brings no guest. *cloonix get* fetches them into
*/var/lib/cloonix/bulk*, *.qcow2* for a virtual machine, no suffix for a
container::

    cloonix get                                   # the list, * for those bulk has
    cloonix get trixie.qcow2 trixie frr_trixie

A download that was cut goes on at the next *get*, and the sha256 is checked.
*--again* fetches an image anew. The size is on the screen while the image comes; when the disk has not the room, four times
the download for a *.qcow2*, *get* refuses and says how much it wants. A class room or a machine with no internet takes
them from a copy of the site, with its directories *cnt_bulk*, *kvm_bulk*,
*cnt_demo_bulk*, *kvm_demo_bulk* and its *SHA256SUMS*::

    export CLOONIX_DOWNLOADS=http://192.168.1.10/downloads
    export CLOONIX_DOWNLOADS=file:///media/key/downloads

A container image is extracted once, by the first *add* that asks for it, into
*trixie_targz* beside it: that first *add* takes longer. All the nets share
that tree, read only. To change an image, or have a container that keeps its
changes: :doc:`rootfs`.


First run
=========

::

    cloonix try

It fetches the image of the first machines after a question, starts the net *nemo*, makes a network, tests it and opens the
canvas, *https://127.0.0.1:4444*, user *nemo*, password *nemoclown*. The browser warns once about the certificate:
*Advanced*, then *Proceed* or *Accept the Risk and Continue*. This password is public, and the port open on every address of the
host; on a shared network, change it before (:doc:`configure`). When *nemo* is taken by another account, *try* says which net
is yours; for more than five accounts at once, the section *Add a net* of :doc:`configure`. The same by hand::

    cloonix get trixie
    cloonix start nemo
    cloonix cli nemo apply two_sites --test

*cloonix stop nemo* ends the net and erases its network; after a boot no net runs, *cloonix start nemo* starts it, empty. To
keep a network, before the stop, then to have it again::

    cloonix cli nemo dump lab mine.yml
    cloonix cli nemo apply mine.yml

*cloonix check* says what the machine lacks for the virtual machines and the wifi, and the command that gives it. A message
that you do not understand: :doc:`troubleshooting`. Next: :doc:`first-demo`.


Erasing cloonix from the host
=============================

*cloonix list* names the nets that run: *cloonix stop* them first. The package goes by its manager: *sudo apt remove cloonix*, *dnf remove*,
*zypper remove*, *pacman -R*, *apk del*. The bundle::

    sudo rm -rf /usr/libexec/cloonix
    sudo rm -f /usr/bin/cloonix*
    sudo rm -rf /usr/share/cloonix

Then, for both, the images, the work directories of every user, what is left of the demos and of the configuration, and,
for each user, the list of the exercises done::

    sudo rm -rf /var/lib/cloonix /usr/share/cloonix /etc/cloonix
    rm -rf ~/.local/state/cloonix
