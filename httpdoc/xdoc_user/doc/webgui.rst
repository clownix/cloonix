==============
The web canvas
==============

.. container:: inshort l2

   **Level 2, use.** The page of a net in the browser: the drawing, the menus, the
   panels, the Demo panel, webshark. **Read before:** :doc:`first-demo`.

.. container:: callout login

   *https://127.0.0.1:4444*, user *nemo*, password *nemoclown*; *https://<ip>:4444* from
   another machine. The browser warns once about the certificate: *Advanced*, then *Proceed* or
   *Accept the Risk and Continue* (`The certificate`_). Then a box of the browser asks for the user and the password; after its
   *Cancel* the page is empty: load it again. Another net has another port and another password:
   :doc:`configure`.


The drawing
===========

.. image:: /svg/canvas.svg
   :align: center
   :width: 100%

::

    right-click the empty canvas    create an item
    drag from a port                a cable, to where it is let go: the port of another
                                    machine, the machine itself, a lan, a cable
    click a port, then another      the same cable, with no drag
    double-click a machine          a root shell
    double-click a port             its packets, in webshark
    right-click an item, a port     its menu
    drag an item                    it moves, alone
    drag the ground, the wheel      the view moves, is nearer or farther where the mouse is
    the key Delete                  the item under the mouse goes
    Ctrl-Z                          what was deleted or unplugged comes back
    the menu key, the arrows,       the menu with no mouse
    Enter, Escape

**A cable** between two ports makes its lan by itself, small, named after the two machines, *pc1-r1*. Let go on a lan
or on a cable already there, it joins it: that is how a third machine comes. The ports that can take it light up while
it is drawn. A lan made first, *lan* in the menu, is selected by a double-click, then a click on each port plugs it.
Once a cable is there, *Give addresses*, at the foot of the page for some seconds, then in the menu of the empty
canvas, gives one to each port that has none: the two machines ping each other.

An icon says what an item is: a box for a container, a screen for a virtual machine, four arrows for a router, two for a
switch, a wall for a firewall, by the name of the machine, *r1*, *sw1*, *fw*, or by its image. A machine is blue when its
agent answers, red while it boots, a dull red when it is down. A port is full with a cable, hollow without, green once its packets are captured, cyan before. A lan of three ends or
more is a grey disc, an air an amber one, its links dotted. A cut cable is dashed and red, with a cross.

The items place themselves, no cable over another when it can be, also when the net comes from the command line, and the
page opens on the whole net. The machines of a lan of many stand on a circle around it, in the order of their
names. An item dragged moves alone, those under it give way. *Tidy*, in the menu of the empty canvas,
places them all again. *Lock into place*, in the menu of an item, pins one, as a drag does: it stays there for every
browser, until *Delete all*, and *Tidy* goes around it.

**Light or Dark**, in the header, is the ground, kept by the browser: the light one suits a projector.

.. raw:: html

   <div class="shot"><img src="../../img/demo-frrspider.png" alt="sixty routers and thirty-five lans of routing/frrspider.py on the canvas" loading="lazy"><p>routing/frrspider.py: sixty frr containers and thirty-five lans, placed by the demo itself.</p></div>


The menus
=========

**The empty canvas**: *Add trixie*, a container, or *Add trixie.qcow2*, a virtual machine, proposed first when bulk has its
image; *Containers instead* and *Virtual machines instead* go from one to the other, *Other image* gives those of bulk.
*Options...*: the name, the ports, the radios of the next one, and for a virtual machine its cpu and its ram, 4 and 4000 MB
when they are not changed; a host that has less refuses it. Then lan, nat, a2b, tap, phy with the interfaces of the server,
c2c, sat, lte, nr, bt. *sat*, *lte* and *nr* ask for their counts: *1 1 2* is one cell, one PDN, two phones. Then what is for
the whole net:

* *Give addresses*: each port of a machine on a lan that has no address gets one, a network a lan, the router of a lan as
  the gateway of the others; on the lan of a nat the machine asks it, *ip=dhcp*. What has an address keeps it; an lte or an
  nr gives its own. *Give an address*, in the menu of a port, is for that one.
* *Show the addresses*, beside the ports, as the machines have them, under the name of a machine that has one cable.
* *Tidy*, *Fit the view*, *Save the picture*, and *Save the lab*, both below.

**An item.** Each has *Note...*, a comment written under it, *Lock into place*, *Info* and *Delete*; before them what
belongs to its kind:

