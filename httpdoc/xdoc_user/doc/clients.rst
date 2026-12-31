==================
The cloonix client
==================

.. container:: inshort l2

   **Level 2, use.** How the *cloonix* command answers, waits and fails; ssh, the
   copies, the checks of a lab; the command on another machine. Every
   verb with an example is in :doc:`interface`, the captures in :doc:`capture`. **Read before:**
   :doc:`interface`.


The answers
===========

.. image:: /svg/cli_answer.svg
   :align: center
   :width: 100%

A command that changes the net prints nothing when it has worked: the prompt comes back once
what you asked is true. The exit codes, for a script::

    0    it worked
    1    the request reached the server and did not succeed
    2    it never got that far: a wrong line, the config, the connection
    3    the client itself broke; --raw shows the traceback

A failure says what was asked, where, why, and what to try::

    cloonix: cannot reach the cloonix server
      asked : add cnt c1 eth=1 trixie
      where : net mito -- the server at 127.0.0.1:45212
      reason: nothing listens there, mito is not started
      try   : cloonix start mito
      try   : cloonix list      to see which nets answer

*REFUSED* is an answer of the server, with its reason. *NO ANSWER* is a wait that ran out:
the message gives the lines that read the syslog, and *--wait* before the verb allows more
seconds::

    cloonix --wait 240 cli nemo add cnt trix1 eth=1 trixie

*add* comes back when the guest runs: a kvm still boots. *ssh* waits 12 s for it, a script
waits 240 s with *cloonix cli nemo wait vm1*, or *wait all*.


A line cut short
================

.. image:: /svg/cli_short.svg
   :align: center
   :width: 100%

A word of three letters or more that fits one word of its menu is that word::

    cloonix sta nemo                      # start nemo
    cloonix cli nemo dum top              # dump topo
    cloonix cli nemo tra jso              # trace json_cli

The names of nets, guests, lans and images are typed whole. In a terminal, a line short of
a word asks for it, with the choices and an example; in a script, it fails. *cloonix cli nemo help plug*, or *--help* at
the end of a line, gives the forms of a verb and an example of each. A slip that means one thing only is put right, and
the line shown: *cnf pc1 eth0 10.0.0.1/24*, for *ip=10.0.0.1/24*.


Tab completion
==============

For a bash or a zsh, one line in *~/.bashrc*::

    eval "$(cloonix --completion)"

The command of a toy is found by each new terminal with, before it, the whole path of its *bin*,
*export PATH=~/cloonix-toy/bin:${PATH}* when it was extracted in your home.

Tab then offers the verbs, the nets that answer, the guests of the net, the settings that
fit the object, the demos. Where a name is yours to invent it shows the syntax and fills an
example. To see the syntax at the first tab, in *~/.inputrc*::

    set show-all-if-ambiguous on

A line with a wrong verb is answered by the one that was meant, on the net that runs; in a terminal, enter plays it. *ssh pc1*
typed right after *cloonix* gives::

    cloonix cli nemo ssh pc1
    this line? [Y/n]

The client writes nothing on the machine, but the list of what *learn* has seen done, in *~/.local/state/cloonix*.


The machine: try, learn, check, get, list, start, stop
======================================================

**try** goes from the installation to a first network, with nothing before it: the image fetched after a question, the
net started, the lab *two_sites* made, its tests played, the canvas opened in the browser of the desktop. Typed
through an ssh, it prints the address for the browser of your own machine. A net that holds something else is left as
it is. *cloonix try mito* takes another net. A toy with no image downloads none, its first machines are made of its
own files; a toy of one subject plays its first demo, and names the next ones::

    ~$ cloonix try

**learn** goes on from there: twelve networks with a fault inside, the simple ones first. The same line, typed again, plays the
tests: they hold and the next one comes, or a hint does. *learn list* gives them all, *learn 5* or *learn fix_no_answer* takes
one, *learn again* makes it anew, *learn answer* tells it: :doc:`exercises`::

    ~$ cloonix learn

