=======================================
The radio: from the antenna to the rate
=======================================

.. container:: inshort l1

   **Level 1, discover.** What happens to a frame between two antennas: the power, the distance, the noise,
   the rate. Then the map of a net, where machines move, and what they tell of their place: GPS, ships,
   aircraft, cars, drones. **Read before:** :doc:`wired`.

A cable carries a frame whole or not at all. With a radio, the farther the receiver, the weaker the frame, and a weak
frame carries fewer bits. The numbers here are those of wifi; satellites and cells live by the same rules.


Power in dBm
============

.. image:: /svg/radio_dbm.svg
   :align: center
   :width: 100%

A radio sends some milliwatts and receives a billionth of that, or less. Such numbers are written in **decibels**: 10 dB more is ten times, 3 dB more
is twice. A power in **dBm** is compared to one milliwatt::

    46 dBm    40 W           a cell of a phone network
    30 dBm    1 W            a small cell, for a street
    20 dBm    100 mW         a wifi card, an access point
     0 dBm    1 mW
   -30 dBm    1 µW           a strong signal, next to the access point
   -70 dBm    0.1 nW         a good signal, across a flat
   -94 dBm                   the noise of a wifi receiver: nothing below

A loss is subtracted: 20 dBm sent, 75 dB lost, -55 dBm received.


The loss of the distance
========================

.. image:: /svg/radio_fall.svg
   :align: center
   :width: 100%

In free space the loss grows by 6 dB each time the distance doubles, as Harald Friis wrote in 1946. Walls make it grow faster. The **exponent** *n* says how fast::

    loss (dB) = free space at 1 m  +  10 × n × log10(distance in m)

    free space at 1 m     40 dB at 2.4 GHz, 47 dB at 5.2 GHz
    n = 2.0  free         a field, two drones in the sky
    n = 2.7  open         a street, a car park
    n = 3.5  indoor       a house, an office, through the walls

    20 dBm sent at 2.4 GHz, received:
                     1 m       10 m      100 m     1000 m
    free           -20 dBm   -40 dBm   -60 dBm   -80 dBm
    open           -20 dBm   -47 dBm   -74 dBm   -101 dBm
    indoor         -20 dBm   -55 dBm   -90 dBm   out of reach


The noise and the rate
======================

.. image:: /svg/radio_rates.svg
   :align: center
   :width: 100%

A receiver always hears a **noise**, -94 dBm for a wifi channel. The signal over the noise is the **snr**: a signal of -80 dBm has an snr of 14 dB.

A radio changes its wave, symbol after symbol. Two shapes of symbol carry one bit, four carry two, sixty-four carry six; but the more shapes, the closer they stand, and the more snr it takes to tell them apart. Some of
the bits repair the others, the **coding**. A modulation and a coding make an **MCS**::

    mcs    modulation, coding    Mb/s    the snr where half the frames go
    0      BPSK 1/2               6.5      4 dB
    1      QPSK 1/2              13        7 dB
    2      QPSK 3/4              19.5      9 dB
    3      16QAM 1/2             26       12 dB
    4      16QAM 3/4             39       16 dB
    5      64QAM 2/3             52       20 dB
    6      64QAM 3/4             58.5     21 dB
    7      64QAM 5/6             65       23 dB

These are 802.11n, 20 MHz, one antenna. 2 dB above, almost every frame goes; 2 dB below, almost none.


Retries, and the choice of the rate
===================================

A receiver answers each frame it could read with an *ACK*. With no ACK the sender sends it again, then slower. In linux **minstrel** chooses the rate: it counts what gets through at each rate, keeps the one that carries the most, tries the
others now and then. When a station walks away the rate falls; when it comes back it climbs.

In the guest, *iw dev wlan0 link* gives the signal, and *iw dev wlan0 station dump* the *expected throughput*, the figure that follows the signal: *tx bitrate* is the rate of the last frame, and may be one that minstrel tries. With WPA3 or *ieee80211w=2* the rate stays that of the first frames: a limit of the simulated card.

Indoors the wave comes by many ways at once, which add or cancel: the signal changes by some dB from one frame to the next. This is **fading**.


The map of a net
================

.. image:: /svg/radio_map.svg
   :align: center
   :width: 100%

A machine **off the map**, as each is when created, hears all its air and is heard by all of it. **Placed on the map**, it is heard by its distance. x is toward the east, y toward the north, in metres. The first line is for the wifi of containers, once
per boot of the host (:doc:`system`)::

    sudo modprobe mac80211_hwsim radios=0
    cloonix cli nemo add cnt ap eth=0 wlan=1 trixie
    cloonix cli nemo add cnt sta eth=0 wlan=1 trixie
    cloonix cli nemo cnf ap map x=0 y=0
    cloonix cli nemo cnf sta map x=40 y=0
    cloonix cli nemo cnf cntwifi show

