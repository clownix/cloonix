=============================================
Ships and aircraft: who is where, told to all
=============================================

.. container:: inshort l2

   **Level 2, use.** Two ships and a coast station, two aircraft and a ground station. **Read before:**
   :doc:`demos`, :doc:`radio`.

No lan is needed here: the map of the net carries the messages, and the agent of each guest gives them to its programs.


tracking/ais.py
===============

.. image:: /svg/demo_ais.svg
   :align: center
   :width: 100%

A ferry under way, a tug at anchor, and a coast station where *gpsd* reads them. Image *tracking_trixie*:

.. code-block:: none

    act   the ferry                    what the coast reads
    1     10 knots to the north        its speed and its course, every 2 s; the tug every 10 s
    2     20 knots to the east         20 knots, course 90
    3     45 km away                   the tug alone

The map counts its headings from the east, a ship from the north: *heading=90* is course 0::

    cloonix cli nemo demo tracking/ais.py
    cloonix cli nemo cnf ferry map x=3000 y=-4000 speed=18.52 heading=90 ais=227006760
    cloonix cli nemo cnf coast map x=0 y=0 gps=on
    cloonix cli nemo ssh coast "gpsd -n udp://127.0.0.1:10110"
    cloonix cli nemo ssh coast "gpspipe -w -S -x 10"

**History.** The International Maritime Organization made the AIS compulsory in December 2000: every
passenger ship, and every large ship on a voyage between countries, carried it by the end of 2004.
Two channels near 162 MHz are shared by the ships that hear one another. gpsd, the GPS daemon of
linux, has decoded it since 2009.

Today: the coast stations, the ships around and satellites hear it, and web sites gather it.


tracking/adsb.py
================

.. image:: /svg/demo_adsb.svg
   :align: center
   :width: 100%

A tower with *readsb*, an airliner 100 km south at 1500 m, an aircraft on a runway. Image *tracking_trixie*:

.. code-block:: none

    act   the aircraft                      what the tower reads
    1     cnx101, 850 km/h to the north     CNX101, 4925 ft, 459 knots, its place
    2     cnx202 takes off                  a climb of 1600 ft/min
    3     cnx101 descends                   heard down to the horizon, some 300 m, then no more

::

    cloonix cli nemo demo tracking/adsb.py
    cloonix cli nemo cnf tower map x=0 y=0 alt=30 adsb=rx
    cloonix cli nemo cnf cnx101 map x=0 y=-100000 alt=1500 speed=850 heading=90 adsb=3944e8
    cloonix cli nemo ssh tower "readsb --net-only --net-ri-port 30001 --write-json /run/readsb --quiet &"
    cloonix cli nemo cnf cnx202 map speed=280 heading=0 climb=8
    cloonix cli nemo ssh tower "cat /run/readsb/aircraft.json"

**History.** MIT Lincoln Laboratory designed in the 1970s a transponder with an address of its own,
which became Mode S. It also sends, unasked, the place that the aircraft measures itself: ADS-B. The
United States and Europe have required it since 2020. Salvatore Sanfilippo published dump1090 in
2013, a decoder for a television dongle of a few euros; readsb comes from it.

Today: the sites that follow the flights are fed by the receivers of tens of thousands of
volunteers.
