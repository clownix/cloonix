==========================
The command line, one page
==========================

.. container:: inshort l2

   **Level 2, use.** Every verb with an example. The options of each item are in
   :doc:`items`, the answers and the behaviour of the command in :doc:`clients`.
   **Read before:** :doc:`first-demo`.

The lines are examples, each for itself, not a script: *cnt1*, *r1*, *lan1* stand for the names of your net, *nemo* for
its own. A whole network to paste, line after line: :doc:`first-demo`, :doc:`recipes`.

.. image:: /svg/cli_grammar.svg
   :width: 100%

The words always come in this order: the net, the verb, the object, its
interface when it has several, the settings.

* A setting is *key=value*: *ram=2000*, *publish=8080:80*.
* A yes is a *--flag*: *--persistent*, *--macvlan*.
* A verb may be written short, three letters at least, where they fit one verb
  only: *unp* for *unplug*.
* A line that is not finished asks for the rest at a prompt.

The interfaces have fixed names::

    eth0 eth1 ...       the cables of a cnt or a kvm
    wlan0 wlan1 ...     its radios
    A  B                the two sides of an a2b
    gw1 ...  st1 ...    the gateways and the terminals of a sat
    pdn1 ...  ue1 ...   the PDNs and the phones of an lte
    dn1 ...  ue1 ...    the data networks and the phones of an nr
    none                a tap, a nat, a c2c, a phy, an air


A net
=====

::

    cloonix try                   # a first network, from nothing
    cloonix learn                 # networks to repair, one after the other
    cloonix check                 # what this machine lacks, and the repair
    cloonix get                   # the list of the images
    cloonix get trixie            # one image fetched
    cloonix get docker:nginx      # one of Docker Hub, with no docker
    cloonix list                  # every net: up or not, its version
    cloonix report nemo           # a text file to join when you tell of a fault
    cloonix start nemo            # the server of nemo on this machine
    cloonix stop nemo             # every object erased, then the server ended


Build
=====

::

    cloonix cli nemo add cnt cnt1 eth=2 trixie                     # a container, two interfaces
    cloonix cli nemo add cnt sta1 eth=1 wlan=1 trixie              # a container with a radio
    cloonix cli nemo add kvm vm1 ram=2G cpu=2 eth=1 trixie.qcow2   # a virtual machine
    cloonix cli nemo add tap tap1                                  # an interface of the host
    cloonix cli nemo add nat nat1 publish=8080:80                  # the internet, a port back in
    cloonix cli nemo add a2b cable                                 # a cable with delay and loss
    cloonix cli nemo add c2c nemo2fido fido                        # a cable to the net fido, a running one
    cloonix cli nemo add phy enp6s0 --macvlan                      # a real interface of the host
    cloonix cli nemo add sat sat1 gateways=1 terminals=2           # a satellite system
    cloonix cli nemo add lte lte1 enbs=2 pdns=1 ues=2              # a cellular network
    cloonix cli nemo add nr nr1 gnbs=2 dns=1 ues=2                 # a 5G network
    cloonix cli nemo add bt bt1                                    # a Bluetooth air


Cable
=====

A lan and an air are not added: they come with their first cable and go with
their last::

    cloonix cli nemo plug cnt1 eth0 r1 eth0          # a cable between two machines
    cloonix cli nemo plug cnt1 r1                    # the same, the first free interface of each
    cloonix cli nemo plug cnt1 eth0 lan1             # a cable from eth0 to lan1
    cloonix cli nemo plug cnt1 eth0 lan2             # moved: taken off lan1 first
    cloonix cli nemo unplug cnt1 eth0                # off its lan
    cloonix cli nemo plug tap1 lan1                  # an object of one interface
    cloonix cli nemo plug cable A lan1               # side A of an a2b
    cloonix cli nemo plug sat1 st1 lan2              # terminal 1 of a sat
    cloonix cli nemo plug lte1 ue1 lan3              # phone 1 of an lte
    cloonix cli nemo plug nr1 dn1 lan4               # data network 1 of an nr
    cloonix cli nemo plug sta1 wlan0 air1            # a radio onto an air


Configure
=========

*cnf* takes the name, the interface or the direction when there is one, and
settings::

    cloonix cli nemo cnf cnt1 eth0 sniff=on          # this interface can be captured
    cloonix cli nemo cnf cnt1 eth0 link=down         # its cable cut: no carrier
    cloonix cli nemo cnf cnt1 eth0 ip=10.0.1.2/24    # its address, set in the guest
    cloonix cli nemo cnf cnt1 eth0 gw=10.0.1.1       # the default route of the guest
    cloonix cli nemo cnf cnt1 cpu=25 ram=100         # a quarter of a core, 100 MB
    cloonix cli nemo cnf cnt1 note="the gateway"     # a comment under it on the canvas
    cloonix cli nemo cnf cable delay=100 loss=10     # 100 ms and 0.1% lost, each way
    cloonix cli nemo cnf cable B2A loss=500          # 5% lost from B to A
    cloonix cli nemo cnf nat1 publish=2222:22        # host port 2222 to guest port 22
    cloonix cli nemo cnf sta1 map x=40 y=0           # on the map, 40 m east of 0 0
    cloonix cli nemo cnf lte1 ue1 speed=60           # phone 1 driving at 60 km/h
    cloonix cli nemo cnf air1 show                   # the radios of an air and their links

