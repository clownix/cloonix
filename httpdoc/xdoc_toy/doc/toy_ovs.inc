.. image:: /svg/toy_ovs.svg
   :align: center
   :width: 100%

In software defined networking the switch keeps the forwarding, and a program elsewhere, the controller, writes its flow
tables. The protocol between them, OpenFlow, came out of Stanford in 2008, from Nick McKeown and his group, to try new
protocols on the switches of a campus. Open vSwitch, begun at Nicira in 2009 by Ben Pfaff, Justin Pettit and others, is
the software switch that speaks it. Ryu, the controller framework of NTT, came with a book of examples for Mininet;
os-ken is its fork, kept by OpenStack. The toy plays those examples on containers.

A switch is a container with its own *ovs-vswitchd* and its bridge *br0*, in *fail-mode=secure*: with no flow, nothing
passes. Each interface but *eth0* is a port of *br0*, cabled to one host by a lan.

The first two demos are tutorials of Open vSwitch, the flows written by hand with *ovs-ofctl*. The seven others are
chapters of the Ryu book: a controller, the container *c0*, drives the switches with OpenFlow 1.3. *eth0* of *c0* and of
the switches is on a control lan, 10.0.0.0/24. Each demo ends on its proof, the pings that must pass and those that must
not::

    advanced_features.py  Open vSwitch Advanced Features: a VLAN learning switch
                          built table by table, admission control in table 0,
                          VLAN input in 1, learning in 2, lookup in 3, output in
                          4; p1 a trunk, p2 access VLAN 20, p3 and p4 access
                          VLAN 30; each table tested by ofproto/trace, then by
                          pings, VLAN 20 never reaching VLAN 30
    conntrack.py          OVS Conntrack Tutorial: left and right, a TCP
                          connection whose packets go through ct(), +trk+new
                          committed, +trk+est let through both ways, a
                          connection opened from right dropped; the entries
                          of dpctl/dump-conntrack
    switching_hub.py      Switching Hub: the table-miss flow sends to c0, each
                          Packet-In learns a mac and installs a flow; the flows
                          appear in dump-flows as the pings go
    traffic_monitor.py    Traffic Monitor: c0 asks the port and flow statistics
                          every 10 s; the counters it prints are those of
                          ovs-ofctl dump-ports
    link_aggregation.py   Link Aggregation: h1 with a bond of two interfaces in
                          802.3ad, c0 answering LACP for s1; one cable cut under
                          a ping, the ping goes on
    spanning_tree.py      Spanning Tree: three switches in a loop, one port
                          blocked by c0, no broadcast storm; a link cut, the
                          blocked port goes through LISTEN and LEARN to FORWARD
    firewall.py           Firewall: with no rule s1 lets nothing through; rules
                          added over the REST API of c0 let chosen pings through,
                          a deny rule of higher priority stops one of them
    router.py             Router: three switches made routers by c0, their
                          addresses and routes set over REST; the hosts, each
                          on a subnet of its own, reach each other
    qos.py                QoS: two UDP flows of iperf3 through s1, one put by
                          c0 in a linux-htb queue with a guaranteed rate;
                          the rates measured on the receiver

os-ken no longer has the sample applications of Ryu. The toy carries those of the demos, from Ryu 4.34, ported to
os-ken, in the package *osken_book*. A demo copies it into *c0* and starts what it plays. By hand, in the directory of
the toy::

    cloonix cli nemo scp -r rootfs/cloonix/cloonfs/share/cloonix/demos/ovs_demo/osken_book c0:/root
    cloonix cli nemo ssh c0 "PYTHONPATH=/root nohup osken-manager \
        --ofp-tcp-listen-port 6653 osken_book.simple_switch_13 \
        </dev/null >/var/log/osken.log 2>&1 &"

On the control lan webshark decodes OpenFlow, the Packet-In, the Flow-Mod and the others, with the OVSDB of *qos.py* and
the REST calls to *c0*. On the lan of a host it shows the frames that the flows let through, the LACP of
*link_aggregation.py* and the BPDUs of *spanning_tree.py*.
