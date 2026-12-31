==============
Writing a demo
==============

.. container:: inshort l3

   **The work on it.** The rules every demo follows, from the tree to the
   voice, and the two checkers. **Read before:** the chapter *The demos of
   cloonix* of the user book.

The rules every file of *demos/* follows. *debug/check_demos.py* enforces
the ones a source shows; *debug/demo_test.py* runs the demos.

.. image:: /svg/demo_anatomy.svg
   :align: center
   :width: 100%


The tree and the packages
=========================

*demos/<area>/<demo>.py*, one level, python only. A new demo goes into an existing area::

    cloonix       the objects cloonix provides
    switching     how a frame finds a port
    routing       how a packet finds a way
    address       who gets an address, what a name resolves to
    security      tunnels, filters, and who is let in
    services      the machines in the middle
    availability  staying up when one of them stops
    watching      reading what happened
    wifi          the air, before the ip stack
    satellite     the sky between two dishes
    cellular      the cell of an operator
    5g            its cell of 5G
    tracking      ships and aircraft telling their place

Three files are not demos: *all.py*, which plays every demo, and two lists. The
first list is *demos/packages*: the packages of the chapter *The course* of the user book, number and title, each
followed by its demos with the line the chapter gives them::

    4 Routing
    routing/frrspider.py         sixty routers, OSPF
    routing/frrspider_bgp.py     the same sixty, BGP

The Demo panel shows that file as it is. A new demo is added to a package in *learn.rst* and to the same place in
*demos/packages*; *check_demos.py* refuses a demo listed in neither or not once, and any difference between the two files.

The second list is *demos/voice*: for each demo, the phrase said when it starts, a title and what it shows, then a phrase for each
main act, said as that act starts. All are written as they are to be spoken::

    routing/bird.py              O S P F with routing daemon based on bird open source.
    routing/bird.py              act 2  BIRD starts O S P F. The routers become ...

*debug/demo_voice.py* makes each phrase a clip, *audio/<area>/<demo>.ogg* and *audio/<area>/<demo>.act<n>.ogg* of jscloonix; given
the voice file of a toy, *toy_targz/<name>_demo/voice*, it makes those of *<name>_demo/audio*. The clips are files of the tree, and
no build makes one: the script is run by hand when a phrase changes, on a machine that has internet, where its first run makes
*~/kokoro* (*KOKORO_DIR*), a python venv with kokoro-onnx and its model.

An act is a step whose title starts with *act <n>* (*acts <n> to <m>* counts as act n). The panel plays its clip when the step comes,
never over the one before, and the demo waits at the next act for the clip to end (*voice_seconds* of *demolib.py*). *check_demos.py*
refuses a demo without its line, an act line whose demo has no step of that act, a phrase without its clip, and a clip whose length
*voice_seconds* misjudges.

The docstring at the top of a demo holds the network as ascii art, the acts,
the image, the packet to catch. Outside *cloonix/*, a *HISTORY* constant
follows *ROOTFS_CHOICES* and is the first thing *main()* tells with
*story()*. The same paragraph closes the section of the demo in the chapter
of its area, *xdoc_user/doc/demos-<area>.rst*: *check_demos.py* refuses
a difference.


The console and the history
===========================

A demo writes two things, to two places::

    the console   show(): the cloonix commands, one after the other. A
                  terminal, or the log of the Demo panel.
    the history   story(): HISTORY, the text of each step, what an act
                  proved. The Comments panel of the canvas only.

The Demo panel sets *CLOONIX_DEMO_STORY=1*; the demo then writes each line
of history with the mark *#story#* in front, the panel sends the marked
lines to the popup and the others to the log. From a terminal the variable
is not set and *story()* writes nothing. A refusal or a failure goes to
stderr and shows in both. *demo_test.py* sets the variable, and
*check_demos.py* refuses a *print()* outside *show()* and *pause()*.

*cli()* and *ssh()* of demolib stop the demo with the words of the client when a command is not done; with *check=False* the demo reads
the answer itself, with *ack=* it bounds the wait. A command of *ssh()* lasting past *SSH_HANG*, 180 s, hangs: the state of the guest goes
to stderr, and it is an error. *check_doc_cli.py* parses every *cli()* whose words are known before the run.

What the popup makes of the history::

    step("...")          a new section, numbered and timed, a chip in the
                         table of contents; "act 2: ..." is shown as an act
    the lines after it   the text of the step, kept as written, ascii art
                         included: why the step, what was measured, what it
                         proves
    a cloonix command    a line that begins with "cloonix " is blue and a
                         click copies it
    "       . text"      a trace, dim
    show() lines         folded under the step that ran them
    stderr, pause()      repeated in the step, red or amber
    the docstring        the About view; a line in capitals is a heading

A result is shown: a ping is five pings, its last lines in the history, then
*hold()* and the pause *step()* takes, four seconds, none with
*CLOONIX_DEMO_FAST=1* and none on a terminal. A demo that leaves something to
try by hand calls a *pause(what)* of its own, as *cloonix/nginx.py* and
*cloonix/nat.py* write it: it waits for Enter from a terminal or from the
Demo panel, and goes on at once from a script.


Start clean, draw itself
========================

After finding its image a demo calls *erase_net()*: *del all*, then the
topology read until it is empty. Then its placing: a *cnf <item> x= y=* line
for every item and a *cnf <item> eth<i> angle=* line for every interface,
written out, sent before the items exist and answered at once, so the
topology appears as the drawing of the docstring. A demo never starts the
net; it checks the net answers and prints *cloonix start <name>* otherwise.


The commands are visible
========================

A demo is read for its cloonix commands: up to 50 lines of them are written out in clear text, never built by a function with parameters
or a table walked by a library. A command is written whole, the net a variable, *{NET}* of an f-string, in a *run()* block::

    run(f"""
    cloonix cli {NET} add cnt r1 eth=2 bird_trixie
    cloonix cli {NET} plug r1 eth0 l1
    cloonix cli {NET} ssh r1 "ip addr add 10.0.1.1/24 dev eth0 && ip link set eth0 up"
    """)

*run()* gives each line in turn to the client; a refused line stops the demo with the words of the server, unless *check=False* for a line
whose failure is the proof. A line beginning with # is a comment; a brace of a command is doubled in the f-string. Three helpers take a
written line too::

    wait_said(line, word, secs)   runs it until its output holds a word
    capture(line, secs)           the output of a sniff for a while
    sniffed(line, do_it)          the frames a sniff --bytes caught while do_it() ran

A toy turns the image of the *add cnt* lines into *self_rootfs*. Past 50 lines, the routers of a generated web (frrmix, frrspider), the form is
a loop over one written line; the frr of a router is *frr_setup(node, daemons, conf)*, its *frr.conf* a text of the demo.

A guest command holding a $ goes in single quotes, *ssh hog 'kill
$(cat /tmp/burn.pid)'*, so the line pasted in a terminal does not expand
it on the host; holding both quotes, in double quotes with \$ and \",
the block then a raw f-string, *rf"""..."""*, its backslashes read as
typed.

A process the demo starts in the background is stopped by its pid, kept
at its start, *ssh noisy1 'python3 /tmp/noise.py ... &
echo $! >/tmp/noise.pid'*, then *ssh noisy1 'kill $(cat /tmp/noise.pid)'*:
the agent runs a guest command by *sh -c*, so a *pkill -f noise.py* kills
its own shell and a *pgrep -f noise.py* always finds one. *check_demos.py*
refuses a *pkill -f* or *pgrep -f* whose pattern neither starts with ^
nor holds a bracket, *[n]oise.py*, which does not match itself.

*check_demos.py* checks the names of the written lines: an item named by *ssh*, *del*, *scp*, *plug*, *unplug*, *cnf* or *sniff* is made by an
*add* line of the demo, a lan by a plug, an air by a machine with a radio, and an *ethN* or *wlanN* is below the *eth=* or *wlan=* of its
machine.

In the output every command prints itself as typed, alone on its line with
nothing in front, so any line of the console pastes into a terminal as it
stands, and a terminal keeps it in its history; *check_demos.py* refuses a
string of a demo, its docstring aside, with a command indented::

    cloonix cli nemo add cnt a10 eth=1 trixie
    cloonix cli nemo ssh a10 "ip link add link eth0 name eth0.10 type vlan id 10"

The commands that are polled do not print; each is named in the docstring
of the function that polls them::

    cloonix cli <net> dump commands
    cloonix cli <net> dump json
    cloonix cli <net> ssh <node> "echo yes"

A guest is asked for its ssh only once *dump json* gives its agent
*ping_ok*, and that ssh has the whole wait of the client: no byte pipe is
asked of an agent still booting, or left to it after the client gave up.

The line printed is the line executed, and the line pasted: *run()* splits it as bash does (*words_of()*), *ssh()* prints its command in double
quotes, a quote, a $ and a backquote escaped. What the demos share is in *demos/lib/demolib.py*.


Images
======

Keys, certificates, zone files, rulesets and configurations are written over
*cloonix cli ssh* while the demo runs; an image holds none, so several demos
share one. Every image except *trixie_systemd* is built without systemd: a
running systemd takes several inotify instances, counted by the kernel per
user id. The images are built by *vm_create/cnt_kvm_demo/doitall.sh*, keyed
by the demo name, its *DEMOMAP*; *check_demos.py* refuses a demo whose
first image of *ROOTFS_CHOICES* is a demo image that its name does not
build::

    ./doitall.sh wg
    ./doitall.sh --all

An image of both forms, a container and a qcow2, is defined once, in *def_<name>.sh*: its packages, its .deb built from source, the files it must
hold. *cnt_<name>.sh* makes the container (*demo_cnt* of *demo_common.sh*), *kvm_<name>.sh* the qcow2 (*demo_kvm* of *kvm_demo_common.sh*): the
same packages and .deb put in *trixie.qcow2*, which boots systemd, so that a unit taking what the demo starts itself is masked (*DEF_MASK*)::

    ./doitall.sh v2x_trixie            both forms
    ./doitall.sh kvm_v2x               v2x_trixie.qcow2
    ./doitall.sh v2x_trixie.tar.gz     the container only

*--allcnt* and *--allkvm* build every one of a form; the name of a demo builds the form it plays.


The two checkers
================

::

    debug/check_demos.py                  static, under a second, no server
    debug/demo_test.py nemo               runs every demo and reports
    debug/demo_test.py nemo --list        what would run, what is skipped
    debug/demo_test.py nemo --only vlan,stp
    debug/demo_test.py nemo --repeat 3

*demo_test.py* gives each demo its time against its last pass in its tree,
kept in *~/.cache/cloonix/demos_<tree>.hist*: a demo half as long again,
and 30 s more, says SLOWER in the table.

A demo that cannot run here, its image absent, a module not loaded, a
privilege missing, stops with *unavailable()* of *demolib*: the message on
the error output and exit *EXIT_UNAVAILABLE* (3). Any other stop is a
failure. all.py stops on either.
**A check that fails** calls *failed(msg)*: FAILED in the step being played, the reason, the last commands given, and the demo goes on, so that one
run gives every claim that did not hold. What *story()* tells after it in the same step starts with *[after a failed check]*. So a demo checks
first and narrates in the *else* of its check, as *5g/nsa.py* does; the figures of a measure are told either way.

What the rest stands on, a machine that never answers, a tool that gives nothing, stops the demo with *sys.exit(msg)*. *guarded(main, nodes)* runs
every *main*: a stop, an error of the client or of python is noted, STOPPED in its step, then every failure is listed with which of *nodes* are still
up, exit 1. *demo_test.py* gives each a line NOTE, which the summary of a run lists among the failures.

**In a toy**, *needs_subuid()* stops a demo whose daemon drops its privileges when there is a single uid mapping. The demos that a toy cannot play
are in *toy_targz/toy_drop*, read by *create_toy_targz.sh* and *demo_test.py*. *shared_dir(name)* gives a directory that the demo and the server both
see: */tmp/<name>* for a bundle, */var/lib/cloonix/bulk/<name>* for a toy.