**check** looks at the devices, the namespaces, the modules, the limits, the images, the
room and the ports. *ko* is something a guest needs, *--* something for some uses only; the
repair is under the line. It changes nothing, and exits with 1 when something is *ko*::

    ~$ cloonix check
    ok   user namespaces
    ok   /dev/kvm
    ko   /dev/vhost-net           not readable and writable by joe: the first command for now, ...
    sudo setfacl -m u:joe:rw /dev/vhost-net
    sudo usermod -a -G kvm joe
    ...
    --   module mac80211_hwsim    not loaded: no wlan for the containers, those of the kvm need nothing here
    sudo modprobe mac80211_hwsim radios=0
    ...
    1 to repair, 1 wanted by some uses only

**report** writes in one text file what goes with the telling of a fault, the passwords taken out: :doc:`troubleshooting`::

    cloonix report nemo

**get** fetches the images: :doc:`installation`::

    cloonix get                          # every image of the site, * those bulk has
    cloonix get trixie frr_trixie        # for add cnt
    cloonix get trixie.qcow2             # for add kvm
    cloonix get docker:nginx             # for add cnt, from Docker Hub
    cloonix get ./image.tar              # for add cnt, from docker save or podman save
    cloonix get --again trixie           # anew, though bulk has it

It uses the certificates and the proxy of the machine (*https_proxy*). *add cnt*, *add kvm*, *apply* and the demos fetch by
themselves the image of the site that bulk has not.

**list** asks every net of the configuration, five seconds each at most; *list 0* prints the
configuration only::

    ~$ cloonix list
    +----------------------------------------------------------------+
    | net   ip               cli_port  https  resp_time  status      |
    | -------------------------------------------------------------- |
    | mito  127.0.0.1        45212     4454   -          not started |
    | nemo  127.0.0.1        45211     4444   0.014s     version __LAST__ |
    +----------------------------------------------------------------+
      client     __LAST__

**start** gives the prompt back when the server is ready, with the address of the canvas, its
user, its password. **stop** erases every object and
ends the server, or says that the net is not running; *cloonix cli nemo del all* erases the objects and keeps it. What is asked
during a *del all* waits for its end; during a *stop* it is refused, *the net is stopping*.


Read a net: dump
================

**dump topo** lists the objects, then the lans. *(eth-s)* is an interface that can be
captured, *(eth-v)* one that is not; *ONLY ONE END* flags a lan with one member::

    ~$ cloonix cli nemo dump topo
    net nemo
      cnt  hostA                eth=1
      cnt  hostB                eth=1
      a2b  cable
      lans:
        lanA           hostA eth0 (eth-s), cable A (eth-s)
        lanB           cable B (eth-s), hostB eth0 (eth-s)

**dump drawing** draws it, up to 24 objects and 24 lans::

    net nemo -- 3 objects, 2 lans

          +-------+
          | cable |
          |  a2b  |
          | 0   1 |
          +-+---+-+
            |   |
          +-+   +-+
          |       |
     +----+-+   +-+----+
     | lanA |   | lanB |
     +--+---+   +---+--+
        |           |
        |           |
    +---+---+   +---+---+
    | hostA |   | hostB |
    |  cnt  |   |  cnt  |
    |   0   |   |   0   |
    +-------+   +-------+

**dump commands** writes the lines that rebuild the net as it is, settings and places
included: a session becomes a script (:doc:`recipes`). A c2c is written by the net that made
it, and is a comment in the other. *dump commands --ip* adds the addresses and the default
routes that the guests have. *dump last* gives the lines of the net as it was before its last
*del all* or its last *stop*: ``cloonix cli nemo dump last | cloonix -`` brings back a net erased too
soon, without what was typed in the guests. *dump lab* gives the net as a file, for *apply*
(:doc:`labfile`).