::

    air cntwifi env=indoor fading=0 noise=-94 dBm
    ap wlan0 x=0.0 y=0.0 power=20 2412 MHz
    sta wlan0 x=40.0 y=0.0 power=20 2412 MHz
    ap wlan0 to sta wlan0: 40 m, -76 dBm, snr 18 dB, mcs 4, 39 Mb/s
    sta wlan0 to ap wlan0: 40 m, -76 dBm, snr 18 dB, mcs 4, 39 Mb/s

The settings of a machine, after *cnf <name> map*:

.. code-block:: none

    x= y=              metres, the east and the north
    speed= heading=    0 to 1000 km/h; degrees, 0 toward x, 90 toward y
    path=<file>|off    a walk: lines of <seconds> <x> <y>, loop on the last to start again;
                       or the .gpx of a phone, its track followed at its own pace, the map
                       moved to its start when it is empty
    alt=               0 to 15000 m above the ground
    climb=             -100 to 100 m/s, from the alt= of that moment
    power=             the power of its radios, 0 to 30 dBm, 20 by default
    gps=on|off         its place told to its programs
    follow=on|off      its place taken from its programs
    ais=<mmsi>|off     a ship
    adsb=<icao>|rx|off an aircraft, a receiver of aircraft
    off                off the map

::

    cloonix cli nemo cnf sta map speed=5 heading=0
    cloonix cli nemo cnf sta map path=walk.txt
    cloonix cli nemo cnf sta map power=15
    cloonix cli nemo cnf sta map off

::

    # walk.txt: 100 m and back in 40 s
    0  0 0
    20 100 0
    40 0 0
    loop

The settings of an air: *env=* is *indoor*, the default, *open* or *free*; *fading=* the dB of a random fading, 0 to 20. The map itself has the degrees of its center, by default those of Greenwich::

    cloonix cli nemo cnf cntwifi env=open
    cloonix cli nemo cnf cntwifi fading=4
    cloonix cli nemo cnf map lat=48.8584 lon=2.2945
    cloonix cli nemo dump map

*Map*, in the header of the canvas, draws it; drag a machine to place it. A phone of an lte or of an nr goes with a machine by *cnf lte1 ue1 at=sta* (:doc:`lte`). Demo: *wifi/cnt_walk.py*.

**What is computed.** For each frame: the distance, the height counted, the power, the loss of the air, the snr, and the chance of the frame at its MCS; the retries of the sender are played, and each receiver decides for itself. Not computed: the shape of a
building, two frames sent at once and lost, the time a frame takes on the air. A frame of an MCS is given to the receiver at a rate of 802.11g, 54 Mb/s at most: *rx bitrate* reads that one.


A GPS in the machine
====================

A GPS tells programs where it is in **NMEA 0183**, lines of text made for ships in 1983. **GGA** has the time, the latitude, the longitude, the height; **RMC** the speed in knots and the course too::

    $GPGGA,101530.00,5128.94380,N,00000.86637,E,1,08,0.9,0.0,M,0.0,M,,*5F
    $GPRMC,101530.00,A,5128.94380,N,00000.86637,E,19.4,0.0,281126,,,A*6E

*5128.94380,N* is 51 degrees and 28.94380 minutes north. A knot is 1.852 km/h.

*gps=on* sends both every second to the udp port 10110 of 127.0.0.1 in the guest. *gpsd* reads it with *udp://127.0.0.1:10110* as its source, then *cgps*, *gpspipe -w*, a map program::

    cloonix cli nemo cnf sta map x=1000 y=500 speed=36 heading=90 gps=on
    cloonix cli nemo ssh sta "tcpdump -i lo -A -n udp port 10110"


Ships: AIS
==========

Every large ship carries an **AIS**: on VHF, every few seconds, it tells its number, the **MMSI** of 9 digits, its place, its speed and its course, heard some 40 km around. A receiver gives it to programs in an NMEA line::

    !AIVDM,1,1,,A,13HOI:0P1TP04>hMMmO0000J0000,0*3F

*ais=<mmsi>* makes a machine a ship: its place every 2 s when it moves, every 10 s when it does not, its name every 6 min. Every machine with *gps=on* within 40 km gets the lines, on the same port as its GPS::

    cloonix cli nemo add cnt ferry eth=0 trixie
    cloonix cli nemo add cnt tug eth=0 trixie
    cloonix cli nemo cnf ferry map x=1000 y=2000 speed=18.52 heading=90 ais=227006760
    cloonix cli nemo cnf tug map x=0 y=0 gps=on
    cloonix cli nemo ssh tug "tcpdump -i lo -A -n udp port 10110"

*gpsd* decodes them, OpenCPN draws the ship. Demo: *tracking/ais.py*.


Aircraft: ADS-B
===============

