==================
The speed of a net
==================

.. container:: inshort l2

   **Level 2, use.** What each path of a net carries, what limits it, the lines that measure
   it on your computer. **Read before:** :doc:`items`.

A cable of cloonix has no speed of its own: it goes as fast as the cpus of the computer. For a cable as
slow as a real one, put an **a2b** on the way::

    cloonix cli nemo add a2b cable
    cloonix cli nemo cnf cable A2B rate=12500       # 100 Mbit/s
    cloonix cli nemo cnf cable B2A rate=1250        # 10 Mbit/s the way back
    cloonix cli nemo cnf cable A2B delay=20         # 20 ms on the way


What each path carries
======================

.. image:: /svg/flow_speeds.svg
   :align: center
   :width: 100%

::

    path                       tcp, 4 streams    udp of 1400 bytes   frames of 64 bytes
                                      Gbit/s                Gbit/s        thousands a s
    cnt > host, tap                   131.7                   4.2                  536
    cnt > kvm, a lan                   53.3                   4.0
    host > cnt, tap                    43.6
    cnt > cnt, a lan                   43.2                   4.3                  588
    cnt > host, nat                    38.2                   7.7
    kvm > host, nat                    32.8                   1.1
    kvm > kvm, a lan                   29.2                   0.6
    host > kvm, nat                    26.5
    host > cnt, nat                    23.8
    cnt > cnt, an a2b                  23.6                   7.8                  452
    cnt > cnt, a c2c                    9.6                   4.1                  550
    kvm > kvm, an air                   1.9                   0.7
    cnt > cnt, an air                   1.6                   2.4

    a sniff read by a client          3239 Mbit/s, 289 000 packets a second
    scp, host to guest                1482 MB/s to a cnt, 323 MB/s to a kvm
    scp, guest to host                682 MB/s from a cnt, 412 MB/s from a kvm

Each flow alone, udp and small frames at the highest rate that loses less than 1%, in a virtual machine of 4
cpus that ran cloonix and all its guests, on an Intel i9-9900K. On an i7-7700 the tcp is 76 to 95% of this table. Your
figures follow your cpus.


What sets the figure
====================

* **The number of frames, not of bytes.** The tcp of linux gives the kernel segments of up to 64 kB, and a lan
  passes them whole. A udp datagram leaves its sender alone; an a2b, a c2c and a nat join those that wait.
* **A kvm that sends udp**: one of its cpus is the limit, one datagram after the other.
* **An a2b, a c2c and a nat** go through a process. A flow stays on one of its threads, which is its limit: four
  flows go faster than one through an a2b. A c2c has one thread a direction, whatever the flows. An a2b with a delay, a
  rate or a loss serves its flows in turn: 8 Gbit/s through a delay of 5 ms, less with a rate or a loss, which take the
  segments apart.
* **An air** gives each frame to every radio in range, as a radio does; the distance on the map lowers the rate
  (:doc:`radio`).
* **A sat, an lte and an nr** go at the rate of the system they play, not of the computer.
* **A long mtu** helps: 9000 on the two ends about doubles the tcp of two containers.

A flow slower than the table: a *sniff* or a webshark open on its way, another net or a demo that shares the
cpus, a *cpu=* cap on the guest, an a2b with a setting on the path. A queue that overflows says so in the
syslog (:doc:`troubleshooting`).


Measuring it
============

::

    cloonix cli nemo add cnt snd eth=1 perf_trixie
    cloonix cli nemo add cnt rcv eth=1 perf_trixie
    cloonix cli nemo plug snd eth0 lan1
    cloonix cli nemo plug rcv eth0 lan1
    cloonix cli nemo cnf snd eth0 ip=10.0.0.1/24
    cloonix cli nemo cnf rcv eth0 ip=10.0.0.2/24
    cloonix cli nemo ssh rcv "iperf3 -s -D"
    cloonix cli nemo ssh snd "iperf3 -c 10.0.0.2 -P 4 -t 10"

Then udp, and the tcp of a card with no offload, cut in frames of 1500 bytes by its sender::

    cloonix cli nemo ssh snd "iperf3 -c 10.0.0.2 -u -b 0 -l 1400 -t 10"
    cloonix cli nemo ssh snd "ethtool -K eth0 tx off"
    cloonix cli nemo ssh snd "iperf3 -c 10.0.0.2 -P 4 -t 10"

*cloonix cli nemo dump pid* shows the cpu of each process meanwhile. One near 100% is the limit. For the window
of tcp and the delay of a cable: *watching/perf.py*.


The time of the commands, the cost of a net at rest
===================================================

On a computer of two cpus::

    cloonix start                                    0.1 s
    add cnt and its first ssh                        0.1 s
    add tap, nat, a2b, sat, lte or bt                0.1 s
    plug, unplug, cnf sniff=on or off                0.1 s
    add c2c, until its two nets exchange frames      1 s
    del of a container, of any other item            0.1 s
    del all, cloonix stop                            0.3 s, 0.1 s

A kvm boots its own system, some 10 seconds. A net of two containers where nothing happens takes less than half a
percent of one cpu and some 55 MB of memory; a kvm adds its *ram=*.
