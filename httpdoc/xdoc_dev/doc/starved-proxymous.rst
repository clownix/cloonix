===================
A starved proxymous
===================

.. container:: inshort l3

   **The work on it.** A process that is ready and gets no cpu: how it was found, what the code keeps
   of it, how to read the lines that say it. **Read before:** :doc:`flows` and :doc:`bin-core`.

In September 2026 the toy passed its tests on trixie and failed on rocky, always in the same storm. This chapter keeps the
way from the symptom to the cause, because the same lines will be read again.


The symptom
===========

A copy refused, and in the syslog a net that had destroyed itself a moment before::

    scp up in the storm: cloonix refused the leg to 'bfB': KO_name_not_found

    cloonix-nat:     nat bfnat: proxymous said nothing for 3000 ms, stopping
    cloonix-main-server: ERROR IMPOSSIBLE CTRL CONNECTION TO PROXYMOUS

A toy is two halves: the servers in a container, **cloonix-proxymous** outside it, on the machine, since it holds the
two tcp ports, the sockets of the nats and the udp relay of the c2c. Each half watches the other by a heartbeat, and
the inside one no longer heard the outside one.


From the symptom to the cause
=============================

Seven runs of forty minutes, each with several instruments more. What each ruled out:

.. code-block:: none

    seen                                                ruled out
    proxymous did not run for 10 s, later for 31 s,     the servers: they went on logging
    with 7 ms of cpu and no major fault                 a busy loop, the memory
    the machine: user 27% system 55% softirq 16%        the disk (iowait 0%), the outer host (steal 0%)
    KERR sent on a socket that never blocks: no line    the log daemon
    lost
    the bundle on the same rocky, same storm: passed    rocky alone
    the toy without a cgroup of its own: passed         all the rest

.. image:: /svg/cgroup_toy.svg
   :align: center
   :width: 100%

On the left, the toy as it was. Its container had a cgroup, and proxymous stayed in that of the shell. The scheduler shares the
cpus between the cgroups first, then between the processes of each: with the kernel 6.12 of rocky, a busy cgroup beside a
nearly idle one left the process of the idle one with no cpu for tens of seconds. proxymous needs a few milliseconds a
second, and did not get them. On the right, the toy as it is: no cgroup of its own, one for both halves, as for the bundle.

Between processes alone, the guests count as many as the daemons. Sixty routers starting in a toy on four cpus made the
timers of the daemons 2.5 s late. Hence the *nice* 10 of every process of a container (*CNT_NICE* of *suid_power*): a daemon
woken among them runs first.


What the code keeps of it
=========================

* **A toy has no cgroup.** *cloonix-box* makes none, and *cloonixsbininit* starts a container without systemd there, the
  reason in */run/cloonix_no_systemd* (:doc:`todo-maybe`).
* **A time is read on the clock.** A beat lasted 5 ms under load instead of 10, so every limit counted in beats was half
  of what it said. A silence is measured on *CLOCK_MONOTONIC*, the stalls of the one who listens taken off
  (*stall_detect.h*).
* **One judge for one silence.** Two watchdogs looked at proxymous, the older one too short: *proxybox.c* alone does now, 30 s.
* **A slow client is not a dead one.** A session that closes with bytes still queued is cut after 30 s in which nothing left
  the queue, not after 30 s.
* **A stop says who asked it**, a client or the server itself.


The lines to read
=================

A stall says what the thread of the loop did and what the machine did::

    WARNING this loop did not beat for 5615 ms (cpu 16 ms, 222 voluntary and
    27 forced switches, 0 major faults, 0 KB read from disk and 0 KB written;
    the machine over the last 6015 ms: user 27% system 55% softirq 16% irq 0%
    steal 0% iowait 0% idle 0%)

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - what the line shows
     - what it means
   * - cpu close to the gap
     - the loop turned too slowly, the work is in this process
   * - little cpu, forced switches
     - the process was ready and was not given a cpu
   * - little cpu, a few voluntary switches, idle 0%
     - woken late: each wake of the loop waited for a cpu, a wait that is
       no switch
   * - little cpu, one voluntary switch, major faults
     - the process waited in the kernel: a call that blocks, paging
   * - little cpu, KB read from disk
     - the loop read a file or a directory not in the page cache
   * - KB written, iowait
     - the loop wrote and the disk held its writes back
   * - steal
     - the hypervisor did not run this machine
   * - softirq
     - the network stack of the kernel took the cpus
   * - iowait with idle
     - the machine had time, something waited for a disk

The loop says where a late turn lost its time, at most once per ten
seconds and only above 2 s::

    WARNING late loop, 1053 turns in 37743 ms: epoll_wait came back late by
    11007 ms in all, 8046 ms at worst (the cpu was not given); the callbacks
    took 21764 ms in all, one turn 21752 ms at worst with 1 ms of cpu, ...
    ... 3 major faults ..., the timers (timer_<name> 2010 ms)

The worst turn gives its switches, its major faults and its KB read from
disk and written, the same reading as the stall line; its slowest callback
is a channel, with the message it served when it names it, or *the timers*
with the slowest of them by name, the beat of the daemon as *the beat*.

KERR says when lines were lost::

    WARNING 2989 line(s) before this one were dropped: the log daemon did
    not read its socket for 5005 ms

To look at a machine by hand::

    cat /proc/$(pgrep -f cloonix-proxymous-nemo | head -1)/cgroup
    cat /proc/$(pgrep -f "cloonix-main-server.* nemo" | head -1)/cgroup
    grep -H . /proc/pressure/cpu
    grep -E "did not beat|late loop|dropped" /var/log/syslog | tail