An aircraft tells its place, its altitude and its speed twice a second on 1090 MHz, unasked: this is **ADS-B**. A receiver of a few euros hears it 200 km around, and the sites that follow the flights live by such receivers. Each message has 112 bits: the **ICAO address** of
the aircraft, 6 hexadecimal digits, then the callsign, or the place, or the speed. Two messages, one even and one odd, make a place. Programs get them raw::

    *8D4840D6202CC371C32CE0576098;

*adsb=<icao>* makes a machine an aircraft, its callsign the first 8 letters of its name. *adsb=rx* makes a receiver: the lines come to the tcp port 30001 of 127.0.0.1 in the guest. An aircraft is heard down to the horizon of the two, by their heights: at 3000 m,
239 km away; at 100 m, 54 km::

    cloonix cli nemo add cnt plane1 eth=0 trixie
    cloonix cli nemo add cnt ground eth=0 tracking_trixie
    cloonix cli nemo cnf plane1 map x=20000 y=10000 alt=3000 speed=400 heading=180 adsb=4840d6
    cloonix cli nemo cnf ground map x=0 y=0 adsb=rx
    cloonix cli nemo cnf plane1 map speed=850 climb=10
    cloonix cli nemo ssh ground "readsb --net-only --net-ri-port 30001 --interactive"

Demo: *tracking/adsb.py*.


Cars: 802.11p, CAM and DENM
===========================

The cars of Europe talk on a wifi of their own, **802.11p**, at 5.9 GHz, with no access point (*OCB*, in :doc:`wifi`). The **CAM** of a car, once to ten times a second, tells its place, its speed, its heading. The **DENM** is a warning, a stopped car for instance: it is sent to
an area, and each car there sends it on once, so it goes as far as the chain of cars.

*socktap*, in the image *v2x_trixie*, sends and reads both; its place comes from *gpsd*, so from the map::

    cloonix cli nemo add cnt car1 eth=0 wlan=1 v2x_trixie
    cloonix cli nemo cnf cntwifi env=open
    cloonix cli nemo cnf car1 map x=50 y=0 power=23 gps=on
    cloonix cli nemo ssh car1 "gpsd -n udp://127.0.0.1:10110"
    cloonix cli nemo ssh car1 "ip link set dev wlan0 down && iw dev wlan0 set type ocb"
    cloonix cli nemo ssh car1 "ip link set dev wlan0 up && iw dev wlan0 ocb join 5890 NOHT"
    cloonix cli nemo ssh car1 "socktap -i wlan0 -p gpsd --station-id 1 --print-rx-cam"
    cloonix cli nemo ssh car1 "socktap -i wlan0 -p gpsd --station-id 1 -a ca den --denm-cause 94"

94 is a stopped vehicle; *--denm-radius* gives the circle of the warning, 1000 m by default. On an open road at 23 dBm almost every CAM is heard under 210 m, half at 260 m, almost none beyond 310 m. The channel is 20 MHz wide, not the 10 MHz of 802.11p: the simulated card has none, so the noise is 3 dB higher and the rates shown twice the real ones. Demos:
*wifi/cnt_v2x.py*, *cnt_denm.py*.


Drones: MAVLink
===============

A drone flies by its **flight controller**, which reads its sensors and drives its motors hundreds of times a second. **ArduPilot** is the code of many of them. It also runs on a computer, its sensors and its motors simulated, **SITL**: *arducopter*, in the image *drone_trixie*.

A **ground station** watches and commands it in **MAVLink**: a heartbeat every second each way, the place, the mode, the orders: arm, take off, go there. A copter that no longer hears its ground station for 5 s flies home and lands: **RTL**, return to launch.

*follow=on* is the map the other way. The program in the guest says where it is: it sends its GGA and RMC to the udp port 10111 of 127.0.0.1, and the machine is placed there, height included. A place given by hand ends it::

    cloonix cli nemo add cnt drone eth=0 wlan=1 drone_trixie
    cloonix cli nemo cnf drone map x=0 y=0 power=10 follow=on
    cloonix cli nemo ssh drone "printf 'SERIAL2_PROTOCOL 20\nFS_GCS_ENABLE 1\n' > /root/drone.parm"
    cloonix cli nemo ssh drone "arducopter --model + --home 51.4779,0,0,0 \
        --defaults /usr/share/ardupilot/copter.parm,/root/drone.parm \
        --serial0 udpclient:192.168.4.2:14550 --serial2 udpclient:127.0.0.1:10111"

*SERIAL2_PROTOCOL 20* makes the copter write NMEA on that port; *FS_GCS_ENABLE 1* is the return home. *--home* is the place of the drone on the map, in the degrees of *dump map*. A name of parameter that the copter does not know is skipped without a word. Its checks before
flight take some 40 s. Demo: *wifi/cnt_drone.py*.