**dump reach** makes every guest ping every address of the others, ipv4 and ipv6. *ok*:
every address answered; *1/2*: one of two; *--*: none; *noip*: the guest has no address. Here
*rt1* joins two lans, and *cnt1* and *cnt2* have no route to the other one::

    reach of nemo: a ping from each guest of a row to every address of each column
            cnt1    cnt2    rt1
    cnt1    .       --      1/2
    cnt2    --      .       1/2
    rt1     ok      ok      .

**dump lans** gives the ports of each lan and what crossed them: section *lan* of
:doc:`items`.

**dump images** lists what *add* can take, and whether *--persistent* is possible.

**dump pid** gives the processes of the net: *cpu%* over the last half second, *avg%* over
their life, in percent of one core. **dump namespaces** groups them by namespace and writes
the *nsenter* that enters each::

    net     4026532791   cnt1
            enter:  sudo nsenter -t 21455 -n ip addr
    pid     4026532793   cnt1
            enter:  sudo nsenter -t 21455 -p -m ps aux


Where does a ping die: why
==========================

**why** *<machine> <machine or address>* sends one ping and listens on every cable: the way of the question, the way of the
answer, and the time at each place. The two offices of the lab *two_sites*, the slow line between them::

    ~$ cloonix cli nemo why pc1 srv
    the question
        0.000 ms  pc1        -> eth0   10.0.1.10 > 10.0.2.10 ttl 64
        0.014 ms  r1    eth0 -> eth1   10.0.1.10 > 10.0.2.10 ttl 63
        0.026 ms  wan      A -> B      10.0.1.10 > 10.0.2.10 ttl 63
       20.668 ms  r2    eth0 -> eth1   10.0.1.10 > 10.0.2.10 ttl 62
       20.681 ms  srv   eth0 ->        10.0.1.10 > 10.0.2.10 ttl 62
    the answer
       20.694 ms  srv        -> eth0   10.0.2.10 > 10.0.1.10 ttl 64
       ...
    ok    pc1 reaches srv, 10.0.2.10, in 41.151 ms by r1 wan r2

When it is lost, the machine where it stops is asked what it knows: its routes, its neighbours, its firewall, the size its
interfaces take. The exercise *fix_no_answer*::

    STOP  the question reached srv, its answer came into r2 by eth1 and never left it
    cause r2: it has no route to 10.0.1.10
    try   cloonix cli nemo ssh r2 ip route add 10.0.1.0/24 via 10.0.12.1

*cause* is certain. *look* is seen where it stops and may explain it, as a rule of a firewall that has no counter. Type the line
of *try*, then ask again: a net with two faults shows them one after the other. The faults of everyday, and what it says of them::

    a lan misspelled          srv: its eth0 is on lna2, and its network, 10.0.2.0/24, on lan2
    two cables exchanged      the two lines that exchange them back
    an address of elsewhere   srv: its address 10.0.20.10/24 is not of the network of its lan, 10.0.2.0/24
    a mask                    r1: its mask is wrong: 10.0.1.1/30 leaves out 10.0.1.10, which is on its lan
    a gateway                 pc1: its gateway is 10.0.1.20, pc2, no router, and the way is by 10.0.1.1
    an address twice          pc2: 10.0.1.1 is the address of pc2 and of r1
    a route                   r1: it sends what is for 10.0.2.10 to 10.0.13.2, and the way is by 10.0.12.2
    a firewall                r2: its firewall drops it, chain forward: icmp type echo-request counter drop

* **a port**: *cloonix cli nemo why pc1 srv 80* opens a connection of tcp, and says who refuses it;
* **big packets**: a ping that passes is sent again with 1500 bytes: a filtered *icmp* that hangs the large pages is found;
* it changes nothing, and what it reads is in the net alone: past a nat or an interface of the host, it stops there;
* it exits with 0 when the answer comes back, 1 when it does not. *--lines* gives a form for a program, that of the canvas:
  *Follow a ping* in the menu of a machine (:doc:`webgui`).


