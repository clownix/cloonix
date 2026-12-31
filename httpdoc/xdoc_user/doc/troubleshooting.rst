===========================
When something goes wrong
===========================

.. container:: inshort l1

   **Level 1, discover.** Where cloonix says what went wrong, and the fix of
   each message of a first run. **Read before:** nothing.

Search this page for the message you have. The net is *nemo*.


Where cloonix says it
=====================

**In the terminal.** A refused command prints what was asked and why; the net
goes on as before::

    REFUSED by the cloonix server at 127.0.0.1:45211
      asked : add cnt c1 eth=1 wg_trixie
      reason: wg_trixie is not in /var/lib/cloonix/bulk, ...

After a name that the net has not come the names it has, and the close one; after a word that the command does
not take, those it takes::

      there : pc r1 r2 web, r1 meant?
      takes : cloonix cli nemo add nat <name> [publish=[address:]hostport:guestport[/tcp|/udp]]

**In the syslog** of the host, one line per problem, with the name of the net::

    grep 'KERR: nemo ' /var/log/syslog              # the bundle, the net nemo
    sudo journalctl -b | grep 'KERR: nemo '         # a host with no /var/log/syslog
    cat ~/cloonix_kerr/*.log                        # every toy of the user

The lines to read say *WARNING* or *ERROR*: a refused command, a fault, a flow above
what a path carries, whose frames are dropped and counted about every ten seconds.
*INFO started* and *INFO stopped* are the start and the end of the net; the
*TRACE* lines are the steps that came before a problem. The file of a toy stays when the toy is
erased; at 10 MB it becomes *<net>.log.1*.

**Five commands that look**::

    cloonix check                      # what the machine lacks, and the repair
    cloonix list                       # every net: up or not, its version
    cloonix cli nemo dump topo         # the objects of the net
    cloonix cli nemo dump images       # the images of bulk
    cloonix cli nemo why cnt1          # a guest that does not come up, or answer


Starting and reaching a net
===========================

``cloonix: command not found``
    The command of a toy is in its directory, and each new terminal is to be told. In that directory::

        export PATH=${PWD}/bin:${PATH}

    Or type *./bin/cloonix* there in the place of *cloonix*.

``cannot reach the cloonix server``
    The net is not started, or it stopped::

        cloonix start nemo
        cloonix list

``the server closed the connection ...: a WRONG PASSWORD, or it is stopping``
    The *cloonix_passwd* of your *cloonix.cfg* is not the one the server started
    with. From another machine: copy the one of the server. Changed while the
    net ran: put the old one back, *cloonix stop nemo*, then the new one, and
    *cloonix start nemo*.

``start wants a net name: bake cucu endu fido lolo mito nemo oven``
    Give one of these names: *cloonix start nemo*.

``nemo runs already, version __LAST__, its canvas: ...``
    It is the net of an earlier start, with what it holds. For an empty one:
    *cloonix cli nemo del all*, or *cloonix stop nemo* first. When it is the net of another
    user of this machine, *cloonix try* starts the first one that nobody runs.

``ERROR A cloonix binary is running with nemo``
    Programs of a net that ended badly are still there. The first line lists them, each after its number; the second
    ends one::

        ps ax | grep "/var/lib/cloonix/nemo"
        sudo kill <number>

``ERROR another program has the port 45211``
    Often the same net, started by another user. Start another net, or stop the program, that this line names::

        cloonix start mito
        sudo ss -ltnp 'sport = :45211'

    A toy is of one net: extract it again in another directory, and there *./bin/cloonix try*
    takes a free one. The same for *ERROR: a net nemo runs already on this machine*.

``WARNING no canvas until the port 4444 is free``, of a toy ``WARNING no web gui until the port 4444 is free``, of *try* ``It waits for its port: another program has 4444``
    The net runs, its web page waits: another program has its port. Once that program is stopped, the page
    answers within a second. To keep both, put another port in *cloonix_web* (:doc:`configure`), then
    *cloonix stop nemo* and *cloonix start nemo*.

``ERROR /dev/shm/cloonix_nemo exists and is not yours``
    Another user ran *nemo* on this machine. *cloonix try* takes another net; or, once nobody
    runs *nemo*::

        sudo rm -rf /dev/shm/cloonix_nemo

``..., does this host let a user have a user namespace ?`` and ``Fail: the container of the toy was not made``
    The kernel refuses the container of the toy. On Ubuntu this line opens it until the next boot; for good: the
    section *Unprivileged user namespaces* of :doc:`system`. Elsewhere, *cloonix check* gives the line::

        sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0

``cloonix is not installed on this machine, so no server can be started here``
    Only the client was copied here. It drives a net that runs elsewhere::

        cloonix -s 192.168.1.9:45211:nemoclown cli dump topo


Opening the canvas
==================

**The browser cannot connect**
    The net is not started: *cloonix start nemo*. The address begins by *https://*, and its port is the
    one of the net, in the column *https* of *cloonix list*.

**The browser says that the connection is not private, or a security risk**
    The certificate is made on your machine: *Advanced*, then *Proceed* or *Accept the Risk and Continue*, once
    (:doc:`webgui`).

**The page asks for a user and a password**
    The user is the name of the net, the password its *cloonix_passwd*. *cloonix try* gives the shipped one to
    the browser by itself::

        https://127.0.0.1:4444      user  nemo      password  nemoclown

    The box that comes back is a wrong user or password. The page left empty after *Cancel*: load it again.
    On the machine of the net, this line, typed while it runs, says both::

        cloonix start nemo

**The browser refuses the certificate and gives no choice**
    It remembers an older one for that address, to delete in its settings: the end of
    :doc:`webgui`.

**A message over the canvas**
    ::

        UNABLE TO CONNECT    the page lost its server
        NET IS DOWN          the net is not running; the page comes back alone
        RELOAD THIS PAGE     the server changed: ctrl-shift-R

**The page opens on the host and not from another machine**
    A firewall of the host closes the port: open 4444, the *cloonix_web* of
    the net, by the lines of the end of :doc:`configure`. *ip -4 addr* gives the addresses of the host.


Fetching an image
=================

``https://clownix.net/downloads: ...`` at the end of a *cloonix get*
    The site is not reached, the reason is after the colon: the network, a name server, or a proxy, that
    this line gives, with yours::

        export https_proxy=http://proxy.example.net:3128

    A machine with no internet: section *Guest images* of :doc:`installation`.

``trixie.qcow2 asks for some ..., /var/lib/cloonix/bulk has ... free``
    Room is missing on that disk. A download cut goes on at the next *cloonix get*, by the same line.

``/var/lib/cloonix/bulk cannot be written, the images go in it``
    *cloonix check* gives the line that opens it. In a toy just extracted, type *./bin/cloonix try* first: it says
    where the images of this toy go.


Adding a guest
==============

``debian is not in /var/lib/cloonix/bulk, trixie meant?``
    The refusal lists the images that are there; *cloonix get*, alone, those of the
    site::

        cloonix get trixie

``the name cnt1 is taken, by a container``
    One name, one item: another name, or *del cnt1* first.

``cnt1 has no eth, it was made without``
    *del* it, *add* it again with *eth=1*.

``the host could not hold the ports tcp:80:80``
    A port of *publish=* is taken, or is under 1024, which the host keeps for
    root. Take another one::

        cloonix cli nemo add nat nat1 publish=8080:80

``/dev/kvm closed to you: sudo setfacl -m u:${USER}:rw /dev/kvm``
    A virtual machine needs three devices: section *Access to the devices* of
    :doc:`system`, until the next boot or for good.

``cpu=4 asked: a kvm has 1 to 2 cpus, those of this host``
    On the canvas, *Options...* in the menu of the empty canvas, *cpu* and *ram, MB*; in a terminal, *cpu=2*.

``this net runs as root and a container needs a user``
    It was started with *sudo*. Stop it so, start it without::

        sudo cloonix stop nemo
        cloonix start nemo

``No hardware virtualisation! kvm needs it!``
    Virtualisation is off in the bios, or this host is itself a virtual machine
    (*Nested guests* of :doc:`system`). Containers work without it.

``CNT ERROR cnt1: overlay_mount_failed``
    The containers of an installed cloonix want linux 5.19 or later: *uname -r* gives yours.

``host module missing: sudo modprobe mac80211_hwsim radios=0``
    The wifi of a container needs it, once per boot. Type the line, then the *add*
    again.

**A container starts, then dies, with no error**
    More than about twenty-four containers run systemd: section *Many containers running systemd* of :doc:`system`.


Inside a guest
==============

``cloonix refused the leg to 'kvm1': KO_ping_to_agent``, or ``KO_bad_connection``
    The guest did not answer for 12 s: it still boots, or its agent stopped. To
    wait for it::

        cloonix cli nemo wait kvm1

    A kvm made with *--no_qemu_ga* has no agent: use *Console* in its menu on
    the canvas.

``cloonix refused the leg to 'kvm1': KO_name_not_found``
    No guest has that name; the line *there* gives them.

**Two guests do not ping each other**
    This line follows one ping on the cables and says where it stops, and why (:doc:`clients`)::

        cloonix cli nemo why cnt1 cnt2

    By hand: both on the same lan? Both up, with addresses of the same prefix? Then look
    at the wire: an ARP request with no reply is a guest that is not on the lan,
    or not up::

        cloonix cli nemo dump topo
        cloonix cli nemo ssh cnt1 "ip addr show dev eth0"
        cloonix cli nemo ssh cnt2 "ip addr show dev eth0"
        cloonix cli nemo sniff all arp or icmp

    :doc:`wired` follows a ping frame by frame.

**A guest reaches nothing outside the net**
    It needs a nat on its lan, an address and a route: the recipe *The internet
    for a guest* of :doc:`recipes`.

**Two kvm on a bt do not hear each other**
    On the map, 300 m apart, they are too far (:doc:`bt`). The order of the lines counts too, else the
    advertising leaves from a random address::

        cloonix cli nemo cnf bt1 show
        cloonix cli nemo ssh k1 "systemctl start bluetooth"
        cloonix cli nemo ssh k1 "btmgmt --index 0 connectable on"
        cloonix cli nemo ssh k1 "btmgmt --index 0 advertising on"
        cloonix cli nemo ssh k2 "timeout 12 btmgmt --index 0 find -l"


Playing a demo
==============

``no answer from a cloonix net called 'nemo'``
    A demo starts no net: *cloonix start nemo*, then the demo again.

``WARNING: the kernel module(s) ..., not loaded on the host``
    The demo gives the *modprobe* lines to type on the host, once per boot.

**A demo says an image is missing**
    A demo fetches its image by itself: the site was not reached, or has it not. The *cloonix get* line that it
    gives says which.

**The page was closed or loaded again while a demo played**
    The demo has ended there, its network stays. *Play* begins it again, from an empty net.

``(demos/packages is missing on the server)`` in the list of *Play*
    The installation of the bundle did not run to its end: *sudo
    ./install_cloonfs* again.


The toy
=======

**The toy shows no image of /var/lib/cloonix/bulk**
    That directory did not exist when *setup.sh* ran, which said it: the images of this toy are in
    *~/cloonix_bulk*. Move them there, or extract the toy again in another directory.

``This toy has one user id only: ...``
    The demos of named, dnsmasq, postfix, mosquitto, nginx, haproxy and asterisk do not run in it, all else does. The
    repair: section *Daemons that drop their privileges* of :doc:`cloonix-toy`.

``mac80211_hwsim not loaded wifi emulation will not work``
    Said by *setup.sh*; only the wifi demos need it: *sudo modprobe mac80211_hwsim
    radios=0*, before the start.


Telling about a problem
=======================

One command writes the file that goes with it::

    cloonix report nemo

*cloonix_report_nemo.txt* is a text of the directory you are in. It holds the version, the machine, what *cloonix check*
says, the lines that make the network again and the last 400 messages of the net. The passwords, the values of
*startup_env=*, the name of the machine and that of your directory are taken out; the names and the addresses of the
network stay: read it before it leaves.

Then a new issue at `github.com/clownix/cloonix/issues <https://github.com/clownix/cloonix/issues>`_, the file joined to it,
with three lines: what you typed, what you expected, what came. For packets that are wrong, a capture says more than words::

    cloonix cli nemo sniff cnt1 eth0 --pcap > cnt1.pcap
