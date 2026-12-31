==================
Preparing the host
==================

.. container:: inshort l1

   **Level 1, discover.** What the host gives cloonix, the symptom when a
   piece is missing, the command that gives it.
   **Read before:** :doc:`cloonix-toy` or :doc:`installation`.

With the bundle or a package, containers on cables need no setting of the host. The rest
depends on what you want to run. Once cloonix is installed, one command looks at the
devices, the modules and the limits, and prints the repair under each line that is not *ok*::

    cloonix check

.. image:: /svg/host_four.svg
   :align: center
   :width: 100%

======================  ================================================
for                     the host gives
======================  ================================================
cloonix                 an x86-64 processor, *python3* 3.9 or later
containers              linux 5.19 or later (*uname -r*), a toy apart
a toy                   the user namespaces open to your account
virtual machines        hardware virtualisation, three devices
wifi of containers      the module *mac80211_hwsim*
many systemd guests     a higher inotify limit
the canvas              a current firefox or chromium, on any machine
======================  ================================================

No package is installed for the server: every program and library is in the delivery.


What a toy uses
===============

*python3* runs the command *cloonix*; that of openSUSE Leap 15 and of Rocky 8 is 3.6, too old. *tar* wants *xz*. *newuidmap* lets the daemons that leave root run in the containers
of a toy, named, dnsmasq, nginx, haproxy, postfix, mosquitto, asterisk. One line gives them all::

    debian, ubuntu   sudo apt install python3 wget xz-utils uidmap
    fedora, rocky    sudo dnf install python3 wget tar xz shadow-utils
    opensuse         sudo zypper install python3 wget tar xz shadow
    arch             sudo pacman -S --needed python wget xz shadow
    alpine           sudo apk add python3 tar xz shadow-uidmap

A toy looks for *newuidmap* at its first start only: installed later, it wants the toy extracted again in another directory
(:doc:`cloonix-toy`).


KVM
===

The processor must offer virtualisation. A count of zero here means that it is
off in the bios, under the name *VT-x*, *AMD-V* or *SVM*, or that this host is itself a virtual machine (*Nested
guests*, below)::

    grep -Ec '(vmx|svm)' /proc/cpuinfo


Access to the devices
=====================

The user that starts cloonix reads and writes three devices. Until the next
boot::

    sudo setfacl -m u:${USER}:rw /dev/kvm /dev/vhost-net /dev/net/tun

*setfacl* is in the package *acl*. For a device that is not there, *cloonix check* gives the *modprobe* line; a toy that
runs takes it at its next start. For good, from the next boot, for every user of the machine::

    echo vhost_net | sudo tee /etc/modules-load.d/cloonix.conf
    sudo tee /etc/udev/rules.d/65-kvm.rules << EOF
    KERNEL=="kvm", MODE="0666"
    KERNEL=="vhost-net", MODE="0666"
    EOF

*/dev/kvm* can be given to one group instead, from the next login::

    sudo usermod -a -G kvm ${USER}


Unprivileged user namespaces
============================

A toy is a container made by your user, and the kernel can forbid that:
*./nemocmd start* then ends on *does this host let a user have a user namespace
?*. The bundle and the packages are not concerned. Ubuntu 24.04 and later
forbid it by default; to open it, for good::

    echo 'kernel.apparmor_restrict_unprivileged_userns = 0' | sudo tee /etc/sysctl.d/90-userns.conf
    sudo sysctl --system

On Fedora and Rocky, cloonix is tested without SELinux. If it refuses something, this makes it permissive until the next
boot; *SELINUX=permissive* in */etc/selinux/config* keeps it so::

    sudo setenforce 0


Many containers running systemd
===============================

A container that runs systemd (*startup_env=CLOONIX_WITH_SYSTEMD=1*) takes about
five inotify instances, and the kernel gives 128 to each user. Past about
twenty-four, one starts, then dies a second later with no error. The first line raises the limit now, the second for
good::

    sudo sysctl -w fs.inotify.max_user_instances=8192
    echo 'fs.inotify.max_user_instances = 8192' | sudo tee /etc/sysctl.d/90-cloonix.conf


Wifi emulation
==============

The radios of the containers come from a module of the host, which cloonix never
loads itself. Once per boot, before the *add*, even while a net runs::

    sudo modprobe mac80211_hwsim radios=0

Without it, *add cnt ... wlan=1* is refused, and gives this line. When *modprobe* does not find the module, the
distribution leaves it out of its kernel, as on the Fedora, Rocky and Alpine machines of the tests, or puts it in another
package, *linux-modules-extra-$(uname -r)* on Ubuntu 24.04. The radios of a virtual machine are made
in its own kernel and need nothing of the host. The use of both: :doc:`wifi`.


Other modules
=============

Some demos need a module of the host: *8021q* for the vlans, *bridge* for the spanning tree and the roaming,
*vxlan*, *openvswitch*, *batman-adv*, *wireguard*, *tun* for openvpn and tinc. Such a demo stops and gives the
*modprobe* line.

*cnf cpu= ram=* on a container needs cgroup v2 on */sys/fs/cgroup*, which every
recent distribution has; without it each container starts with a warning.


Nested guests
=============

A cloonix inside a virtual machine, a cloonix one included, needs the *nested*
parameter on the host of that machine::

    cat /sys/module/kvm_intel/parameters/nested

If the answer is N or 0, every virtual machine stopped::

    sudo rmmod kvm_intel
    sudo modprobe kvm_intel nested=1

For good::

    echo 'options kvm_intel nested=1' | sudo tee /etc/modprobe.d/kvm-nested.conf

On an AMD processor, *kvm_amd* takes the place of *kvm_intel* in these lines.

