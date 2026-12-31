================================
bt: a Bluetooth air for the kvm
================================

.. container:: inshort l2

   **Level 2, use.** Bluetooth Low Energy between virtual machines: give a kvm its controller, place
   it, read the state, capture. **Read before:** :doc:`items`, :doc:`radio`.

Bluetooth Low Energy, BLE, is the radio of the things near a person. A thing **advertises**: a few bytes, its name, what it
offers, sent on three channels. Another **scans**, hears it, and may **connect**: the two then talk on 37 other channels, hopping
from one to the next.

In a computer a chip, the **controller**, holds the radio, and linux with BlueZ drives it. A **bt** plays the controllers of the
kvm that join it, and the radio between them. Each guest sees an *hci0*, as a laptop does. Containers take none: the linux
kernel refuses Bluetooth in a network namespace.


Create it
=========

The guests need BlueZ: the image *bt_trixie.qcow2* has it, fetched by the first *add*. On an empty net, which
*cloonix cli nemo del all* makes::

    cloonix cli nemo add kvm kvm1 ram=1000 cpu=1 eth=1 bt_trixie.qcow2
    cloonix cli nemo add kvm kvm2 ram=1000 cpu=1 eth=1 bt_trixie.qcow2
    cloonix cli nemo add bt bt1
    cloonix cli nemo cnf kvm1 bt=bt1
    cloonix cli nemo cnf kvm2 bt=bt1
    cloonix cli nemo cnf kvm2 map x=10 y=0
    cloonix cli nemo cnf bt1 show

The *ok* of *bt=* means that *hci0* is there. A kvm that still boots makes it wait, 180 s at most for its agent, then 25 s for the
controller. Past that the refusal says what is missing, and the controller comes when the agent answers. *bt=off* takes it away.

16 kvm at most on a bt, 4 connections at most for each. A machine has the same address each time, *02:cb* and four bytes drawn from its
name.


The settings
============

.. code-block:: none

    cnf <kvm> bt=<bt>|off          its controller on the air, or none
    cnf <bt> <kvm> tx=<dBm>        its power, -20 to 20, 0 by default
    cnf <bt> env=indoor|open|free  how fast the signal falls, indoor by default
    cnf <bt> show                  the machines, the connections
    cnf <bt> sniff=on|off          the capture of the air

The place of a machine is the one of the map, *cnf <kvm> map x= y=* (:doc:`radio`); without one it is at 0 0. The signal falls with the
distance: half the packets are lost near -95 dBm. *map off* takes a machine off its bt too.


Read its state
==============

::

    cloonix cli nemo cnf bt1 show

    bt bt1: 2 kvm on the air, env indoor, capture off
      kvm1 02:cb:bb:4b:a7:fe on x=0.0 y=0.0 tx=0 adv=on scan=off, adv 124,
      reports 0, pdus 0, lost 0, acl in 0 out 0
      kvm2 02:cb:ba:4b:a6:6b on x=10.0 y=0.0 tx=0 adv=off scan=on, adv 0,
      reports 83, pdus 0, lost 0, acl in 0 out 0

*adv* counts what a machine advertised, *reports* what it heard, *pdus* and *lost* the packets of its connections, *acl* those of its system.
A line per connection follows, with the strength between the two ends.


Capture it
==========

::

    cloonix cli nemo cnf bt1 sniff=on
    cloonix cli nemo sniff bt1

or, after the first line, a double-click on the item of the canvas. webshark decodes the advertising, the connections, L2CAP and ATT, with the names of
wireshark, *btle.*; an encrypted link is shown in clear, with the flag *btle_rf.flags.decrypted*.


The demos
=========

*cloonix/bt.py*: *k1* advertises, *k2* hears it at 5 m and no more at 300 m. *cloonix/bt_gatt.py*: *k2* connects to *k1*, reads a value, writes it, reads it
back.

The controller is one of Bluetooth 5.0, Low Energy only: the classic radio, BR/EDR, is not there.
