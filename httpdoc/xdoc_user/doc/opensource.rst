====================================
The open sources cloonix is built on
====================================

.. container:: inshort l2

   **Level 2, use.** What cloonix takes from other projects, and who wrote them.
   **Read before:** :doc:`overview`.

What runs a net is code of cloonix, on the linux kernel. The page of the canvas, the decoding of the packets, the
console and the images come from other projects.

.. image:: /svg/opensource_timeline.svg
   :align: center
   :width: 100%


The kernel under it
===================

**kvm, virtio, vhost: the virtual machines.** KVM was written by Avi Kivity at Qumranet in 2006 and came in linux in
2007: a program uses */dev/kvm* to run the code of a guest on the processor. That program is *cloonix-kvm*. The virtio
devices of the guests were designed by Rusty Russell in 2007, vhost by Michael Tsirkin in 2009. The qcow2 disks and the
*qemu-guest-agent* of the images come from QEMU, begun by Fabrice Bellard in 2003.

**The bridge: the lans.** Written by Lennert Buytenhek, in linux since 2001, kept for years by Stephen Hemminger.

**Namespaces and cgroups: the containers.** The first namespace, that of the mounts, by Al Viro in 2002, that of the
users by Eric Biederman in 2013; the cgroups by Paul Menage and Rohit Seth at Google in 2007. Docker, by Solomon Hykes in 2013, made them known. *cloonix-box* makes the
containers of cloonix.

**mac80211_hwsim: the wifi.** The simulated card of the kernel, by Jouni Malinen in 2008, the author of hostapd and
wpa_supplicant.

**The tcp of linux: the nat.** The idea of a network with no privilege comes from SLiRP, by Danny Gasparovski in 1995,
then from passt, by Stefano Brivio in 2021: one socket of the host for each connection of the guest. *cloonix-nat* does
it with the tcp of the kernel.


Compiled or served with cloonix
===============================

**Wireshark: webshark.** Begun by Gerald Combs in 1998 as Ethereal, renamed in 2006. Cloonix compiles its dissectors
without its Qt interface. The capture format and the filters of *sniff* are those of tcpdump and libpcap, by Van Jacobson,
Craig Leres and Steven McCanne in 1988.

**OpenSSL: the two ports.** Begun as SSLeay by Eric A. Young and Tim Hudson in 1995, OpenSSL since 1998.

**dtach: the console of a kvm.** By Ned T. Crigler in 2004: the detach of GNU screen, alone.

**noVNC and xterm.js: the desktop and the terminals of the canvas.** noVNC, by Joel Martin in 2010, speaks the RFB of
VNC, written at the Olivetti Research Laboratory and released in 1998. xterm.js was begun at SourceLair in 2014 from the
term.js of Christopher Jeffrey.

**Debian: the images.** Founded by Ian Murdock in 1993; *trixie* is its release 13. mmdebstrap, by Johannes Schauer Marin
Rodrigues in 2018, assembles the trees without root.

The software that the demos run, FRR, BIND, strongSwan and the others, has its history at the head of each demo.