=========================  ===============================  ==============
key                        object                           chapter
=========================  ===============================  ==============
sniff=on|off               any interface, any air           :doc:`items`
link=down|up               an eth of a cnt or a kvm         :doc:`items`
ip= gw=                    an eth or a wlan of a cnt or a   :doc:`clients`
                           kvm
x= y= angle= note=         any item: its place on the       :doc:`items`
                           canvas, a comment under it
cpu= ram=                  a cnt                            :doc:`items`
publish=                   a nat                            :doc:`items`
delay= loss= ...           an a2b, both ways, or one after  :doc:`a2b`
                           A2B or B2A
stp=on|off                 a lan                            :doc:`items`
mac_mangle=                a c2c                            :doc:`items`
map x= y= speed= ...       a cnt or a kvm: its place on     :doc:`radio`
                           the map, for its radios
env= fading=, show         an air                           :doc:`radio`
map lat= lon=              the map itself                   :doc:`radio`
bt=<bt>|off                a kvm on a Bluetooth air         :doc:`bt`
gw<k> st<k> ..., show      a sat                            :doc:`sat`
enb<k> pdn<k> ue<k>, show  an lte                           :doc:`lte`
gnb<k> dn<k> ue<k>, show   an nr                            :doc:`nr`
=========================  ===============================  ==============


Read
====

::

    cloonix cli nemo dump topo              # every object, then the lans
    cloonix cli nemo dump drawing           # the net drawn in the terminal
    cloonix cli nemo dump commands          # the command lines that rebuild the net
    cloonix cli nemo dump last              # those of the net before its last del all or stop
    cloonix cli nemo dump lab kept.yml      # the net as a file, for apply
    cloonix cli nemo dump json              # the whole topology as json
    cloonix cli nemo dump reach             # which guest answers a ping from which
    cloonix cli nemo dump lans              # each lan, its ports, what crossed them
    cloonix cli nemo dump ip nat1 vm1       # the address the nat gave to vm1
    cloonix cli nemo dump map               # the machines on the map
    cloonix cli nemo dump images            # the images of bulk
    cloonix cli nemo dump pid               # the processes of the net, cpu and memory
    cloonix cli nemo dump namespaces        # their namespaces, and how to enter each
    cloonix cli nemo dump config            # its version, its ports, its account


Capture
=======

::

    cloonix cli nemo sniff all icmp                # every cable at once, a line per packet, decoded
    cloonix cli nemo sniff cnt1 eth0               # the bytes of each packet of eth0
    cloonix cli nemo sniff cnt1 eth0 icmp          # only the icmp
    cloonix cli nemo sniff air1 --line             # one line per frame of an air, in hexadecimal
    cloonix cli nemo sniff cnt1 eth0 --pcap | wireshark -k -i -

Each prints until ctrl-c. The filters, and webshark: :doc:`capture`.


Inside the guests
=================

::

    cloonix cli nemo ssh cnt1                      # a shell in cnt1, as root; exit leaves it
    cloonix cli nemo ssh cnt1 "ip -br addr"        # one command in cnt1
    cloonix cli nemo ssh all "ip -br addr"         # the same in every guest
    cloonix cli nemo scp cnt1:/etc/hosts /tmp      # a file out of cnt1
    cloonix cli nemo files cnt1                    # two panes: this machine, cnt1
    cloonix cli nemo open cnt1 80                  # its port 80 on this machine
    cloonix cli nemo wait all                      # until every guest answers
    cloonix cli nemo save vm1 /tmp/vm1.qcow2       # the disk of vm1, kept
    cloonix cli nemo save cnt1 mine                # the files of cnt1, a new image of bulk

The guest needs no address: the path goes through cloonix, not through its
network.


Labs, demos and debug
=====================

::

    cloonix cli nemo apply lab.yml                 # the net made to be the file
    cloonix cli nemo test lab.yml                  # its tests, ok or not ok
    cloonix cli nemo apply ospf_ring --test        # a lab that comes with cloonix
    cloonix cli nemo outage pc 10.0.4.2 cut r1 eth1   # how long the path is down
    cloonix cli nemo why pc1 srv                   # where a ping stops, and why
    cloonix cli nemo why vm1                       # a guest that does not come up, or answer
    cloonix cli nemo trace kvm                     # what the server does, live
    cloonix cli nemo rpc '{"fctident":"tap_add","tid":0,"name":"tap2"}'
    cloonix cli nemo demo                          # the list of the demos
    cloonix cli nemo demo cloonix/cnt.py           # play one; it erases the net first


Erase
=====

::

    cloonix cli nemo del cnt1         # one object, or several: del cnt1 cnt2
    cloonix cli nemo del 'cnt*'       # those whose name begins so
    cloonix cli nemo del all          # every object, the server stays
    cloonix cli nemo dump last | cloonix -     # the net erased by the last del all, back
