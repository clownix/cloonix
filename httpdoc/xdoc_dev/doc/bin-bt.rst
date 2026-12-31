=============
The bt helper
=============

.. container:: inshort l3

   **The processes.** The air of a *bt*, in C: why the kvm only, the way of an
   HCI packet from the kernel of a guest to the air, the files, the tests.
   **Read before:** :doc:`bin-switch`; the chapter *bt* of the user book.

A *bt* is an air of Bluetooth Low Energy. The kernel of each kvm drives a
controller that cloonix emulates; the radio between the controllers follows the
map, and every packet of the air can be captured.


Why the kvm only
================

Linux refuses a Bluetooth socket, *AF_BLUETOOTH*, in any network namespace but
the first one: *bt_sock_create* of *af_bluetooth.c* answers *EAFNOSUPPORT*. A
container of cloonix has a namespace of its own, so no bluetoothd and no HCI
socket in it. A kvm has its own kernel: BlueZ runs there as on a laptop.

*hci_vhci* gives a controller to a program: the program opens */dev/vhci*, the
kernel makes an *hci<n>*, and every HCI command, event and ACL packet of that
controller goes through the file, in the H4 framing, a byte of type then the
packet. The agent of the guest holds that file and relays its packets; the
controller itself runs on the host, one process per air, so that the air and its
capture are on one clock.


The files
=========

::

    bt_air/src     cloonix-bt-air, the air of a bt; what it shares with a
                   sat and an lte, the lines of the server, the capture, is
                   radio_item.c of sat/src
      bt_run.c     the process of a net: its control link to the server,
                   the seqpacket <root>/a2b/b<bt> of doorways, one
                   connection a kvm, its first message the name of the kvm
                   (glob_include/bt_link.h); a controller a kvm, kept by its
                   name with its place, its address 02:cb and fnv-1a of the
                   name; the keys <kvm> x= y= tx= and env=, the show, the
                   capture on its socket; asleep until the next event
      bt_hci.c     the HCI of a controller: the commands of an LE-only
                   controller of btdev.c of BlueZ, the test modes, LE Encrypt and
                   P-256 aside; Command Complete and Command Status; the
                   events under the masks of the host; the acl both ways,
                   an acl packet of 27 bytes one pdu of the air, its
                   completion told once acknowledged
      bt_ll.c      the link layer and the radio: advertising on 37, 38, 39,
                   passive and active scanning, the filter of duplicates,
                   the accept list, CONNECT_IND, the connection events and
                   their SN and NESN, the procedures of version, features,
                   connection update, encryption (the ltk of both ends
                   compared: equal, encrypted; not, a MIC failure),
                   termination; the supervision timeout, the first six
                   events; the rssi of radio_loss_db at 2440 MHz
      bt_cap.c     the capture, LINKTYPE 256, its CRC that of wireshark,
                   to its subscribers, by the pcap_fan.c of the io library
                   as the lte, the sat and the air of the wifi; the pdus
                   of an encrypted link marked decrypted, sent in clear
      bt_test.c    the selftest, in a program of its own
    cloonix_agent  bt.c: /dev/vhci opened at bt_on, hci_vhci loaded first,
                   the vendor packet of HCI_PRIMARY written at once; each H4
                   packet of the kernel to the host, bt_frame, and each of
                   the host to the kernel; bt_off closes it; bt_none.c of a
                   cnt answers bt_ko
    doorways       kvmbt.c: kvmbt_on <bt> of the server, the connection to
                   the air made and joined before the agent is asked, asked
                   again each 3 s until it says; a connection made again
                   restarts the controller of the guest, bt_off then bt_on,
                   so that the kernel and the air start from one reset
    the server     bt.c, a helper record of a2b.c with no
                   attachment, the kvm whose kernel drives its controller
                   (bt_kvm_up and bt_kvm_down of the air, at the first
                   packet of a kvm and at its leave); map.c: bt= a key of
                   a kvm, answered by ack_pending once the controller is
                   on the air or off it, 25 s at most, after 180 s at most
                   for the agent of a kvm that boots, its place told the
                   air as the map moves it, kvmbt_on again at each
                   declaration of its backdoor, every kvm off a bt before
                   its helper is killed; the topology carries the kvm of
                   each bt, the canvas draws them dashed to it

On the wire of the rpc: *bt_add*, the *bt* of the topology, *bt_frame* and
*bt_ctrl* between the agent and doorways.

The bounds, *bt.h*: 16 controllers an air, 4 connections a controller, 64 pdus
waiting at an end of a link, those past them dropped with a WARNING, 16
addresses in an accept list.


The tests
=========

::

    cloonix-bt-air-selftest   the controllers and the air, no net; of the developer
                              only, made as that of the sat
    debug/sub_bt_air.py       the air out of a net: the test is its server and
                              two kvm
    debug/sub_bt.py           a bt made by the server, a kvm on it, its hci0
    debug/sub_webshark_bt.py  the capture of the selftest read by webshark

The dissector is *webshark/epan/dissectors/packet-btle.c*, on the link type 256.
What is not there: :doc:`todo`, the entry *Bluetooth*.