==============  ==============================================================
item            its menu
==============  ==============================================================
kvm             *Shell*, *Console*, *Desktop*, *Follow a ping to...*, *Save...* (its
                disk), *Reboot*
cnt             *Shell*, *Console*, *Follow a ping to...*, *Caps...*: *cpu=50 ram=200*,
                0 for no cap
nat             *Publish...*: *8080:80 127.0.0.1:53:53/udp*, or *none*
c2c             *Mac mangle...*
lan             *Select*, then a click on a port plugs or unplugs it; *STP on*,
                *STP off*
a2b             *Tune a2b*
sat, lte, nr    *Tune*, *Sniff on*, *Webshark*
bt              *Sniff on*, *Webshark*
air             *Sniff on*, *Webshark*; *Select*, then a click on a wlan
a port          *Sniff on*; once it is green, *Webshark*, *Sniff off*, *Plot the
                rate*; *Give an address*; *Plug...*, or what its cable has
a cable         *Cut the cable*, *Mend the cable*; *Unplug*
==============  ==============================================================

A refusal of the server opens a box with its reason: :doc:`troubleshooting`.


Where does my ping die
======================

.. raw:: html

   <div class="shot"><img src="../../img/ping-lost.png" alt="a ping of pc1 to www drawn along the cables, a cross on the firewall" loading="lazy"><p>pc1 to www: the question crosses the slow line in 20 ms, enters fw, and never leaves it.</p></div>

*Follow a ping to...*, in the menu of a machine, then a click on the other, or its address typed. One ping is sent, seen on
every cable, and drawn: a wide road where the question passed, a line along it where the answer came back, a cross where it
is lost. Beside an item that keeps it more than a millisecond, how long, there and back. Under the sentence that says the
end come the cause when it is known, and what to type: a click types it in the terminal of that machine. *Again* sends
another one, after a repair. *each interface it passed* lists them with their times. Two machines just cabled have
no address: the card says it, *Give addresses* repairs it.

The same in a terminal::

    cloonix cli nemo why pc1 www


Who reaches whom
================

.. raw:: html

   <div class="shot"><img src="../../img/reach.png" alt="the table of who reaches whom, green and red, over a net whose link is cut" loading="lazy"><p>Eight machines, the cable between r1 and r2 cut: the red squares have just lost each other, their edge says so. The ping of one of them, by a click, dies in r1.</p></div>

*Reach*, in the header: every machine pings every other, all at once, and a table says who answers, the one that asks at
the left, the one that is asked above. A green square is an answer, a red one none, an amber one some of its addresses only, a grey one a machine with no
address: *Give addresses*, beside, gives them one. A machine that still boots is left out. The mouse on a square circles the two machines on the canvas; a click
follows that ping (above). *Again*, after a change,
outlines what is not as it was the time before: cut a cable, or stop a router, and see who depends on it. Forty machines
take some seconds; past forty, the first forty by name.

The same in a terminal::

    cloonix cli nemo dump reach


The command line, by the mouse
==============================

Each gesture shows at the foot of the page the line of cloonix that does the same: *cloonix cli nemo plug pc1 eth0 r1
eth0*. *History*, in the header, keeps them all: a click copies one, *Save as a script* makes a file of them, that builds
the net again::

    cloonix - < nemo.sh

**Undo.** A delete, an unplug, *Delete all* keep the net first, as *dump lab* does. *Ctrl-Z*, or *Undo* beside the line,
brings back what was there: the items, their cables, their settings, their places, their addresses, the files a lab gave
them. The machines are new ones: what was typed in them is lost. When the net cannot be read within 8 seconds, the delete is
done all the same, and the line says that there is no undo.


The panels
==========

.. raw:: html

   <div class="shot"><img src="../../img/demo-a2b.png" alt="the a2b panel of cloonix/a2b.py beside a shell of hostA" loading="lazy"><p>cloonix/a2b.py: the panel of the a2b <i>cable</i>, its sliders per direction, beside the shell of hostA, whose ping takes 1540 ms and loses half its packets.</p></div>

A panel moves by its title bar. A right-click on that bar, *Move to new tab*, gives it a browser tab of its own, its
connection alive, when the browser lets this page open one; *Back to canvas* brings it back. A page loaded again has lost its
panels and its *History*; the net has not changed.