A guest that does not answer: why, trace probe
==============================================

**why** with one name tells what the server knows of a guest: its process, its agent, the step where its
start stands, the end of its console, its last warnings, those of its agent among them::

    ~$ cloonix cli nemo why vm1
    kvm vm1: pid 5120, running
    its agent: does not answer its pings
    its startup dialog: ping=1 sync=0(0) open=0(0) write=0 close=0 exec=0(0), unchanged for 75 s
    no answer to the guest-ping: From the guest console: ls /dev/virtio-ports/, then ps auxww | grep qemu-ga
    its console ends: "Debian GNU/Linux 13 vm1 ttyS0 / vm1 login:"
    its stderr ends: nothing
    its last warnings, newest first:
      15s ago: WARNING agent startup for vm1 has not moved for 60s, stuck at: ...

**trace probe** crosses the path into the guest, layer after layer::

    ~$ cloonix cli nemo trace probe cnt1
    probe 'cnt1' through the cloonix at 127.0.0.1:45211
      socket of doorways   ok             something is listening
      hmac on the frame    ok             the cloonix_passwd of this net matches
      leg to 'cnt1'        ok             the server knows the guest and routed it
      agent + virtio       ok             the leg stayed up for 5.0s
      far end              silent         which is what cloonix-cxp-srv does

The account that started the net goes by a socket, on its machine; for any other the first line is
*tcp to proxymous*. It exits with 0 when the path is whole, 1 when a layer is wrong, 2 when the server
was not reached.


What the server does, live: trace
=================================

*dump* reads what is there; *trace* prints what happens from now on, until ctrl-c. Start it,
then make the thing happen::

    cloonix cli nemo trace kvm         # the command line of each kvm
    cloonix cli nemo trace json_cli    # every json message received and sent
    cloonix cli nemo trace box         # the command that makes each container
    cloonix cli nemo trace nspace      # the namespaces a container is given
    cloonix cli nemo trace c2c         # the steps of each c2c
    cloonix cli nemo trace snf         # the steps of each capture
    cloonix cli nemo trace lan         # every plug and unplug

::

    21:57:10.250 lan lan1: plug of cnt1 0 asked
    21:57:10.262 lan lan1: plug of cnt1 0 made after 12 ms

**rpc** sends one json message as you wrote it; *trace json_cli* shows the form of each::

    cloonix cli nemo rpc '{"fctident":"tap_add","tid":0,"name":"tap1"}'


ssh and scp
===========

::

    cloonix cli nemo ssh kvm1                             # a root shell, no password
    cloonix cli nemo ssh kvm1 "ip addr"                   # one command, its exit code returned
    cloonix cli nemo ssh r1 vtysh -c "show bgp summary"   # several words keep their quotes
    cloonix cli nemo ssh all "ip -br addr"                # in every guest, its name before each line
    cloonix cli nemo scp kvm1:/root/file $HOME
    cloonix cli nemo scp -r dir kvm1:/root
    cloonix cli nemo scp notes.txt kvm1:                  # in the home of the guest
    cloonix cli nemo scp ./12:30.log kvm1:/root           # a name with a colon

*exit* or ctrl-d leaves a shell; the guest goes on. They use no interface of the guest: they work with every cable
unplugged. A blue circle on the canvas means that they work. *scp -r* says what it cannot read, copies the rest and
ends with 1. A kvm needs *qemu-guest-agent* in its image; without it, use the *Console* of its menu. A command of *ssh
all* has 20 s in each guest. The refusals: :doc:`troubleshooting`.


The address of a guest: ip=, gw=
================================

::

    cloonix cli nemo cnf cnt1 eth0 ip=10.0.1.2/24 gw=10.0.1.1
    cloonix cli nemo cnf cnt1 eth0 ip=fd00:1::2/64
    cloonix cli nemo cnf cnt2 eth0 ip=dhcp