**A module of the host** is named in a *HOST_MODULES* constant beside *ROOTFS_CHOICES*, its parameters after it, *"mac80211_hwsim radios=0"*, and
*need_host_modules()* stops the demo with the *modprobe* to type. **Another net** is named in *OTHER_NETS*, *fido* and *mito* for *c2c.py*.
*demo_test.py* loads an absent module by passwordless *sudo*, else reports a SKIP, and starts a net that does not answer. *all.py* reads both
constants of every demo before the first one, and stops on one report of all that is absent, with the commands that fix it.

*demo_test.py* reports a missing image as SKIP with its build command, runs
each demo under a timeout, waits for an empty net between two demos, and
prints the distinct KERR lines of syslog for each demo, passed or not.


The labs
========

A directory of *demos/labs* with a *lab.yml* is a lab: *apply* knows it by its name, the *Play* list of the canvas shows it with the
first line of its *about:*, *debug/check_apply.py* reads it, *debug/sub_labs.py* plays it and has a step for each.

* *about:* a line for the lists, then a drawing of ten lines at most, then what one learns; the net fits a screen.
* The daemons say their hellos each second: a student waits seconds, not a minute. The files say it when the time is not the usual one.
* *tests:* what the lab claims, each with its *within*. *try:* three things, a capture, a table, something that breaks.
* Every image is one that *cloonix get* lists, and nothing is asked of the internet.
* A module of the host that is missing is told by the word *not supported*, *Unknown device type* or *Requested type not found*:
  *apply* adds the *modprobe*, *sub_labs.py* skips.

An exercise, *fix_<what one sees>*, never has its cause in its name. Its fault is in a file or a *run:* of a machine, not in *links:*,
that *apply* would put back over a repair. */answer*, in its first machine, has the cause, then the lines to type, each after the name of
its machine and a *#*: *sub_labs.py* knows which tests must fail as it is delivered, types these lines, and wants them all to hold.
Its place in the way of *cloonix learn* is its line of *PATH*, in *cloonix_learn.py*; the lines of its *try:* are the hints, given
one at a time.