::

    Shell         a root shell through the agent, no login
    Console       of a kvm, its serial line: login root, password root, on the images of the
                  site; of a cnt, a shell
    Desktop       the screen of a kvm: user, password user, on the images of the site that
                  have a desktop, trixie_lxde.qcow2 among them
    webshark      a capture, decoded
    The rate      of one interface, live: Plot the rate, in the menu of its green port
    Tune a2b      delay, loss, rate and the others, per direction, applied at once
    Tune sat      a line of settings, the charts of the last 3 minutes, the state every 2 s;
    Tune lte      Events shows what happens, Capture opens its webshark
    Map           the machines on the map, moving; drag one to place it, Fit to see them all,
                  a line of settings: sta x=40 y=0 speed=5

A shell that cannot open says why in red: a guest still booting is tried again, four times.


The header
==========

::

    Demo          the Demo panel
    Reach         the table of who reaches whom
    Map           the map of the net
    Traffic       the rate written on the cable of each green interface, thicker
                  when it grows
    PcapRec       records every green interface at once, one .pcap each, in
                  /usr/share/cloonix/pcap, of a toy in its directory:
                  rootfs/cloonix/cloonfs/share/cloonix/pcap
    Tune          how the drawing places itself
    History       what was done with the mouse, as lines of cloonix; the undo
    Light, Dark   the ground
    Delete all    stops the demo, erases every object, closes the panels; the server stays

The same button, or the key Escape, closes the window that it opened. *Traffic* and *PcapRec* see the green ports; when none
is green, *Every port*, at the foot of the page, makes them so.


The Demo panel
==============

.. image:: /svg/demo_history.svg
   :align: center
   :width: 100%

An empty net offers *Take a first network*, the lab *two_sites*, there in some seconds, and *Labs and demos*, this list.

*Play* lists the labs (:doc:`labfile`), the exercises, then the demos in the order of the course (:doc:`learn`); a click plays one. A sentence is
spoken at the start and at each act; *Sound*, green when it is on, silences it. *Stop and delete* ends the demo and erases
the net. A demo that ends leaves its network running, to be tried. The page closed or loaded again ends the demo that plays.

**The log** shows the cloonix commands of the demo, each ready to paste in a terminal.

**Comments** explains. *About* is the text at the top of the demo: its network, its acts, the packet to
catch. *Steps* is written as the demo runs:

* one section per step: why it is there, what was measured, what it proves; its commands are folded
  under it;
* a **blue** line is a thing to try: a click opens the terminal or the capture it names;
* an **amber** line is something the demo waits for: type Enter in the log;
* the chips above are the steps, green when done, red where it failed; the mouse on one circles its items
  on the canvas.

*Save* downloads the comments as a text file.

**The tests of a lab** are at the top of the Comments, a tick or a cross each, why under a cross. *Check* plays them again.

**Commands** prints the lines that rebuild the net as it is, as *dump commands* does. **Edit lab** opens the net as a
text, *lab.yml*: change it, *Apply*, the net follows. **Save lab**, also in the menu of the empty canvas, downloads it;
dropped on the page, a *lab.yml* or
its directory opens the same way (:doc:`labfile`).

**The picture of the net.** *Save the picture*, in the menu of the empty canvas, makes a drawing of the net for a document: an svg, or a png of twice its size. It is cut to the net, on white,
or on the ground of the canvas with *dark ground*. The names, the colours, the numbers of the interfaces and the notes
are in it; *addresses* writes those of the machines beside their interfaces. The leds and the gauges are left out.


webshark
========

A capture, decoded with the dissectors of Wireshark: a double-click on a port, on an air, on a sat, an lte, an nr or
a bt: :doc:`capture`.


The certificate
===============

The page is https only; *http://127.0.0.1:4444* leads to it. The certificate is self-signed: the browser warns once
per address. To go on::

    chromium, chrome    Advanced, then Proceed to 127.0.0.1 (unsafe)
    firefox             Advanced, then Proceed to 127.0.0.1 (Risky), or, before its version 149,
                        Accept the Risk and Continue

When it offers no way to accept, it holds an older certificate; in firefox: Settings, Privacy,
Certificates, View Certificates, Servers, delete the entry of the address, reload.

To put your own: :doc:`safety`. The net says at its start when the certificate has less than 30 days left.


From a phone or a tablet
========================

The same address, *https://<ip>:4444*, in the browser of the phone. A tap is a click, a port then another a cable, two
taps open, as a double-click does. A finger held is the right button, its menu opens. A finger that moves drags the item
under it, or the view; two fingers zoom.
