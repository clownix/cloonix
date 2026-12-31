.. _first_run:

=================
The first network
=================

.. container:: inshort l1

   **Level 1, discover.** Two containers and a ping, played by a demo, then
   typed; then the same with two virtual machines.
   **Read before:** cloonix installed, :doc:`cloonix-toy` or
   :doc:`installation`.


Start the net
=============

A net has a name; *nemo* is the one of this book. When *cloonix try* gave you
another one, type its name in the place of *nemo*, and open the address that *try*
printed, with its user and its password. With the bundle or a package::

    cloonix start nemo
    cloonix get trixie

With the toy, in its directory, the first line makes the *cloonix* command
known to this terminal; each new terminal wants it::

    export PATH=${PWD}/bin:${PATH}
    cloonix start nemo
    cloonix get trixie

The prompt comes back once the server runs. *nemo runs already* is no fault:
*try* has started it. *trixie* is the image of the containers, a Debian.

.. container:: callout login

   *https://127.0.0.1:4444*, user *nemo*, password *nemoclown*. The browser
   warns once about the certificate: *Advanced*, then *Proceed* or *Accept the
   Risk and Continue* (:doc:`webgui`). The password is public, and the port open
   on every address of the host: on a shared network, change it
   (:doc:`configure`).


Play the demo
=============

On the canvas: the *Demo* button, *Play*, then, below the labs and the
exercises, *cloonix/cnt.py* of the package 0, *The first network*. The network
appears, the panel shows each command and says why it is there. Or in a
terminal::

    cloonix cli nemo demo cloonix/cnt.py

A demo prints each cloonix command it runs, and ends on its result:
*[DONE ok=1 ko=0]* when it worked, the reason and *[DONE ok=0 ko=1]* when it
did not. A net that is not empty is erased first.

.. image:: /svg/ping_journey.svg
   :align: center
   :width: 100%

The network stays. A double-click on a machine opens its shell, as root, with no
password; a double-click on a dot shows its packets. To erase everything and keep
the server::

    cloonix cli nemo del all


Type it
=======

::

    cloonix cli nemo add cnt cnt1 eth=1 trixie
    cloonix cli nemo add cnt cnt2 eth=1 trixie
    cloonix cli nemo plug cnt1 eth0 lan1
    cloonix cli nemo plug cnt2 eth0 lan1
    cloonix cli nemo cnf cnt1 eth0 ip=1.1.1.1/24
    cloonix cli nemo cnf cnt2 eth0 ip=1.1.1.2/24
    cloonix cli nemo ssh cnt1 "ping -c 5 1.1.1.2"

Two containers, a cable from each to *lan1*, an address on each, a ping. *eth=1*
gives a container its *eth0*; without it, it has none. A lan is not added: it
comes with its first cable. A line that worked prints nothing. When the ping has no
answer, this says where it stops, and why::

    cloonix cli nemo why cnt1 cnt2


Two virtual machines
====================

.. image:: /svg/first_net.svg
   :align: center
   :width: 100%

A virtual machine has a kernel of its own. It needs the image *trixie.qcow2*
and three devices of the host (:doc:`system`)::

    cloonix get trixie.qcow2
    cloonix cli nemo demo cloonix/kvm.py

Typed, on a net emptied first. A machine boots before it answers, *wait all* waits
for both::

    cloonix cli nemo del all
    cloonix cli nemo add kvm kvm1 ram=1000 cpu=2 eth=1 trixie.qcow2
    cloonix cli nemo add kvm kvm2 ram=1000 cpu=2 eth=1 trixie.qcow2
    cloonix cli nemo plug kvm1 eth0 lan1
    cloonix cli nemo plug kvm2 eth0 lan1
    cloonix cli nemo wait all
    cloonix cli nemo cnf kvm1 eth0 ip=1.1.1.1/24
    cloonix cli nemo cnf kvm2 eth0 ip=1.1.1.2/24
    cloonix cli nemo ssh kvm1 "ping -c 5 1.1.1.2"


Stop
====

::

    cloonix stop nemo

The net goes on when the terminal or the browser is closed. It ends with this line,
or when the computer is switched off, and its machines with it. To find a network
again the next day, keep it in a file before the end, a new name each time::

    cloonix cli nemo dump lab mine.yml
    cloonix stop nemo

then::

    cloonix start nemo
    cloonix cli nemo apply mine.yml

The other demos, in the order of a course: :doc:`learn`. A message that you do not
understand: :doc:`troubleshooting`.