*eth0* may be written *0*. The first line does in the guest what *ip link*, *ip addr* and *ip route* do. The address takes
the place of the one of the same family. *off* takes it away.

*ip=dhcp* asks a nat of its lan, or any dhcp server there, with no client in the image: the address, the gateway and the
name servers are set, and the line that sets the same by hand is shown. It asks once: an address given for an hour is not renewed.


A port of a guest: open
=======================

::

    ~$ cloonix cli nemo open web 80
    http://127.0.0.1:8080 is port 80 of web, ctrl-c ends it

The browser of your machine reads the server of *web*, by the path of *ssh*: no nat, no address.
*8888:80* chooses the port here. 20 connections at once; the guest needs *bash*.


Is the lab right: test
======================

A file of checks, one per line: a guest, a command, what is wanted::

    # the lab of monday
    pc    ping -c 1 -W 1 10.0.2.2            within 60
    r1    vtysh -c "show ip ospf neighbor"   says Full  within 30
    fw    nft list ruleset                   never "policy accept"
    pc    ping -c 1 -W 1 10.0.9.9            fails
    cloonix cli nemo cnf r1 eth1 link=down

*within* tries again for that many seconds, *says* and *never* are regular expressions, *fails*
wants an exit code that is not 0. Every line is played, *ok 1* or *not ok 1* and why; the exit
code is 1 when one line fails::

    cloonix cli nemo test lab.txt

The same lines can be the *tests:* of a net kept as a file (:doc:`labfile`).


How long a path is down: outage
===============================

::

    ~$ cloonix cli nemo outage pc 10.0.4.2 cut r1 eth1
    pc reaches 10.0.4.2
    the cable of r1 eth1 cut
      no answer for 1.07 s
    the cable mended
      no ping lost

A ping leaves *pc* every 20 ms; the cable is mended in every case. A path that does not come back
is given up after 120 s, or *--wait*. With no cable named, *outage* watches until ctrl-c.


Two panes: files
================

::

    cloonix cli nemo files cnt1           # this machine left, a guest right
    cloonix cli nemo files cnt1 cnt2      # a guest on each side

A copy goes from the active pane to the other, a directory with all it holds. *Tab* changes the pane, *Enter*
opens a directory, *Backspace* goes up; *F5* or *c* copies, *F7* or *m* makes a directory, *F8* or *d* deletes after a
yes, *F10* or *q* leaves. *F1* or *?* gives all the keys.


Playing a demo
==============

::

    cloonix cli nemo demo                              # every demo, as area/name.py
    cloonix cli nemo demo routing                      # the demos of one area
    cloonix cli nemo demo bgp                          # the demos that speak of bgp
    cloonix cli nemo demo routing/frrmix.py            # play it; frrmix is enough
    /usr/share/cloonix/demos/cloonix/c2c.py nemo fido mito   # three nets: run the file itself


Another machine
===============

.. image:: /svg/client_anywhere.svg
   :align: center
   :width: 100%

The client is python with its standard library, for linux and macos. Copy *cloonix* and the
*cloonix_\*.py* files beside it, and name the server on the line, address, port, password, with no
net after *cli*::

    cloonix -s 192.168.1.9:45211:nemoclown cli dump topo
    cloonix -s 192.168.1.9:45211:nemoclown cli ssh cnt1

With the address of the server in *cloonix_ip* of the *cloonix_config.py* copied, the name of the net is
enough: *cloonix cli nemo ssh cnt1*. What the firewall of the server lets in: :doc:`configure`.

*start* works on the machine of the server only.


The options
===========

They come before the verb::

    --wait <s>                       seconds to wait for an answer
    -s, --server host:port:passwd    a server not in the config; then no net on the line
    --cfg <file>                     another cloonix_config.py
    --raw                            the python traceback instead of the report
    --completion                     print the line for the tab key
    --version                        cloonix __LAST__
    -h, --help                       the list of the verbs
