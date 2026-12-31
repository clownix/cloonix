===================================
Cloonix among the network emulators
===================================

.. container:: inshort l2

   **Level 2, use.** Cloonix beside GNS3, EVE-NG, containerlab and Mininet: what each is made of, how
   the same thing is done, what cloonix does not have. **Read before:** :doc:`overview`.

============  =====================================================
tool          what it is made of
============  =====================================================
gns3          a python server, a qt gui, a web gui; guests of qemu, docker,
              virtualbox or vmware, cisco images by dynamips and iou;
              links are udp relays
eve-ng        an ubuntu system with a web gui; guests of qemu,
              docker, iol, dynamips; links are bridges
containerlab  one binary that drives docker, podman or kubernetes;
              guests are containers, a kvm is a qemu inside one; links
              are veth pairs
mininet       a python library; guests are network namespaces;
              switches are openvswitch or the linux bridge; made for
              openflow
cloonix       C daemons and a python client; guests are linux
              machines and containers run by its own programs; links
              are bridges of the kernel
============  =====================================================

.. image:: /svg/compared.svg
   :align: center
   :width: 100%


Coming from GNS3 or EVE-NG
==========================

* The canvas is a web page, with the shells, the desktops and the captures inside it.
* A link is drawn from a port to a port, while the net runs. It is a **lan**, the switch: a third machine plugged on it
  joins the two.
* A capture opens in the browser, with the dissectors of wireshark.
* The project is a file, *lab.yml*: *dump lab* writes it, *apply* makes the net from it (:doc:`labfile`).
* There is no cisco, no windows, and no catalogue of appliances.


Coming from containerlab
========================

* Your files work: *cloonix cli nemo apply lab.clab.yml* (:doc:`labfile`). The format of cloonix is shorter, holds
  the files of each machine as directories, and its tests; a net can also be typed line by line.
* An image of docker is taken as *docker:nginx* (:doc:`rootfs`), and becomes a file of */var/lib/cloonix/bulk*, as
  the others. There is no docker daemon and no docker group.
* A node has no management interface: *cloonix cli nemo ssh r1* passes by the server, and works with every interface
  down.
* A link with delay and loss is an item, the **a2b**, tuned while the net runs.


What cloonix has beside
=======================

* **The radios**: wifi on the cards simulated by the kernel, as Mininet-WiFi has; and a satellite system, a cellular
  network, its 5G and a Bluetooth air as items, which none of the four has.
* **No root**, with the toy. The bundle asks for it once, to install. containerlab installs a setuid root program, gns3
  wants the docker group for its containers; eve-ng is a whole system.
* **Nothing of the host**: one file runs on every linux distribution.
* **A course**: 113 demos are in it, one python file each, with the software that operators run, and twelve networks to
  repair.
* **Several machines**: a **c2c** joins two nets on two computers; a **phy**, a **tap** and a **nat** join the net to the
  real world.


What cloonix does not have
==========================

* no guest but linux: no windows, no freebsd, no cisco
* no virtualbox and no vmware guest
* no snapshot of a running machine with its memory: *save* keeps its disk, or the files of a container
* no accounts: one password per net
* no speed of a real cable, but by an a2b (:doc:`speed`)
* no openflow controller on the lans; the Open vSwitch toy runs one inside its containers
