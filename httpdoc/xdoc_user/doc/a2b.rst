================================
a2b: a cable with delay and loss
================================

.. container:: inshort l2

   **Level 2, use.** Every setting of an a2b: delay, loss, rate, jitter, the fades of a satellite
   link, a profile played in time. **Read before:** :doc:`items`.

.. image:: /svg/a2b.svg
   :align: center
   :width: 100%

An a2b is put on the way, between two lans, and degrades what crosses it, both ways, or each direction apart after
*A2B* or *B2A*::

    cloonix cli nemo add a2b cable
    cloonix cli nemo plug cable A lanA
    cloonix cli nemo plug cable B lanB
    cloonix cli nemo cnf cable delay=100 loss=100            # both ways
    cloonix cli nemo cnf cable A2B rate=1000 B2A rate=100    # each its own

==========  ==================================================================
key         what it does; 0 removes it
==========  ==================================================================
delay=      ms added to each packet, 60000 at most
loss=       packets dropped, in 1/10000: 100 is 1%
rate=       kB/s, 10000000 at most
jitter=     0 to that many ms more, drawn for each packet, the order kept
reorder=1   with *jitter=*, a packet may pass the one before it
silentms=   closed for that many ms, then open for as long
qsize=      kB held when a *rate=* is full, then dropped; sized by *rate=* unless
            set after it, two frames of 1518 bytes at least
bsize=      kB let through at once after a silence, one frame at least
==========  ==================================================================

The canvas has them as sliders: *Tune a2b* in the menu of the item. Demo:
*cloonix/a2b.py*.

A lab file makes one by itself for a link that says *delay=20* (:doc:`labfile`).


An address changed on the way
=============================

Ipv4 only, the checksums redone::

    cloonix cli nemo cnf cable A2B replace_ipsrc 10.0.1.2 with 10.0.9.2
    cloonix cli nemo cnf cable A2B replace_ipdst 10.0.2.2 with 10.0.9.9
    cloonix cli nemo cnf cable A2B unreplace_ipsrc
    cloonix cli nemo cnf cable A2B unreplace_ipdst

An arp crosses untouched.


A satellite link
================

.. image:: /svg/a2b_sat.svg
   :align: center
   :width: 100%

An a2b plays the delay, the rate and the fades of one satellite link; a **sat** (:doc:`sat`) plays
the whole system. The notions of both: :doc:`satellites`. Side A is the terminal
here::

    cloonix cli nemo cnf cable delay=270
    cloonix cli nemo cnf cable A2B rate=625        # 5 Mbit/s up
    cloonix cli nemo cnf cable B2A rate=6250       # 50 Mbit/s down

.. image:: /svg/a2b_sat_timing.svg
   :align: center
   :width: 100%

==========  ==================================================================
burstms=    the *loss=* comes in bursts of that many ms on average, as a cloud
            or a mast makes it, not packet by packet
framems=    what is due leaves only at the start of a frame, every that many ms
damams=     a packet that finds the direction idle waits that many ms for a
            grant, as a terminal that shares its way up; the next ones do not
==========  ==================================================================

::

    cloonix cli nemo cnf cable B2A loss=200
    cloonix cli nemo cnf cable B2A burstms=500
    cloonix cli nemo cnf cable A2B framems=10
    cloonix cli nemo cnf cable A2B damams=500


A profile
=========

.. image:: /svg/a2b_sat_profile.svg
   :align: center
   :width: 100%

A text file of times and settings, played in a loop: a rain fade, the pass of a
satellite in low orbit::

    # geo_rain.prof: a rain fade, a loop of 20 minutes
    esno=12 symrate=10000
    0      gain=0
    300    gain=0
    480    gain=-9
    540    gain=-15
    600    gain=-9
    780    gain=0
    1200   gain=0

::

    # leo.prof: a pass, then 10 s with no satellite
    0     delay=12  loss=0
    150   delay=4
    300   delay=12  loss=0
    300   loss=10000
    310   loss=10000

::

    cloonix cli nemo cnf cable B2A profile=geo_rain.prof
    cloonix cli nemo cnf cable A2B profile=leo.prof
    cloonix cli nemo cnf cable B2A profile=off

A line starts with a time, in seconds. Between two times a key goes in a straight line
from one value to the other; two lines of one time make a step. The last time is the
length of the loop. A key that the profile does not name keeps its *cnf* value. *#*
starts a comment.

========  ==============  ====================================================
key       bounds          what it is
========  ==============  ====================================================
delay     0 to 60000      ms
rate      0 to 10000000   kB/s; 0 is a link that carries nothing, what arrives
                          waits in the queue
loss      0 to 10000      1/10000
gain      -100 to 100     dB, the attenuation of the signal
esno      -20 to 40       dB, the signal of a clear sky; on a line with no time
symrate   1 to 10000000   kbaud, the symbols of the link; on a line with no time
========  ==============  ====================================================

With *esno* and *symrate*, *gain* sets the rate as DVB-S2 does: the a2b takes the
fastest modcod that *esno* + *gain* allows. At *esno=12*, 16APSK 5/6 and 4125 kB/s; 9 dB
lower, QPSK 3/5 and 1485 kB/s; under -2.35 dB, nothing. The threshold in dB of each
modcod, then its bits per symbol (EN 302 307, table 13)::

    QPSK     1/4  -2.35 0.490   1/3  -1.24 0.656   2/5  -0.30 0.789   1/2   1.00 0.989
             3/5   2.23 1.188   2/3   3.10 1.322   3/4   4.03 1.487   4/5   4.68 1.587
             5/6   5.18 1.655   8/9   6.20 1.766   9/10  6.42 1.789
    8PSK     3/5   5.50 1.780   2/3   6.62 1.981   3/4   7.91 2.228   5/6   9.35 2.479
             8/9  10.69 2.646   9/10 10.98 2.679
    16APSK   2/3   8.97 2.637   3/4  10.21 2.967   4/5  11.03 3.166   5/6  11.61 3.300
             8/9  12.89 3.523   9/10 13.13 3.567
    32APSK   3/4  12.73 3.703   4/5  13.64 3.952   5/6  14.28 4.120   8/9  15.69 4.398
             9/10 16.05 4.453

All the profiles of a net play on one clock: the two directions of a cable, or several
cables, stay in step. The file is read by the client, 40000 bytes at most, times up to
604800 s, a week. A fault is refused with its line, and the profile in place goes on::

    REFUSED by the cloonix server at 127.0.0.1:45211
      asked : cnf cable A2B profile=bad.prof
      reason: cnf cable refused: A2B profile, line 2: loss=20000, 0 to 10000 in 1/10000

On the canvas, *Profile* in *Tune a2b* loads a file of the machine of the browser.
