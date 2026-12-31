# debug/ — tools for working on cloonix, not for using it

Nothing in here is shipped. `build_tools/layout_cloonfs` stages `demos/` into
`share/cloonix/demos` and deliberately leaves this directory alone, because
these scripts create and destroy objects at random, sweep processes and
unmount trees. They have no business on an installed system.

The programs that serve only the tests are not shipped either: the
selftests of the sat, the lte, the nr and the bt are in
`cloonix-debug.tar.gz`, which `./doitall` and `doitall.sh` leave in the
home beside the bundle, with the debug tables. `sublib.py` takes them from
`~/cloonix-debug.tar.gz`, or from the file `TESTITALL_DEBUG` names, and
runs them by the loader and the libraries of the cloonfs under test, that
of the toy in a toy run, whatever the distro; `baked.sh` and
`distro_baked.sh` push the file into each of their machines. A test that
does not find it fails and names it.

They are run from the source tree:

    cd sources/debug
    ./soak.py nemo 4

The nets they talk to are the ones already running; nothing here needs
installing.

The three global tests are the only scripts named `top_*`, the ones to
call first:

    ./top_testfast.sh                   minutes, a big breakage of a function
    ./top_testitall.sh                  the whole non-regression, then the endurance
    ./top_testitalltoy.sh               the same on two toys, then the endurance

Every other script here is one phase or one feature of these.

In the three, each test of a phase is a step (`steps.sh`): a step that
fails says `STEP FAILED` at once, a `CLOONIX-FAIL` warning of KERR-MARK in
the syslog, nemo and mito are emptied, started again when gone, and the
run goes on to the next; at the end the failed steps
listed, FAILED five times over and exit 1, the endurance following all the
same. Before that, the duration of every step, each against its last
pass (`~/.cache/cloonix/steps_<suite>.hist`): half as long again, and a
minute more, says `SLOWER`; then the test points of the run (`points.py`,
below). Only what every step needs, the nets or the
toys up, ends a run. Inside its step, `testitall.py` or a `sub_*.py` plays its other
checks after one that fails: one run gives every failure.

## top_testitall.sh -- the whole non-regression

    ./top_testitall.sh
    ./top_testitall.sh start                phase 1 only, the nets up

`TESTITALL_PARTS="docs flows"` plays only the parts named, after phase 1:
subs_first radios demos_first docs items subs demos toy_demos failures fuzz
flows loaded storm, and specials on the toy; radios is what `subs_first` lists of the sat,
the lte, the nr, the bt and the map. baked.sh shares them between its kvm.
`TESTITALL_QUICK=1` plays the same tests with short floods (`steps.sh`),
`TESTITALL_DEMO_NETS="nemo mito fido"` the demos on three nets, side by side.

Nine phases in a row, the short ones first and the long ones last, so a
failure is known at once: the two nets nemo and mito cleaned and started;
the tests of the latest features, so they fail in minutes: the subs listed
in `subs_first`, one file read by both suites and by the autotest, the
newest work at its top (`TESTITALL_SUBS_FIRST`, a space list, replaces it),
the demos listed in `demos_first`, the same way (`TESTITALL_DEMOS_FIRST`,
a comma list, replaces it), not played again with every demo; the 11 demos
of `toy_targz/transport_demo` and the
6 of `toy_targz/housekeeping_demo` with the transport_trixie and the
housekeeping_trixie of bulk; the doc checks below plus a `sphinx-build -W` of the
three books;
`testitall.py`, one check per item of cloonix with a sniff counting the
packets of each (cnt, kvm, lan, eth kinds, unplug, del, scp, vmount,
cnf caps, stp, dump, position, tap, nat on a cnt and on a kvm with a
published port, a2b, c2c to mito, save, the web port, del all) and the flows
(iperf3 between two perf_trixie, under a sniff read and unread, scp of 48 MB
through the agent alone and under load, an a2b rate, tcp and udp across the
c2c, the nat with iperf3 on the host, 32 MB by scp to a kvm); then every
`sub_*.py` (below); then `demo_test.py` on every demo, then on the 14 of
`toy_targz/asterisk_demo` with the asterisk_trixie of bulk and the 15 of
`toy_targz/strongswan_demo` with the strongswan_trixie of bulk, the 27 of
`frr_demo`, the 13 of `bird_demo`, the 7 of `suricata_demo`, the 12 of
`bind_demo` and the 9 of `ovs_demo` with frr_trixie, bird_trixie,
suricata_trixie, dns_trixie and ovs_trixie,
a missing image a SKIP naming its script, nemo and mito each
taking the next one, the long ones last (`LONG` in it) and the ones that
drive other nets themselves or boot a kvm (`ALONE`) at the very end, alone;
then `testfailures.py`, `fuzz/fuzz.sh`, ten seconds a target, where clang is,
`testbigflows.py`, the subs of `subs_load` with no cpu left (`load.py`, below)
and `teststorm.py`, the two stress ones run long there (a 600 s
all-at-once storm, a 1200 s moving-target storm); at the end the maximum
flows and every demo skipped with its reason (`/tmp/demo_skips.txt`, one
`CLOONIX-SKIP` warning each in the syslog), and what the host keeps from
one launch to the next (`host_state.py`, its readings at the start and the
end of each launch in `~/.cache/cloonix/host_state.hist`: cgroups and dying
ones, net namespaces, host devices and mounts, processes, file handles,
sockets, conntrack, slab, percpu, page tables, shmem; a count up at each of
the last starts says "grows run after run");
then `tst_max.sh` for the endurance. The docstring of `testitall.py` lists every check and
what it asserts. `TESTITALL_PHY=<iface>` adds and deletes a macvlan on
that interface; `TESTITALL_CNT` and `TESTITALL_KVM` name other images than
trixie and trixie.qcow2.

## top_testfast.sh -- the fast non-regression

    ./top_testfast.sh
    ./top_testitalltoy.sh start && ./top_testitalltoy.sh run ./top_testfast.sh

For a big breakage of a function, in minutes. It starts nemo and mito
itself (`top_testitall.sh start`: any running ones are erased first), except
under `top_testitalltoy.sh run`, where the nets are the toys already started.
Then `testitall.py` (every item
once), the short `sub_*.py` named in `SUBS`, two demos. Every step is
timed and the end prints the table of durations, the longest first, a
failed one marked: what
to take out of `SUBS` when the budget of `distro_baked.sh` is not held.

## top_testitalltoy.sh -- the same on two toys

    ./top_testitalltoy.sh [cloonix-toy.tar.xz]        the whole run, then the endurance
    ./top_testitalltoy.sh start [cloonix-toy.tar.xz]  the toys only, left running
    ./top_testitalltoy.sh run ./testfailures.py nemo mito   one test on them
    eval $(./top_testitalltoy.sh env)                       the same for this shell
    ./top_testitalltoy.sh stop

A test started by hand without `run` or `env` takes the installed client
and lands on the bundle's nets, not on the toys.

The newest `${HOME}/cloonix-toy.tar.xz` when none is given. Any nemo or
mito running, bundle or toy, is killed; the tarball is unpacked twice under
`${HOME}/testitalltoy/nemo` and `/mito` (`TESTITALLTOY_DIR` moves it),
`setup.sh` names each, both are started, and phases 1.1 to 9 of
`top_testitall.sh` run on them through the toy's own client, config and demos:
`CLOONIX_CLIENT`, `TESTITALL_CFG`, `CLOONIX_DEMO_DIR`, `TESTITALL_SYSLOG`.
`TESTITALL_TOY` tells the tests what is not the toy's: the tap of a toy is
in its network namespace and is not addressed from the host, a killed net
leaves its proxymous and container init alive, a net restart is
`<net>cmd stop` then `start`. Everything else, kvm included, runs as on a
bundle; `/dev/kvm`, `/dev/vhost-net` and `/dev/net/tun` must be readable
and writable by the user. With the toy on a single uid mapping (no subuid
lines or no `newuidmap`, the toy chapter of the user book has the whole
of it) `TESTITALL_TOY_SINGLE_IDMAP` is set and `demo_test.py` skips the
demos whose daemon drops privileges. The endurance is `tst_maxtoy.sh`:
`top_testitalltoy.sh start`, then `soak.py` on the toys through the exports of
`env` (`TESTITALL_TOY` and `CLOONIX_CLIENT`: the toy's client, and its work
zones and syslogs inside the rootfs of each net, where the soak reads what
a dead container left). Phase 9 execs it, after the verdict;
`TESTITALL_NO_ENDURANCE=1` ends the run there instead, the toys stopped,
exit 1 when a step failed. A specialised toy missing in `${HOME}` is a
failed step, its build command printed.

The daemons of a toy log in the syslog inside its rootfs, which copies its
KERR lines into `~/cloonix_kerr/<net>.log` of the host, a file per toy:
the whole run copies those files, the specialised toys' too, into
`/var/log/syslog` as `KERR-TOY` lines, as they come, one tail per file. The start and every
phase are `CLOONIX-PHASE` lines tagged `KERR-MARK`, in both runners and in
`testitall.py` and `demo_test.py`. At its end, failed or not, a runner gives
`run_report.py` its console (`/tmp/testitall_console.txt`,
`/tmp/testitalltoy_console.txt`), the log of every demo that did not pass
(`/tmp/demo_fails.txt` lists them), for the toy the init-starter
logs of the toys, and the lines of the host syslog, and of the syslog of
each toy, since the launch that tell a fault with no KERR (a segfault, an
oom kill, a kernel trace, a core dumped) or that a cloonix program wrote
out of a KERR; `tst_max.sh` and `tst_maxtoy.sh` give it, at their end, ctrl-c
included, their output (`/tmp/eternal.txt`, `/tmp/eternal_toy.txt`) and the
findings of the soak (`/tmp/soak_*.txt`). It puts them into the syslog as
`KERR-RUN` lines, 200 a second, each file bounded, the cut said, the last
one `REPORT done`. So `grep KERR /var/log/syslog` after a run holds it all:
the markers, the KERR of the bundle or of the toys, what the programs
cloonix runs said (the stderr of a cloonix-kvm)
and the run itself. From the last launch, a rotation of the night included:

    cat /var/log/syslog.1 /var/log/syslog | grep KERR | tac | sed '/KERR-MARK: CLOONIX-PHASE top_testitall[a-z]*\.sh start/q' | tac > /tmp/kerr_syslog

Each runner prints at its start, and again at a failure, what to give back
(`handback.sh`): the command above for its own launch, writing
`/tmp/kerr_testitall.txt` or `/tmp/kerr_testitalltoy.txt`, and for when
more is asked one `tar` of the files that file holds only bounded -- the
console, the logs of the demos that did not pass, the whole syslog or, for
the toy, the syslog and init logs of each toy and its
`~/cloonix_kerr/*.log`, the maximum flows, the endurance -- into
`/tmp/handback_testitall.tar.gz` or `/tmp/handback_testitalltoy.tar.gz`.

`kerr_triage.py` folds the KERR lines, the `KERR KILL` of a KOUT first, and
counts the `KERR-RUN` lines without folding them; `demo_test.py`, `soak.py`
and the autotest leave them out of their KERR. The `TRACE` lines, what the
recorders told before a fault or at a failed test, it lists last; the tests
and `demo_test.py` leave them out of what they look for.

## build_tools/vmbuild -- the suites in kvm

    cd ../build_tools/vmbuild
    ./builder_testqcow.sh --list        the machines kvm_autotest_<distro>.qcow2, in bulk or missing
    ./builder_testqcow.sh --create      the missing ones built, their bases first (--erase: erased)
                                        the tests below stop at once when the local mirror does not
                                        answer; NO_REPO=1 before them goes on without. doitall.sh
                                        needs no mirror: it says so and builds
    ./doitall.sh quick && ./not_so_top_baked.sh
                                        the build it needs, then the quick run: every sub, every demo,
                                        testitall.py, testfailures.py, the tree, short floods, a storm,
                                        and distro_baked.sh beside, some 90 minutes:
                                        ~/not_so_top_baked.tar.gz
    ./doitall.sh && ./top_baked.sh      the whole build, the quick run, then the long baked.sh:
                                        ~/top_baked.tar.gz

baked.sh, on oven, trixie only: four kvm side by side made from
kvm_autotest_trixie.qcow2, the bundle or the toy in each, its parts of the
suites (`parts_of`), as user `user`, with the tests of ~/sources.tar.gz; the
maxima one kvm at a time, then the endurances of the floods and the four storms
together; each tarball packed
as its run ends. distro_baked.sh, on nemo: for each distro, in two kvm, the
installation and top_testfast.sh on the bundle and on the toy, a line
per distro and kvm in the summary of ~/autotest.tar.gz. Each kvm writes
results_outputs.log with a summary at its end and kerr1_outputs.log (the
KERR lines of syslog during the suite). Launched by hand, each waits for a
doitall.sh still building and leaves ~/top_baked.tar.gz, the one file to give
back. The chapter *The autotest* of the developer book has the whole of it.

## sub_*.py -- one feature each, runnable alone

    ./sub_kvm_persistent.py             defaults: nemo mito
    ls sub_*.py                         the list

Each file is one check of one feature testitall.py does not touch, on the
two nets already up, with the helpers of `testitall.py` (through
`sublib.py`: a websocket client and its reader thread, a webshark fed by
the test, the udp frames it is fed, a wait for a KERR; `cellsub.py`: the
steps an lte and an nr play alike; `browser.py`: a chromium driven as a user
does); it creates what it
needs under names starting `tisub`,
deletes them at its end, and starts by deleting them if a previous run left
them. Run by top_testitall.sh as its fourth phase, in the order `ls` gives,
except those it ran first.

  sub_quick_answers         the time of each answer: add, plug, sniff=on and
                            off, unplug and del of a cnt, a tap, a nat, an
                            a2b, a sat, an lte and a bt, the first ssh of a
                            new cnt, a c2c from its add to its first ping: a
                            TIME line each, the median under its bound
                            (QUICK_ROUNDS 5, QUICK_SLACK 1)
  sub_net_rest              what a net costs when nothing happens in it: the
                            wakeups and the cpu of each program, an item of
                            each kind there: a REST line each, the wakeups
                            under their bound (REST_WAIT 4, REST_SECS 10)
  sub_sniff_at_ok           a sniff at once after the ok of cnf sniff=on,
                            run first: on an eth on a lan and on an air of
                            a cnt radio just plugged, on, a sniff neither
                            refused nor arming the capture itself, off, its
                            snf gone from /proc at the ok, on again with
                            no pause, 5 rounds (SNIFF_ROUNDS); an on right
                            behind an off on a bt whose process is held, no
                            ok before its process answered; no KERR of the
                            capture code naming them; the air skipped
                            without mac80211_hwsim
  sub_toy_first             the first minutes with ~/cloonix-toy.tar.xz: a
                            space in its path, cloonix try with no setup.sh
                            typed, the user namespaces closed as ubuntu
                            closes them, moved, its ports taken, a sudo by
                            habit, two nets asked, a user of a windows domain,
                            two toys of names alike
  sub_pasted                the cloonix lines of README.md, the news, the
                            site and the pages of the user book that make
                            their own net, each page from an empty net, in
                            bash as a reader pastes them: every line ends
                            well, but those that name what a page does not
                            make
  sub_dhcp                  cnf eth0 ip=dhcp: two machines of a nat, each
                            its address, the gateway, the name servers, the
                            place of one that is gone, a lan where nobody
                            answers
  sub_nat_neighbour         a nat on a lan with its guest and two
                            neighbours, run first: one neighbour down, the
                            arp of the other for it unanswered, and its
                            solicitations for fd00:9::2 and its link-local,
                            the nat silent; up again, reached at its own
                            mac; a ping of 10.117.0.1 by a mac no machine
                            has, flooded to the nat, unanswered; the guest's
                            gateway at the mac of the nat;
                            then another nat in its place: the guest has
                            its mac at once, by the arp it sends plugged
  sub_open_ports            an unknown on the network with no password, a page
                            of another site in the browser of the user, and a
                            guest behind a nat with the shipped password:
                            the two ports full of silent connections, of
                            handshakes and headers that never end, the user
                            in at once; bad frames, wrong passwords, a frame
                            sent again: closed, the client named; a frame, an
                            image, a script, a websocket of another site 403;
                            on the socket of the machine the first frame
                            signed, the next ones not for who asks it;
                            the headers of every answer; a flood of 5 s
  sub_web_cert              the certificate of the web port as browsers meet
                            it, run first: served and trusted it verifies
                            for 127.0.0.1 with 30 days left, the one of
                            /usr/share/cloonix/cert; 5 refusals of firefox
                            (bad certificate) and 5 of curl (unknown ca): no
                            ERROR, one WARNING at most naming its alert, the
                            descriptors back; http:// a 302 to https://;
                            /favicon.ico, the probe of the page, a 204 and no
                            KERR; a page beside 20 silent connections; the
                            medians of 10 handshakes, pages and first frames
                            of /topo
  sub_web_consoles          the terminals and the desktop of the canvas, run
                            first: the ssh console of a cnt and of a kvm, a
                            command, a resize read back by stty, exit; the
                            serial console of the kvm, its login prompt; the
                            box console of the cnt, a paste of 300000 bytes
                            in it; 4 MB of output held at 1 MB for a page
                            that has not shown them; KO_name_not_found of no
                            guest, and a console of no kind refused with its
                            reason in the terminal and a close; the desktop
                            of the kvm: its url, the page, rfb.js, the RFB
                            greeting and its security types; of a cnt, of no
                            item, of the kvm deleted a 404 and a KERR
  sub_desktop               the page of the desktop of a kvm in a chromium, no
                            kvm needed: a screen played by the suite sends all
                            that cloonix-kvm sends, raw and hextile tiles, a
                            cursor, another size, and each pixel of the canvas
                            is as sent; the encodings asked; a click, the wheel
                            and keys come back; no file missing, no error
  sub_guest_shell           ssh with no command and the two panes of files,
                            in a cnt and in a kvm, run first: on a pty a
                            command, stty size 40 100 then 50 132 after a
                            resize, exit 7 the exit code; the guest pane at
                            the home, a file, a directory and a link with
                            their kinds, a directory not there refused with
                            the warning of cloonix-cxp-srv, F7 F8, F5 up,
                            down and from the cnt to the kvm; scp -r down
  sub_snf_items             the capture of a tap, a nat, an a2b side, a sat
                            gateway, an lte pdn and a c2c, run first:
                            sniff=on before the plug, an unplug and a plug
                            again, sniff=off then on, the arp of a cnt in each;
                            one snf each; del and the same
                            names made, plugged and sniffed at once, their
                            old captures still going; after the del none of
                            their processes left; no KERR of the captures;
                            the cnt keeping the lan through every del
  sub_snf_filters           the filters of cli sniff, run first: 44 of them
                            on 19 kinds of frames, each gets its own and no
                            other; 27 wrong ones refused with their sentence,
                            by the client or the server, a good one after;
                            16 sniffs of one eth, the 17th told so
  sub_ssh_scp               ssh with a command and scp, run first: exit
                            codes, the two outputs apart, 3 MB of bytes; 15
                            odd file names, size zero, /proc, a tree by -r,
                            8 MB by the socket of the net and by its port;
                            a guest on both sides, a path not there, no space
                            left; the guest deleted under each of them
  sub_read_back             each setting of an a2b, a nat, a c2c, a lan and a
                            cnt set, read in dump commands, set again, a wrong
                            value refused and the line unmoved, taken back,
                            run first; two clients adding then deleting one
                            name at once; the words of an interface in plug
  sub_net_stop              start and stop on a third net of cloonix.cfg, run
                            first: no net, an unknown one, two, one that
                            runs, one that does not; ssh, scp, sniff, trace
                            and add at work when it stops: each ends and says
                            why; started again behind the stop, two starts at
                            once; the address of the canvas, its user and its
                            password said by the start; skipped on a toy
  sub_names                 one name, one item, run first: an add of every
                            kind of the name of every other kind (cnt, kvm,
                            tap, nat, a2b, sat, lte, c2c, lan, air, phy)
                            refused with the kind that holds it; a plug onto
                            the name of an item, an air plugged as an item;
                            the reserved names; eth0 wlan0 A B gw1 st28 pdn4
                            ue1 refused as a lan by the client and by the
                            server, gw5 st29 pdn5 ue29 st01 taken; del of a
                            lan and of an air; a freed name taken by another
                            kind. The air with mac80211_hwsim, the phy a
                            macvlan of TESTITALL_PHY, on a bundle
  sub_commands_replay       dump commands replayed, run first: every kind
                            with every setting on the net erased, dump
                            commands kept, del all, each line run again as a
                            shell reads it, and dump commands the same lines,
                            then all of them once more through cloonix -,
                            a startup_env= with a $ and quotes among them;
                            no KERR of the captures made again
  sub_web_settings          the settings with no panel, from the menu of the
                            canvas, run first: POST /ctl/cnf-setting of a
                            nat, a lan, a c2c, a cnt (refused on a toy, no
                            cgroup), the answer on the websocket; a setting
                            sent to an item of another kind refused with the
                            words of the server; a bad kind or cmd a 400; the
                            refusal of an add, a plug, a del of the menu told
                            to the page
  sub_lte_selftest          the lte helper on a clock of its own, run first,
                            on a bundle and on a toy:
                            each check fails on a warning it did not cause;
                            milenage, KASME, the keys of nas, CMAC, EIA2 and
                            EEA2 against their vectors; the tbs, mcs, cqi,
                            bsr, cce and re tables; rlc am clean and losing
                            20%, every sdu whole and in order; the pdcp of
                            the srbs and the drb over the wrap of their sn;
                            a mac pdu built and parsed back; every key set
                            and shown, refusals with what they take; the
                            arp and dhcp of the modem, pings of the server,
                            ue to ue, the pgw, the gateway of the modem on
                            its lan, of 1400 bytes, 3000 udp packets down;
                            the downlink near the cell, two layers of 20 MHz
                            after a restart of the cell; idle, a service
                            request, the paging; a handover and its pings,
                            then a second one back with a3=6 ttt=1280;
                            a ue off connected and off idle, each detach
                            over the air, a cell off; a full cell, its
                            system information still sent; a usim of
                            another key refused; eea2; the capture of two
                            cells, one of 6 prb, a ping cut in rlc pieces,
                            a paging, eea2, a handover; 3 cells and 28 ues
                            at once
  sub_webshark_lte          webshark on the capture the lte selftest writes,
                            run first: link type 148, a row per record by
                            its kind and rnti kind, every field as many rows
                            as records, the rrc of the ccch, the paging, the
                            system information, the rars, the attach request
                            and accept, the echoes of 1400 bytes put back
                            from rlc pieces, none from a loss or ciphered,
                            gtp-u, the filters of the lte bar, two trees
  sub_lte_system            an lte between containers, run first, its
                            system: attach, pings through the nat, ue to ue,
                            the pgw, the gateway of the modem, 1400 bytes;
                            idle, a service request, a paging with nat=off;
                            a handover at 150 km/h and one back; a ue off
                            and on, a cell
                            off; loss and fading; eea2; the capture of the
                            air by cnf sniff=on, cli sniff and the webshark
                            of the page; refusals with what they take; an
                            lte of 8 cells, 4 pdns and 28 ues, all
                            registered; no KERR nor KOUT of the lte code
                            but its refusals
  sub_nr_selftest sub_nr_system sub_nr_keys sub_webshark_nr
                            the four of the lte, on an nr
  sub_bt sub_bt_air sub_webshark_bt
                            the bt through the server, its air alone, its
                            capture in webshark
  sub_apply                 a lab as a file, cloonix_apply.py: a lab.yml
                            applied, applied again with nothing done, changed,
                            undone by hand and put back, written by dump lab,
                            deleted and made again; its tests; a mistake, a
                            run that fails; a file of containerlab; the lab
                            in a tar, and through a pipe
  sub_why                   why <machine> <machine or address> [<port>],
                            cloonix_why.py: the road of a ping, hop by hop, on
                            a chain of two routers and an a2b, then some forty
                            faults made one by one, each found with its place,
                            its cause and the line that mends it, those of the
                            table FAULTS mended by its lines alone; the tunnels,
                            an esp and a switch of vlans by frames made in the
                            test; the exercises fix_*
  sub_terminal              what the client shows in a terminal, a pty and a
                            small screen that follows it: the two panes of
                            files, each key, the window made smaller, the guest
                            deleted under them; cloonix alone and cli <net>
                            alone, tab, the line typed played; the line meant
                            after a y or a n; the progress of an scp, a program
                            the image has not; cloonix check, the nets up, the
                            port of another taken
  sub_try                   cloonix try: the first lab made on an empty net,
                            again with nothing done, a net of the user left as
                            it is, each line that it says to type played; a toy
                            of one subject, with no lab
  sub_report                cloonix report: the file that goes with a fault, the
                            net and a refusal in it, no password nor secret; a
                            net that is down, a directory with no right
  sub_learn                 cloonix learn: the exercises one after the other,
                            a hint at each turn, the lines of the answer typed
                            and the next one told, one made again, the last;
                            in a terminal a net in the way deleted after a yes
  sub_save_cnt              save <container> <name>: a container as an image of
                            bulk, a file and a setuid bit in the one made of
                            it; what is refused, one killed: nothing left
  sub_labs                  the labs that come with cloonix, demos/labs, each
                            taken by its name: its tests, applied twice, given
                            back by dump lab, the lines of its try: typed; a
                            cable of the ring cut, a provider lost; the
                            exercises, fix_*, fail on their fault and no
                            other, then hold once their answer is typed; in a
                            toy three of them all
  sub_lab                   the lines of several requests, cloonix_lab.py: cnf
                            ip= gw= on a net of three, the first ping through,
                            the address of a family replaced, the route kept
                            by an address set twice, each wrong line refused
                            with the right one; dump commands --ip played
                            gives the net back; open: 25 connections of 3 MB
                            at once, whole, no cat left in the guest, a port
                            taken, nobody listening, ctrl-c; test and wait;
                            sniff all: one ping on each cable of its road, in
                            order, in lines and in a pcapng, the words of an
                            arp, a tcp, a udp, a vlan; outage: a
                            cable cut 2 s by hand, a road that heals, one
                            that does not, the cable mended; dump last after
                            two del all, played, the same net; the track of
                            a gpx followed on the map; ssh all
  sub_leg_wait              a leg waits for its agent: an ssh right after
                            the add of a container goes through, its agent
                            answers from the first ping on, its exec server
                            started before that agent; to no guest
                            refused at once; a session begun as another
                            ends, whole; to a container whose agent is
                            stopped, KO_ping_to_agent after 12 s with a KERR
  sub_lte_keys              the keys of an lte no other test sets, run
                            first: sched pf seed s1_ms hyst mcc mnc tac in
                            one line and in dump commands; a pdn of its own
                            pool, gw and dns, a ue on it; a usim of its own
                            keys, another key refused with its KERR; every
                            value out of range refused with what it takes,
                            a line of a good and a bad key refused whole
  sub_sat_selftest          the sat helper on a clock of its own, run first:
                            each check fails on a warning it did not cause;
                            a pdu put back wrong told from a loss of the
                            emulation, GSE and RLE; every key set and shown,
                            every refusal, the lines of the control link,
                            show cut at its bound; the bounds crossed: the
                            mac table, the fifos of a gateway, of a terminal
                            and on board, 1000 simulated terminals, the
                            events ring, the frame lengths, the cra over its
                            carrier, aloha of no band, a trace of unknown
                            terminals, periods late; the capture on its
                            socket, nobody there; aloha packets given up and the
                            window of the gateway over them, each backoff,
                            an ack after its timeout, replicas at a carrier
                            gone; crc vectors, GSE and RLE byte for byte and
                            cut at random, the modcod and waveform tables,
                            the forward frames of 100 ticks, cra and rbdc
                            shared fairly, the rbdc request, CRDSA against
                            DSA, logon, delays, a faded broadcast, the
                            return at its cra, the forward at its modcod and
                            at that of a fade, aloha, scpc, bbframe
                            regeneration, the RLE sequence after a loss, a
                            restart and rle_crc, a spot over the inter satellite
                            link, a terminal to a terminal in a star and in
                            a mesh; the qos classes, ip regeneration and its
                            on-board switch, two gateways on one lan, vcm,
                            carrier groups, simulated
                            terminals and traces replayed, logoff, a
                            constant c/n, the access of each fifo, rbdc
                            injected, an isl delay of a file; every kind of
                            transmission captured and read back
  sub_webshark_sat          webshark on the capture the sat selftest writes,
                            run first: link type 147, a row per record by
                            its kind, every field as many rows as records,
                            the frames put back from RLE and GSE fragments
                            each an icmp echo of good checksum, none from a
                            loss, three echoes from two BBFrames of a vcm
                            carrier, the filters of the sat bar, two trees
  sub_sat_system            a sat between containers, run first, its system:
                            ip regeneration switched on board (four hops
                            between terminals), vcm by dscp and by
                            default_pcp, carrier groups, power=off and its
                            logoff, min_cn, rbdc_inject, dama_simu random
                            and of a trace file, show events read back as a
                            trace, the qos keys shown and dumped, the
                            capture of the satellite by cnf sniff=on, cli
                            sniff and the webshark of the page, refusals of
                            the new keys, a sat of 4 gateways and 28
                            terminals, all logged on; no KERR nor KOUT of
                            the sat code but its refusals
  sub_sat_link              a sat between containers, run first: logon,
                            round trips of four hops, a terminal to a
                            terminal through the gateway (star) and straight
                            (mesh), the clear sky modcod and waveform, a
                            fade and its modcod, an outage counted in
                            fwd_lost, delay=250, bbframe regeneration with a
                            faded uplink, then the first alpdu cut thrown
                            away by its sequence number, none with
                            rle_crc=on, aloha, scpc, refusals with their
                            reasons, dump commands, the panel of the web, a
                            second sat over its inter satellite link, no
                            KERR of the sat code but its refusals
  sub_a2b_sat               an a2b as a satellite link, run first: a profile
                            file of delays followed by the round trips and
                            looping, the same profile on B2A in step with
                            A2B (one clock per net), a fade of gain= under
                            QPSK 1/4 holding the requests up to 2 s, damams=
                            on an idle and a busy ping, framems=, losses in
                            runs with burstms= and one by one without, the
                            refusals of a profile by its line, the profile
                            and the keys from the panel of the canvas
  sub_a2b_replace           qsize and bsize read back in dump commands, the
                            address rewrite of each direction as a one-way
                            nat seen in the source of the answers
  sub_a2b_shaping           delay, loss and jitter of both directions seen by
                            a ping, jitter in dump commands, the clean cable
                            back once cleared
  sub_big_segments          32 MB up and down from a kvm then a cnt, through
                            an a2b then a nat, whole and in 30 s each: the
                            a2b clean, delayed, limited, reordering, changed
                            in the flow, losing a frame in a thousand; a
                            sniff sees no frame above 1514 bytes; the
                            datagrams of a udp up and back, whole, in order
  sub_air_medium            the medium of the airs through a netlink
                            overflow: the ping of the cell still captured
  sub_air_kvm               the medium of the radios of the kvm alone, with no
                            kvm nor net, in a namespace of the user: peers,
                            broadcasts, a flow in order, the capture, the
                            map, two kvm deleted with no other harm
  sub_airchurn              an access point and a station stay associated,
                            no ping lost, while the net adds and deletes
                            containers
  sub_wifi_neighbour        an access point and its station of the net stay
                            joined while containers with radios come and go on
                            the peer; the pids of the containers with radios of
                            both nets never meet, nor their netlink ports, and
                            no radio is held by a port made of a pid; skipped
                            without mac80211_hwsim
  sub_c2c_udp_garbage       malformed datagrams on the udp port of a c2c:
                            dropped, same c2c processes, the ping crosses;
                            both c2c processes hold no capability and have
                            8 MB to receive in, a toy too; 60 pings at once
                            of six sizes cross whole, that garbage beside
  sub_c2c_order             udp flows across a c2c, more than it carries and
                            less: no datagram behind a later one of its flow,
                            one in a hundred at most; tcp both ways, what was
                            sent again and lost said
  sub_c2c_peer              a sixth c2c refused, five are served; one whose
                            peer has another password is gone in a minute, the
                            syslog says why; a path of
                            1300 bytes then 1100 under the c2c: pings of 1500
                            and 2 MB each way cross (sudo); on a third net,
                            the peer net frozen 8 s, the same cable, then
                            28 s, made again on the same lans; stopped and
                            started: the c2c is back by itself
  sub_c2c_replug            a c2c unplugged and plugged back at once and
                            after a pause, five rounds: dump commands follows
                            each move, the plug back is done and not taken
                            for already on, the ping crosses, the next
                            unplug is accepted
  sub_c2c_mac_mangle        cnf mac_mangle= given after the c2c is
                            cabled: every frame from the peer wears the mac
                            on this side, arp sender included, the ping
                            works both ways; a bad mac and a cnt refused; the
                            next c2c of that name has none, on either side
  sub_cnt_limits_enforced   cnf cpu=25 measured on a spin loop, ram=100
                            kills a 200 MB shell, 0 lifts both
  sub_cnt_mistakes          what a user gives to a container and takes away
                            under it, run first: vmount= and startup_env=
                            given twice; a directory on a file of the image;
                            a shared directory, then the image, erased under
                            the container; an image with no shell, closed,
                            behind a link, on a disk read only, persistent on
                            two nets; the mounts of
                            cloonix taken from inside; a user with no
                            line in /etc/subuid; each refusal in the words
                            that mend it, its name taken again
  sub_cnt_base_dirs         the directories of a normal system in a container:
                            /root mode 700, /var/log, /var/tmp mode 1777,
                            /var/run; on the cnt image, and in a toy on
                            self_rootfs too, which has no /root of its own
  sub_small_ip              what the agent of a cnt gives an image of docker:
                            its small ip beside the one of the image, shows,
                            changes and refusals; as <uid>:<gid>; own <file>;
                            /etc/cloonix_start, its log, CLOONIX_START=0
  sub_cnt_syslog            the syslog of a container: rsyslogd up, /dev/log,
                            a line of logger in /var/log/syslog, no error of
                            rsyslogd; on the cnt image, and in a toy on
                            self_rootfs too, its /var an empty tmpfs
  sub_container_devices     the base device nodes always, and each of
                            /dev/net/tun, /dev/kvm, /dev/vhost-net,
                            /dev/rfkill the host has, usable as hostapd needs
  sub_guest_users           a simple user of a guest calls the exec server, that
                            gives a shell of root: refused, and root is not;
                            nothing for him to write in /cloonixmnt
  sub_escape_cnt            a container tries, and must fail, each known way
                            out: the system calls cloonix-box refuses (64,
                            32 and x32 bit) and the socket families it
                            refuses; the masks of /proc and /sys taken off,
                            a device node, a host filesystem, a cgroup
                            release_agent, a program named by a sysctl, a
                            chown out of the map; a host descriptor or mount
                            left open; the console shell made /proc/self/exe;
                            a volume with links, a setuid file, a node, caps;
                            a planted symlink for the next start
  sub_suid_refusals         the boundary cloonix-suid-power keeps against a
                            user of the host who is not the net owner: the
                            one setuid binary 4755, /var/lib/cloonix sticky,
                            the net dir and store 0700 and the sockets 0600
                            owned by the owner, hostile values on the client
                            refused with the net still up
  sub_map                   the map: two cnt radios and two kvm radios in
                            an ad hoc cell; off the map a ping as on a lan;
                            placed 10 m apart, cnf <air> show and iw station
                            dump give the signal of the path loss; 200 m
                            indoor out of reach, env=free in reach; speed=
                            and path= move a machine in dump map, the ping
                            lost past the reach; dump commands; map off;
                            refusals with their reasons; a machine deleted
                            off the map, del all empties it; gps=on,
                            follow=on, a fix off the map dropped with its
                            WARNING, a ship's AIS, its position and its
                            static data; an aircraft's ADS-B
                            heard on tcp 30001 of a receiver, decoded to its
                            place, altitude, callsign and velocity, its climb
                            and its landing, none past the radio horizon; a
                            del all of machines followed and giving fixes,
                            their last fixes no WARNING; no other KERR of
                            map.c or vwifi.c
  sub_cntwifi               wlan=1 and =2 give wlan0 wlan1 on the air
                            cntwifi; plug and unplug move a wlan between
                            airs, an eth on an air and a wlan on a lan are
                            refused, no item named cntwifi; dump json, dump
                            list, the /topo of the canvas and the capture socket
                            of each air follow; the radios are returned (loads
                            mac80211_hwsim with sudo, skips without)
  sub_cli_demo              the demo verb: its list, every demo of the demo
                            directory and nothing else; in a directory made
                            here, a demo by its path, its bare name, the
                            words of its area and name, its exit code its
                            own and said; an area of several, a name of
                            nothing, a file of no shebang refused, said
  sub_cli_via_unix          the exec server of the containers alone on its
                            loader and libraries, the client --via-unix on
                            its socket: ssh out, err and exit apart, a MB
                            through stdin, scp of 3 MB up and down, another
                            verb refused, a dead socket said with its path;
                            skipped in a toy
  sub_client_complete       cloonix --complete and --complete-usage give
                            the client's own tables, the names of the net
                            where they go (a cnt for ssh, not for save, a
                            nat for dump ip, a lan for cnf and del, the peer
                            for c2c), a short verb completes as the whole;
                            --completion prints the hook; list 0 asks
                            nothing, list 5 gives the version, list abc is
                            refused
  sub_client_exits          the client into a closed pipe ends quietly with
                            status 0; a wrong verb, net, word or option ends
                            with a status and a sentence, no traceback; the
                            mistakes of a first day answered by the line to
                            type; whole lines typed on a pty run, none waits
                            for one more word; the same with a machine there;
                            del with a star; the lines of cloonix - ; another
                            program on the port of a net
  sub_del_all_hold          a tap, a nat and an a2b posted by the page, a tap,
                            a cnt and its plug asked by the command line
                            while a del all runs: held, made after it in the
                            order asked, none refused, the KERR that says so;
                            then kvms deleted, or all, 0 to 57 ms behind their
                            add: every request answered, none left
  sub_cli_monkey            on a third net, 40 s of lines of the client drawn
                            from its own grammar and spoiled as a user does,
                            words missing, moved, with a slip, empty, very
                            long, files that are none; then three at once,
                            ctrl-c at any moment, a reader gone, a disk full:
                            each ends by 0 or a refusal with its sentence, no
                            traceback, one refused has changed nothing, the
                            dumps agree, del all leaves nothing; MONKEY_SEED
                            plays the same dice again; skipped in a toy
  sub_lab_random            two nets at random, every kind but the kvm and the
                            phy, given back by dump lab and apply, by an apply
                            stopped by a ctrl-c then played whole, by cloonix
                            - ; the settings of 0 and off that are no default;
                            60 times the file spoiled as by hand, apply --dry:
                            a sentence each, the net as before; LAB_SEED plays
                            the same dice again
  sub_accidents             on a third net, four clients at random on the same
                            six names, 40 s, while its programs are killed at
                            random, four a second, at any step of a birth or of
                            an end: each request answered, nothing left after
                            del all, nor after a stop under it; the dice are
                            printed, ACCIDENTS_SEED plays them again; skipped
                            without sudo
  sub_daemon_lost           on a third net, each daemon killed by kill -9, and
                            a nat, an a2b, a capture; a capture and the server
                            of the canvas frozen: another one after 20 s; no
                            process to be had for the server: the net goes on;
                            the child that makes or unmakes a container killed:
                            nothing left of it, the net starts again;
                            what is asked behind the kill is done, the net
                            goes on or stops whole, the next start cleans,
                            the directory of a persistent container is never
                            touched; skipped without sudo
  sub_del_in_flight         a cnt, a tap, a kvm, a nat, an a2b and a c2c
                            deleted right behind their plug, delay swept: the
                            plug is answered ok or ko (never NO ANSWER), the
                            delete succeeds, neither the item nor the lan
                            stays, no plug reaches cloonix-lan after its item stopped;
                            then a cnt deleted behind its own add: the add
                            ok or ko "deleted", the delete ok, no ERROR of
                            the cnt, its name taken again at once; then one
                            deleted behind a cnf on the same connection
  sub_disk_full             a third net on a disk of 60 MB of its own: an image
                            and a save larger than the room refused, nothing
                            of them left; all works with not one byte free; a
                            read only disk said at the start; its programs
                            taken away under it: the net ends whole by itself
  sub_eth_move              a cnt eth0, then a nat, moved onto four lans by
                            four clients at once, then unplugged by four:
                            every one ok, one plug in dump commands and the
                            topology, then none; no KERR naming them but a
                            move met by another (MOVE_TRIES, MOVE_CLIENTS);
                            a move onto a bad name refused, all as before
  sub_fail_bad_images       a zero-byte and a text qcow2, a file as rootfs,
                            a missing added_disk: refused with a reason
  sub_fail_publish_busy     publish= on a host port already held, and an add
                            nat with that port: ko at once, the previous ports kept, the nat still
                            carries traffic, a free port then works; the
                            port and why are a KERR of proxymous in the
                            syslog of the host; 16 ports, the most, an
                            address to each, all open
  sub_docker_image          an image of docker from a registry, the test, to
                            its container: fetched, its program started with
                            its user and variables, an address though it has
                            no ip, startup_env=, CLOONIX_START=0, start=, init=;
                            then its tree given to root, as a sudo tar does
  sub_flow_stats            the test points of an a2b, the two ends of a
                            c2c, a nat and an snf: the frames their threads
                            count hold those of the pings that cross them,
                            none refused, the files gone with the items; a
                            tcp of small segments across the c2c, its frames
                            sent by tens; a file across a sat, those of a beat
                            joined, none above the mtu for who receives
  sub_points                the test points and points.py, run first: a cnt
                            and an a2b added, plugged, deleted, three times,
                            each add counted by the server and by its user,
                            the a2b told though it is gone, the longest with
                            its step and its check; no name of an item in a
                            point; a mean DEARER, a program BIGGER, a file
                            GROWN said, a slower machine not
  sub_ftopo_consistency     ftopo holds exactly what was built, the lans
                            under each endpoint, dump lans agrees
  sub_guest_kerr            a put a cnt and a kvm cannot write: the warning
                            of their cloonix-cxp-srv is a KERR "guest <name>"
                            in the syslog of the net, and a KERR line of the
                            cnt's own syslog
  sub_host_clean            processes, mounts, netns and links of the host
                            identical before a full topology and after del all
  sub_kvm_crash_reboot      a kvm whose kernel resets by a triple fault, four
                            times, in the middle of a copy out of it: it
                            boots again in the same cloonix-kvm, its agent
                            answers, its cable carries, no fd is left open
  sub_kvm_added_cdrom       added_cdrom=: a second rom, the file's bytes
  sub_kvm_added_disk        added_disk=: a virtio disk, bytes written at
                            1 MiB are in the host file and survive a reboot
  sub_kvm_disks             the disks a user gives to a kvm, run first: an
                            image, a cdrom, a disk of mode 000 or 444, the
                            chmod that opens it said; an image that a
                            --persistent machine has, given to others as their
                            image, disk or cdrom; one with no linux, one cut
                            short; ram= too small; /dev/kvm closed; a save on
                            a full disk, nothing left of it; the image erased
                            under its machine, that reads it, reboots and ends
                            by a poweroff with no warning. Where no kvm can
                            be, a sandbox with gcc, sudo and a /dev/kvm of any
                            kind, kvm_fake.c plays the machine
  sub_kvm_no_agent          --no_qemu_ga, run first: a login on the console,
                            an address given there, pings both ways; ssh
                            refused and why say that it has no agent; a
                            poweroff typed ends it; played as sub_kvm_disks
  sub_kvm_console           a console nobody reads never stops its kvm
  sub_kvm_devices           the screen, the keyboard and the mouse of a kvm by
                            the web port, as the novnc page drives them: a
                            console painted red in the guest is red in two
                            pages, a key and a click pressed there are in its
                            /dev/input; 64 MB erased and trimmed by the guest
                            leave the file of its disk; skipped where the
                            guest has no driver of them
  sub_kvm_images            a kvm of every linux image of bulk the soak
                            draws, as many at once as the free memory holds:
                            each agent answers on the libraries of its disc,
                            none of the guest (alpine has no glibc), no KERR
                            names a kvm
  sub_kvm_no_reboot         --no_reboot: reboot inside ends the kvm
  sub_kvm_persistent        --persistent on a kvm and a cnt, on copies in
                            bulk: the marker survives; without it a fresh
                            overlay; two refusals on an image in use
  sub_kvm_resources         ram= cpu= as nproc and MemTotal, ram=1G, none given
  sub_kvm_save_boot         save, then a kvm booted on the saved qcow2
  sub_kvmwifi               the sub_cntwifi of the kvm: wlan=1 and =2 give
                            wlan0 wlan1 on the air kvmwifi, made by the agent;
                            plug and unplug move a wlan between airs, a
                            kvm radio onto cntwifi too, an eth on an air and a
                            wlan on a lan are refused, no item named kvmwifi;
                            dump json, dump commands, the /topo of the canvas and
                            the capture socket of each air follow; two radios on
                            one air ping, the ping captured on the air, and
                            fails off it (nothing on the host); with
                            mac80211_hwsim, a cnt radio on that air pings the
                            kvm both ways, captured on the air
  sub_jumbo                 mtu 9000 in the machines: 8972 bytes uncut across
                            a lan, an a2b and a c2c, whole in a sniff
  sub_lan_wire              fifteen kinds of frames thrown in a lan (lldp,
                            lacp, 802.1x, a spanning tree, vlans, mpls, an ip
                            with a wrong checksum...) reach the other end
                            once, as they left, those for the mac of a port
                            too; a lan of two ends is a cable that loses no
                            machine, with a third it is a switch; 9000 macs,
                            8192 kept, said once; a loop of two lans with
                            stp=on: a broadcast seen once, a cut healed in 15
                            s; one of the two has a name of 40 characters
  sub_mac_addr              mac_addr= on a cnt and a kvm, read back, one that
                            begins by 00 too; all zero, multicast and wrong
                            ones refused
  sub_many_at_once          dozens of requests in flight on four connections,
                            thousands of them: each answered once, those on
                            names of one connection as a model says, dump
                            commands too; nothing left at the end
                            (MANY_SECS=40, MANY_SEED)
  sub_max_eth               32 interfaces on two cnt, all cabled and pinged,
                            33 refused naming the ceiling
  sub_nat_ipv6              the nat in ipv6, a host with none lent an address
                            on its lo (sudo): two machines have an address of
                            the /64 and reach each other, the router is the
                            loopback of the host, 5 MB each way, a datagram of
                            4000 bytes, closed ports, pings of 1452 bytes, a
                            published port by ::1, the dhcp of ipv6
  sub_nat_ipv6_dns          dhclient on a kvm behind a nat: the nameserver
                            of the nat, a name resolves; a global ipv6
                            by RA when the host has one (skips otherwise)
  sub_nat_tcp               the tcp of the nat: a closed port refused at
                            once, 200 connections open at one time, an
                            urgent byte each way, a request ended before its
                            answer, a reset of either end, 36000 connections
                            in a row, a datagram of 4000 bytes in fragments, a
                            closed udp port refused, its server back, a ping
                            of 1472 bytes to the address of the host, the
                            dhcp and its nameservers, the one of the host that
                            changes with its network, the ports
                            changed four times under a flow of one of them, a
                            published udp port and its two clients, a tcp one
                            with no server yet, 5 MB behind 10 Mbit/s and
                            100 ms in 12 s
  sub_page                  the canvas and webshark in a chromium with no
                            window (browser.py), by true presses of its mouse
                            and keyboard: the certificate, a wrong password,
                            two containers cabled and given addresses, the
                            gestures, Delete and Ctrl-Z, a shell and its tab,
                            a capture filtered and saved, a ping followed,
                            Reach, notes, History, PcapRec, one item of each
                            kind and its panel, the map, a lab edited, applied
                            and dropped, the first lab and a demo, two pages,
                            a finger, the net stopped and started; each looked
                            for on the server; no error in the console, no
                            resource refused. SKIP with no chromium. PAGE_STEPS
                            plays some of them, PAGE_SHOTS=<dir> keeps their
                            pictures, PAGE_COVER=<file> the functions of the
                            pages that never ran
  sub_neighbour             three nets side by side, two quiet with the same
                            names, a third one loud: the same names added and
                            deleted, the same tap and port asked, the net
                            stopped, started, its programs killed; nothing of
                            the quiet ones is renewed, gone nor silent; a net
                            whose name is the start of another starts beside
                            it; skipped in a toy and without sudo
  sub_close_names           nets named tisubcn, tisubcn2 and tisubcn_1 on one
                            machine: the short one starts, erases and stops
                            without a touch to the two others
  sub_wear                  the wear of a long run: the same round played 16
                            times on two nets, an item of each kind made, used
                            and deleted; no daemon keeps a descriptor, a
                            thread, a child, a file or memory of each round;
                            WEAR_ALL=1 prints every count
  sub_page_monkey           the canvas under a hurried user (browser.py): first
                            what crosses, a lan at its first cable, one with no
                            cable deleted, a place that the page alone has, an
                            item deleted under the mouse, held by it, its cable half
                            drawn, Delete twice and one undo, a place given
                            while Tidy moves the items, a name given again, a
                            nat alone undone, a webshark closed before it is
                            there, three starts of one, an item pressed while
                            another page places it, dragged with the canvas in
                            a selection, its release lost, a terminal closed as
                            it writes; two pages that drag, cable, note and delete
                            the same item at the same instant, a page frozen
                            while the net changes, then awake; a page gone with
                            a console and a webshark open, no thread nor
                            program left of it; then
                            PAGE_MONKEY_SECS=60 of gestures at random on two
                            pages while the command line adds, plugs and
                            deletes: after each burst every page holds what
                            the server has, and shows what the other shows,
                            colours, marks, notes; no error in the console. A
                            failure gives the seed, the last gestures and each
                            place the item named had on each page,
                            PAGE_MONKEY_SEED=<seed> plays the same choices.
                            SKIP with no chromium
  sub_phy                   add phy with --macvlan and absorbed, on the spare
                            interfaces TESTITALL_PHY and TESTITALL_PHY_ABSORB,
                            then on two veths, whose far end is pinged; the macvlan
                            has the mac of its guest across an a2b, has no c2c
                            beside it, and
                            sniffed and not stays a macvlan in dump commands,
                            the absorbed one is back with its mac, up if it was
  sub_player                random requests of every kind on five names,
                            alone or two at once, the topology compared to a
                            model after each; the shortest list that fails
                            is printed (PLAYER_SECS=30, PLAYER_SEED)
  sub_plug_busy             the plugs of every side of an a2b and of an lte
                            thrown at once, then their unplugs: each waits
                            for the one in flight on its item, all ok, dump
                            commands follows, no KERR of a refusal
  sub_position_readback     cnf x= y= and angle= replayed to a topology
                            subscriber, forgotten after del
  sub_lans_at_once          del all of 40 containers on one lan, then each on
                            its own, both times told, no lan left, the names
                            taken again; a lan deleted and wanted again at once
  sub_item_note             cnf note= replayed to a topology subscriber with
                            spaces, accents and quotes, set back by its dump
                            commands line; too long, a control character, a
                            line dump commands cannot hold and a missing item
                            refused; POST /ctl/note; note= removes, del forgets,
                            an item made at once under its name has none
  sub_rpc                   rpc: a verbatim tap_add and del_name; an
                            unknown fctident and a non-json refused; eleven
                            wrong messages, each refused with its fault
  sub_capture_sock          the socket of a capture read byte by byte under an
                            iperf3: two subscribers, the second late, whole
                            records, the same; a third that does not read costs
                            them nothing; nobody there, no cpu
  sub_sniff_modes           sniff --line, --dump, --count read; --pcap, a whole
                            capture file, with a filter, with none, and its
                            capture stopped
  sub_targz_image           a cnt image left as <image>.tar.gz in bulk,
                            packed from a running cnt: extracted once into
                            <image>_targz mounted read only, a second add without
                            extraction, --persistent refused on both names,
                            dump images kinds, a directory of the plain name
                            first, a stale .tmp erased, two adds at once on
                            one extraction, a corrupt tar.gz refused naming
                            its log, a missing image named in both forms
  sub_snf_cut               the captures of the two ends of a cable under a
                            tcp in large segments, bare then in each tunnel
                            the kernel has: the same frames, none over the
                            mtu, every checksum right, outer and inner
  sub_snf_corner            a sniff filter that matches and one that does
                            not, two sniffers on the two ends of one wire,
                            32 lans deleted at once beside a capture
  sub_systemd_image         trixie_systemd (TESTITALL_SYSTEMD) with the
                            CLOONIX_WITH_SYSTEMD=1 opt-in: pid 1 is systemd,
                            running/degraded, scp, a service; without it
                            pid 1 is cloonixsbininit
  sub_teardown_order        a cnt and a kvm sniffed, an a2b, a nat, a tap
                            sniffed too, deleted, a cnt unplugged, each the
                            last cable of its lans; a sniffed eth unplugged
                            or deleted right behind its plug leaves neither
                            a port nor a capture
  sub_trace_events          trace box, nspace, json_cli, kvm see the
                            creations; trace probe finds the pipe whole
  sub_twonets_samename      the same names on the net and its peer at once:
                            eth0 and wlan0 macs differ, an access point and a
                            station of the same names join on each net at
                            the same time (the radios with mac80211_hwsim)
  sub_userns_container      a root-owned image runs privileged, a user-owned
                            one in a user namespace
  sub_web_ctl               /ctl/add-cnt add-lan add-edge del-edge del-node
                            add-sat add-lte rma topo commands as the browser
                            sends them; the lans with no plug on /topo of
                            two browsers, del-lan, 64 of 63 chars sent whole,
                            a 65th refused with its KERR
  sub_webshark_wifi         webshark on a written pcap of 802.11 frames, no
                            radio: link type 127 to the page, the decoding
                            of beacon, joins, EAPOL, encrypted data, ARP and
                            ICMP, the labels of the tree, the filters eapol,
                            ip and the one of the button Data only
  sub_webshark_voip         webshark on a written pcap of a SIP call: SIP over
                            udp, the SDP of the INVITE and its 200 setting
                            up the RTP and RTCP streams, the voice decoded as
                            G.711, a DTMF key as an RTP event, a sender
                            report, the labels of the tree and the filters
                            of the asterisk toy
  sub_webshark_toys         webshark on a written pcap of one frame per
                            protocol the toy demos show (frr, bird,
                            strongswan, asterisk, ovs, suricata): the
                            protocol and info of each, two trees, the
                            filters of the chapter on the web canvas
  sub_webshark_proto        webshark on a written pcap of LLDP, PTP over
                            ethernet and udp, SCTP: the protocol of each, the
                            TLVs of an LLDPDU, a Follow_Up and an Announce,
                            a DATA and a SACK with its gap, the filters the
                            housekeeping and transport toys name; the end of
                            the capture told
  sub_webshark_confined     what a webshark can reach: NoNewPrivs, the Save of
                            the page written by the gui server, 5 paths
                            refused, no file written by webshark; a script in
                            its place refused by landlock on the home, on
                            /tmp, on the programs of the host, on tcp, on the
                            other processes, and free to do all when not
                            confined
  sub_web_items             every other /ctl route of the canvas by its effect:
                            add-tap add-nat add-a2b add-c2c, cnf-a2b on a
                            ping, snf with webshark start stop, an snf off
                            closing a running webshark,
                            position poseth, add-vm reboot-vm save-vm,
                            add-phy; then -s, --cfg
  sub_web_play              the demo panel: /files/list of the demos, of a
                            missing directory 404, of a quote 400; /files/get
                            of a demo, of a directory 404; /play refusals,
                            each a [KO, a [DONE ok=0 ko=1] and a KERR;
                            cloonix/cnt.py played to [DONE ok=1 ko=0];
                            cloonix/a2b.py stopped by /ctl/rma, nothing left,
                            no KERR of its exit; a lab.yml dropped: said,
                            made with its tests, saved, 4 refused; a lab of
                            the list taken
  sub_web_rec               the record panel: an eth recorded while it pings,
                            its packets counted as they come, the pcap got by
                            /files/get of as many records; a second start, a
                            directory going up, no interface, a name with a
                            slash, an unknown message: each an error and a
                            KERR; sniff=off of the eth recorded, a 409; two
                            nets that record a machine of the same name at
                            once: no file is of both
  sub_web_refusals          401, 403 on origin, on a /ctl sent by another
                            site and on .., 400, 404 of the web,
                            400 of a name with a backslash, a control
                            character or a leading dot, 431 of a header with
                            no end, a body over its bound, a console of the
                            peer net; a KERR each but the 401; six logins
                            that are none, sixteen requests of the canvas
                            malformed; the password
                            of the net on the command line of no process
  sub_web_saturation        the web port past its bounds: 80 requests at
                            once, 64 /topo and /images then a close frame, a
                            ping cut in two tls records, a frame of 2^63
                            bytes, a /topo reading nothing cut after 5 s
                            while the beats go on, the 30 s of a header and
                            of a body, 128 web and 256 doors connections
                            then the 20 s of proxymous, a webshark of the
                            gui server through its relay, 32 websharks then
                            a 503, no zombie, watchdog nor descriptor left
                            in a console; a KERR for each bound
  sub_webshark_saturation   a webshark of the test past its bounds: 8
                            clients then a 503, pings, frames of 2^40, 65528
                            and 65527 bytes, 7 bad commands, http, 7 bad
                            headers, 23000 rows in order among bad filters,
                            30 filters in a burst and from 4 clients at
                            once, a client behind then served again with the
                            count of its lost rows, one cut after 30 s, the
                            stop at 500000 frames; 60 clients that join while
                            frames come, each row once and in order; pages
                            that filter, save, come and leave for 12 s, each
                            with the rows of its filter once; a stop told to
                            all, the frames before an end all shown; a KERR for
                            each bound
  sub_topo_large            a topology over one doorways frame, 26 containers
                            with a long vmount=: dump json, topo, drawing and
                            commands whole, a browser too; the memory of the
                            kernel an a2b takes; 998 items, one more refused
  sub_web_ws_topo           the /topo and /images websockets: first frame is
                            the snapshot; the place of a bt in a net of bt
                            only; the rates at 0 with no traffic; the picture
                            of the net, an svg that names each item
  sub_newcomer              what one who arrives is told while things change,
                            against one that was there and against the net: the
                            agent of a cnt lost then back, a place given to an
                            item deleted and made again, pages that come during
                            8 s of add, plug, cnf and del by 3 clients; readers
                            that come and go on a capture under a numbered
                            ping, sniff off and on among them, two cli sniff
                            with every frame; a record as that of a page gone
                            ends; 3 starts of one webshark at once; ssh
                            consoles that print and exit, pages that come to a
                            console as it prints

What testitall.py, testbigflows.py and testfailures.py do is not done again
here.

## count -- what no test runs

`COUNT=1 ./doitall.sh` of build_tools/vmbuild builds a bundle and toys that
count the lines of their C (gcov) and of their client (sys.monitoring) that
run; `./top_baked.sh` plays them and gives the counters back in
`top_baked.tar.gz`, with `cloonix-count.tar.xz`, the notes of the compiler:

    GCOV=gcov-14 ./count/count_report.py /tmp/never ~/top_baked.tar.gz

prints the share that ran of each program and of each module of the client;
`/tmp/never/<program>.txt` has the functions never entered and the lines never
run. `gcc` is the compiler of that build, `count.h` goes in every file: the
counters are in /dev/shm/cloonix_count, written each second and at the end of a
program. The agents in the guests, what cloonix-box does once in a container and
the engine of webshark are not counted, a cloonix-kvm has no jail. Slower: its
speeds are no measure, `deliver.sh` refuses it.

## testbigflows.py -- every flow path above its limit

    ./fresh_nets.sh ./testbigflows.py nemo mito

Needs the image flow_trixie (vm_create/cnt_kvm_demo/cnt_flow_trixie.sh:
iperf3, trafgen, hping3, socat). Four flow_trixie on one lan, one on mito.
The generators: iperf3 -P 4 for tcp, iperf3 -u -b 0 for udp with no brake,
trafgen for 64-byte frames at the packet rate of the machine. The scenarios:
the lan alone (tcp, udp, pps); a sniff read under both floods (delivered
and missing counted from the packet numbers, the lan rate kept); a sniff
whose client never reads under the floods (the lan rate kept, dump commands and
ssh answer, doorways and server memory bounded, a fresh sniff after, no snf
left); four sniffs at once; 128 MB by scp under the floods and a sniff; the
c2c under tcp, udp and pps floods then still peered and back to half its
tcp rate; an a2b at rate=100 kB/s and at delay=500 ms under a 50 Mbit/s udp
flood; the nat under a udp flood then tcp still crossing; ssh stdin and
stdout streams of 128 MB under the floods; two kvm (one sniffed, one not) with
tcp, udp, a sniff on the kvm port, scp and ssh over the virtio serial under
load; the c2c with 8 tcp streams each way at once, udp each way, frames
each way; the a2b with loss, silentms and rate each way under floods; the
nat from a kvm on dhcp, tcp and udp both ways including the host into a
published port; the tap both ways (iperf3 and sudo on the host); then a
storm of all of it at once for TESTBIGFLOWS_LONG seconds (180) with scp
and ssh round trips in a loop, memory watched throughout, every path pinged
after; the rss of every daemon before and after. Figures are printed; the
failures are health. The maximum of each device is searched, 64-byte
frames paced by a tbf on the sender (sudo modprobe sch_tbf on the host),
and kept as MAX lines in /tmp/testbigflows_max_<net>.txt. Also run by top_testitall.sh as its seventh phase; about
25 minutes. Not covered: phy, and the browser hop of webshark.

`TESTBIGFLOWS_ONLY="lan|tap to"` plays the setup and the scenarios whose name
begins so.

Under each maximum the *why* line is of `flowprof.py`: the cpu of every process
and thread while it was measured, then the counters of the items on the path,
an a2b, a c2c, a nat, an snf, a kvm, proxymous and doorways: the frames a read
and a write carry, what was refused, where the time of a thread went. By hand,
with a flow running:

    ./flowprof.py 10                    the cpu and the counters over 10 s

## leftovers.py -- what a test left on the machine

    ./leftovers.py FILE "<step>" nemo mito

`steps.sh` calls it after each step: a net with no item left has no process of
an item, no namespace, mount, cgroup, port nor bridge of one, no zombie. The
step that leaves one for 10 s is failed, `LEFTOVER of <step>`; more
descriptors, threads or memory in a program that lived on, items not deleted,
sockets, host interfaces are a `WARNING leftover of <step>`. All of them are
listed at the end of the run.

## points.py -- what each program did, by name

    ./points.py                         since the start of each program
    ./points.py 10                      over 10 s

The test points of the programs of every net here, bundle or toys: each
timer, channel and message of a loop, each request from its arrival to its
ok, the steps of a container, how many times, the mean, the sum, the
longest. `steps.sh` starts it with the first step and `steps_times` ends it:
the table TEST POINTS of the run, the ten dearest of each program, the ten
longest that held a loop, the ten longest waits, each with its step, the
commands as their user feels them, the memory of each program at the end;
all of it and the size of each file of the bundle in
`/tmp/points_<suite>.txt`; against `~/.cache/cloonix/points_<suite>.hist`, a
mean `DEARER`, a program `BIGGER`, a file `GROWN`. The part *Test points* of
the developer book, in *The switching binaries*, says how to add one.

## testfailures.py -- things going wrong on purpose

    ./fresh_nets.sh ./testfailures.py nemo mito

The contract: a fault is refused or reported with a reason, nothing hangs,
no ghost is left, the rest of the net keeps working, the same name can be
created again. A hundred and fifty refusals of bad input, each with the exit code of
who refused, words of its fault and a KERR when the server refused, dump
topo unmoved, a kvm with every cpu of the host taken; garbage
on the doors port, each shape a KERR of doorways; kill -9 of the snf of a sniff,
the a2b, the nat, the c2c on each side, the cloonix-kvm of
a kvm, the init of a cnt, each followed by a KERR naming it, the object
back or gone, no process left, a re-add; the socket of a running
capture removed (sudo), another snf in its place, the sniff capturing again; clients
killed mid scp, ssh and sniff with the fds of doorways and proxymous back;
100 connections held on the doors port and on the web port, oversized and
random requests, each refusal but the 401 a KERR of the gui server, then a
wrong password refused, 401; the agent killed inside a kvm and a cnt, its port to
the host held 40 s by another program in the kvm: launched again; an interface
flapped, a reboot from inside; the image chowned to root (sudo) and
repaired; a full net, captures running, stopped twice at once: one stop,
both answered alike, no ERROR, no process, namespace or mount left, then
restarted, its page timed: when the web port accepts, serves the page and
the first frame of /topo. Also run by top_testitall.sh as its sixth phase.

## load.py -- the suites with no cpu left

    ./load.py fido; ./sub_kvm_disks.py nemo mito; cloonix stop fido

A net of its own takes every cpu of the machine: pairs of containers that
flood each other by iperf3 through a lan or an a2b, and a container a cpu that
only counts. Phase 7.1 of top_testitall.sh plays there the subs of
`subs_load`, for `LOADED_SECS` (1500) at most; in the long run of baked.sh it
is in kvm1, beside the storms of the three others, the host full too. A sub
that fails there says `STEP FAILED: 7.1 <sub>, no cpu left` and is played
again once the load is gone: only its second failure is one of the run.

## teststorm.py -- flows on a moving target

    ./fresh_nets.sh ./teststorm.py nemo mito
    TESTSTORM_SECS=600 TESTSTORM_SEED=4242 TESTSTORM_HANDS=8 ./teststorm.py nemo mito

Needs flow_trixie on both nets. Four flows that never stop -- an iperf3
client inside the guest, run again every 10 s until the time is up, counting
the runs that got through, the tcp ones 30 s at full speed then 30 s at 50
Mbit/s: tcp on the lan, udp at 100 Mbit/s on the same lan, tcp on a second lan
on not sniffed ports, tcp across the c2c -- and under them, for
TESTSTORM_SECS (240), several hands at once with no pause. The first throws
at random: a sniff read on any flowing port with a random filter, a sniff
never read, capture switched off and on under the not sniffed flow, one end
of a flow unplugged and plugged back, an a2b inserted under the udp flow with
delay, loss or rate, containers added on the flow lan and deleted later, a
tap and a nat added and deleted, the c2c deleted and rebuilt, one kvm booted
on the flow lan, the dumps, positions. The others (TESTSTORM_HANDS, one per
cpu, 2 to 6) each have items and lans of their own and do, in turn at random:
a burst of up to TESTSTORM_BURST (6) containers created, cabled and deleted at
once, a chain through an a2b under a ping flood, three to five items created
and deleted at once, cables pulled and put back, clients by dozens
(`many_clients.py`: one process with the client loaded, a fork per request).
`outside.py` is the internet of the tests, put by baked.sh in the kvm of a
bundle: two addresses that answer, a nameserver, a page. No test looks further.
Every ten throws: dump commands within 10 s, the rss of
every daemon bounded, the snf count bounded, every lan of ftopo a bridge
with ports; a trace json_cli subscriber lives through it all. After: every
flow reports its runs (half got through at least), every path pings with no
loss, tcp on each at half its pre-storm rate at least (the best of three, not
judged when the host takes a tenth of the cpus), fresh sniffs count on
a sniffed and a not sniffed port, no snf, process or bridge left for what was
deleted, ftopo holds the standing topology only, rss bounded, both nets
erased; the `STORM` lines tell how many items were made and what each
gesture took, median, 99 % and worst. The seed is printed, so a failing run
repeats; on a failure the last fifteen throws and the last commands are
printed and the nets are left as they are. Also run by top_testitall.sh as
its eighth phase.

## The checkers

Each answers one question and exits non-zero when the answer is no. None needs
a running net:

    ./check_docs.sh          does every cloonix-* named in the docs exist?
    ./check_doc_words.sh     does every line of the docs carry a fact?
    ./check_cli.py           is the command spelled as the client reads it?
    ./check_coherence.py     is every kind of item handled in every layer?
    ./check_doc_cli.py       does the client take every cli line of the docs?
    ./check_site.py          are the links, the figures and the svgs all there?
    ./check_wire.sh          do the C and the python agree on the wire?
    ./check_kerr.py          does every path off the normal one log a KERR?
    ./check_dissectors.py    does the webshark know every message of the sat and the lte?
    ./check_demos.py         does each demo follow the rules that its source shows?
    ./check_untar.py         does the server extract an image as tar does, and refuse a damaged one?
    ./check_nat_lan.py       does the dhcp of a nat give each machine its address, and nobody the one of another?
    ./deadcode.sh            what does the linker throw away?
    ./check_io.sh            does each opener of lib_io_clownix open, carry and refuse?
    ./check_nas.py           does Open5GS read every NAS message of the lte?
    ./fuzz/fuzz.sh [secs] [target...]
                             does a parser of outside input survive garbage?
    ./fuzz/suites_san.sh address|thread <command...>
                             do the daemons read, write and share only their own memory under a suite?
    node ./check_canvas.js   does the canvas draw, save its picture and rest, does webshark filter?
    ./check_get.py           does cloonix get survive a cut, a wrong sha256, a poor site?
    ./check_oci.py           does an image of docker become the root of a container, whole?
    ./check_public_repo.py   does a container for the site name the public repository, and change in nothing else?
    ./check_apply.py         does a lab.yml become the right commands, and each mistake its line?
    ./check_packages.py      does the bundle go whole in the .deb, the .rpm, the arch and the alpine package?
    ./check_install.py       does install_cloonfs keep what is of the user, and refuse under a net that runs?
    ./check_host_check.py    does cloonix check name each missing thing and its repair?
    ./check_box.py           does cloonix-box hide, hold, refuse and end as it says?
    ./check_disk.py          does cloonix-kvm keep a disk whole, and find its linux?
    ./check_kvm.py           does cloonix-kvm start, save and reset, and hold who got hold of it?

Down to `check_demos.py` they run on a checkout and nothing else.
`deadcode.sh` builds every daemon, so it needs what a build needs.
`check_nas.py` runs the selftests of the lte and of the nr, an installed
cloonix and ~/cloonix-debug.tar.gz needed, and gives every NAS message of
their captures, but those ciphered by EEA2, to the decoder of Open5GS: *open5gs_nas.sh* clones Open5GS at its
tag into ~/open5gs and builds *nas_check* there from *nas_check.c*, once,
with git, gcc and the headers of talloc (libtalloc-dev); nothing of it goes
into /usr/libexec/cloonix. The decoder reads the structure of each message
and of the ESM container of each attach, not the values of its fields.
`check_canvas.js` runs the scripts of the canvas in
node, a 2d context that records what is drawn: a cut cable dashed and red, the
picture of the net, an svg framed on its items, each named, every name escaped,
the view put back; what an empty net says, a finger as the mouse; one frame asked
for the leds of 60 eths, none once the layout rests; then the script of the page
of webshark: a / typed in a box stays in it, a filter refused leaves the rows
and its reason, a page whose capture is made again shows the new one alone. *check_get.py* serves a site of its own to *cloonix get*, *check_oci.py*
a registry of docker, by *oci_lab.py*;
*check_install.py* installs small bundles one over the other, by sudo, in mounts and processes of its own;
*check_host_check.py* shows *cloonix check* machines lacking one thing each; *check_box.py* builds
*cloonix-box* alone and makes boxes with it as the user who runs it, on a root whose links
aim at the host. *check_disk.py* builds the disks of *cloonix-kvm* alone, *disk_check.c*: a host
with no room left, one that stops, a disk in use, what a guest gives back, copies made
while four threads write, compressed clusters read by three, and the menus of the distributions on images made by mkfs.ext4,
of systemd-boot on a vfat of 12, 16 and 32 bits, by mkfs.vfat and mcopy or by itself, an ext2, links, the
partitions of a dos table and of a gpt; and an image given by
somebody who names a file of the user under it, tables larger than the memory, or a tree of
extents with no end. *check_kvm.py*
builds the whole of *cloonix-kvm* with *kvm_fake.c*, that plays */dev/kvm*, vhost, the tap
and a guest of a few lines: its disk, its orders, its counters, a copy where no room is
left, a reset by each of its ways, the calls that the libc of alpine makes; its screen, that the
guest draws as linux does and *vnc.py* looks at as the page does: each kind of tile, a pointer, the
keys, the mouse, four pages at once, one that is no page; then in its place
what a thief would try, a key of the user to read or to change, a socket, another process,
before and after the reset.

`check_tree.sh` is phase 2 of the two suites: the three books built first,
since their build writes `doc/gen`, the pages made from the demo lists and
their docstrings, then all of these but `deadcode.sh`, `check_nas.py` and the
two of `fuzz/`, whose targets are compiled only; `check_canvas.js` where node is. A
checkout cleaned by `allclean` has no `doc/gen`, and a checker run before
the build would not read those pages.

Each carries the failure that produced it in its own header. In short:

`check_docs.sh` reads every `cloonix-*` name out of `httpdoc/xdoc_dev` and
`httpdoc/xdoc_user` and checks it against what `layout_cloonfs` copies into
`cloonfs/bin`. Exceptions go in `check_docs_known.txt`.

`check_doc_words.sh` reads `httpdoc`, the three books included, for two
lists of words: judgement, which tells the reader what to think of a fact,
and filler, which removing changes nothing. The rule it enforces is the one
`httpdoc/README.md` states. A line that names a banned word so as to ban it
goes in `check_doc_words_allow.txt`.

`check_doc_cli.py` loads `cloonix/cloonix_client.py` as a module and gives every
`cloonix cli <net> ...` line of httpdoc and the three books to its own
`expand` and `to_json`, with the nets of `cloonix_config.py`: a verb, a
keyword or a count of arguments the client refuses is a doc out of step
with the code. A line holding a `<placeholder>` is checked up to its verb.
The refusals the docs show on purpose are listed in its SHOWN_REFUSED.

`check_dissectors.py` compares each enum of `packet-sat.c` and
`packet-lte.c` of the webshark with the enum of the same first name in
`sat.h` and `lte.h`, the kinds of record, the links, the verdicts, the
signalling and the S1 messages, and checks that every EMM and ESM message
`lte_nas.c` defines is named in the dissector: a message added to the sat
or the lte and not to its dissector shows as unknown in the webshark.

`check_site.py` checks the local links and images of `httpdoc/*.html`
(`downloads/` is filled on the server, `build-*` only once built), and for
each book that every figure an rst names exists, that every svg parses as
xml and that no svg of `svg/` is left shown by no page. Each page has a title
and a description of its own, and what a link to it shows on a forum, `og:`.
The exercises of `demos/labs` are all in `learn.html`, and the pages say how many.

`check_cli.py` reads VERBS, CLI_VERBS and the completion tables out of
`cloonix/cloonix_client.py` itself, so the grammar is written in one place and this
cannot approve a word the client refuses. It checks two things. First, a brace
closing after the verb instead of after the variable, the net and the verb
inside one `${...}`, which `bash -n` accepts and which dies at run time with
`bad substitution`. Second, a word of the command that is no more: `lst`,
`kil`, `add snf`, a verb of cli standing at the top level. It follows
`${CLOONIX}` as well as the literal word, and leaves the prose alone.

`check_coherence.py` holds the kinds of item -- kvm, cnt, tap, nat, a2b,
sat, lte, nr, bt, c2c, phy, and the lan and the air a plug makes -- against every
layer that must know each of them: the words of an interface the client
reads and the server refuses as the name of a lan or an air (the C of
`cfg_name_is_iface()` compiled alone with cc and asked the same words as
`is_iface`), `cfg_name_is_in_use()`, the del and the sniff of the server
and what each says of a name it does not find, the add line of every kind
in dump commands and the phy named by its item there, the usage, the
completion and the user book of every add and of every key of cnf, the
dump and trace kinds of the client and of the tab, the `/ctl/` of the gui
server that adds each kind and reaches its settings, testitall.py or a
sub, the soak and a demo of `demos/cloonix` making each kind; and every
specialised toy of `toy_targz` named wherever the toys are listed and
played by `top_testitalltoy.sh`.

`check_wire.sh` compares the constants in `glob_wire.h` against the copies in
`cloonix/cloonix_client.py`, which is a standalone python client and cannot include a C
header. Run it after any change to `glob_wire.h`; `wire_baseline.txt` is what
it compares against.

`check_untar.py` compiles `untar.c` and `gz.c` of the main server with the
sanitizers and gives them archives of every format, whole, cut and damaged;
with an image as argument, its tree is compared with that of tar.

`deadcode.sh` builds every binary with one section per function and
`--gc-sections`, at `-O0 -fno-inline` so an inlined function is not mistaken
for a dead one, and prints what the linker discarded: the binary's own dead
functions, then the library functions that every binary linking the library
drops. Anything listed is unreachable from main. The agent counts only what
is dead in both its kvm and its cnt build, `cxp_wire.c` only what both cxp
binaries drop; the functions the headers of `glob_include` define, a copy in
every object, are left out. It leaves the tree clean and deletes nothing
itself. It lists nothing today.

`check_io.sh` builds `io_check.c` with the sources of `lib_io_clownix`
listed by its Makefile, by gcc alone in a temporary directory (the test
kvm has no make), and runs it: every opener of the library, string, sig and
traffic, servers and clients, their refusals, in a loop of its own, each step to
be seen once, the lines of the library read from its log socket. A second watch
of an fd is refused, the first one still working after it.
hmac_cipher.c, the one user of openssl, has a stub there (the test kvm
has no openssl headers). Without gcc, it says so and is skipped.
Then `rest_check.c`: the loop at rest sleeps until its next timer and loses
nothing by it, timers, events, a signal, a paused channel, the channels of a
parent whose child deleted its own; epoll told of a channel only when it
changes. It judges delays, so it is given a second try. `hangup_check.c`:
fifty streams whose writer closes while the reader is paused by its flow
control, the last bytes still in the socket; each is read whole before its
end is told. `agent_check.c`: the agent of a kvm with radios between
a kernel and a host played by two sockets: pings, a flow out, a flow in, each
frame once and in order, each status back, one that the kernel refuses for
40 ms too, the flow out by several frames a write. `fair_check.c`: eight threads connect and
leave without end at one socket of a loop, a quiet channel beside is served
within a second. `exec_check.c`: a kvm that resets execs its program
again from one of its threads; the functions of `suid_power.c` that look at its
pid must never take that moment for its death. `clone_check.c`: a child of the
server that ends after its daemon() is no fault, those launched after it give
their status. `delay_check.c`: the scheduler of an a2b, its turns played in a random order on
a clock of their own, 300 times two directions of three queues, delay, jitter, loss, rate,
qsize, silentms, framems, damams and reorder changed while frames wait: each
frame, alone or in a large segment, comes out once, whole, in the order of its
queue, not before its delay nor over a turn after it, or is counted as
dropped. It prints its seed: `delay_check 300 <seed>` plays the same again.
`links_check.c`, in a namespace of a user: a gateway hears of its plug, and of
a plug it may have missed when the kernel had too many links to tell. First of
all, every callback of the loop is read: one that answers 0 whatever it read
is left aside 5 ms at each eleventh event. The others have a subject each:
`pcap_fan_check.c` a capture and its receivers, `nonblock_check.c` the write
queue of the agent, `watchq_check.c` *watch_tx_queued*, `nlbatch_check.c` the
netlink batch of the radios, `airlink_check.c` the records of the air link,
`math_check.c` *small_math.c* against the libm, `topo_check.c` the topology sent
to the canvas, read back.

`fuzz/fuzz.sh` builds lib_io_clownix, lib_rpc_clownix and glob_include
in /tmp/cloonix_fuzz with clang, ASan and UBSan, then gives each target
of libFuzzer `secs` seconds (60 by default), all of them or those named; it
needs clang and libclang-rt-<version>-dev, and writes nothing in the tree.
Each target is one parser of what comes from outside a daemon, fed by a
`fuzz_<target>.c`: *doors*, the frames of doorways (a first byte of 0x80 or
more signs them); *string* and the sig channels of *rx_process.c*, cut
across reads, none lost; *c2c*, the datagrams of a peer, and frames cut and
put back over any path; *rpc*, *doors_io_basic_decoder* then *doors_json_decoder*;
*agent*, the frames of a guest agent, *rx_pktbuf.c*; *pcapf*, a capture
filter and a frame; *cxp*, the frames of cloonix-cxp-srv; *lte*, *nr* and
*sat*, a cnf line, or frames of the machines behind them, then a few ticks;
*a2b*, a profile; *nat*, the frames of a machine
and the packets of the inner tcp of a nat; *image*, the disk of a kvm: its
qcow2, compressed clusters included, its ext4 or its vfat, its *grub.cfg*, its kernel, a
write, a save read again; *big*, the large segments of
the taps, *tap_big.c*, of tcp and of udp: joined then cut again the frames are the same byte for
byte. *regex*, the expressions of *matches* in a filter of webshark.
*web*, the gui server: a request of a browser, a topology of the
server, the frames of a websocket; *virtio*, the devices of a kvm driven by a
guest that lies: its rings, its commands to the display, its requests to the
disk, what it says to the ports of its agent, and the page of vnc; *race*, the same while
another cpu of the guest changes the rings and the data; *pci*, the bus of a kvm, the
windows of its devices moved anywhere, its serial line, its power, by accesses of 1 to 8
bytes. Its first corpus is its
`seed_<target>/`, the cnf lines of the docs and the demos for the lte, the nr
and the sat. A find leaves `/tmp/cloonix_fuzz/crash_<target>_*`, the input
that replays it given to the target, and `fuzz_<target>.log`; exit 1 then.

`fuzz/suites_san.sh` plays a suite, a storm, any command, with every daemon
compiled with ASan and UBSan, or TSan: compiled in /tmp/cloonix_san, put by
sudo in the place of the installed ones, which come back at the end. Exit 1
when the command failed or a daemon wrote a report in
`/tmp/cloonix_san/reports`.

## soak.py — random create and destroy until something breaks

    ./soak.py [net] [workers] [seed]
    ./soak.py nemo 4
    SOAK_PEER=mito ./soak.py nemo 4          # enables c2c, needs both nets
    SOAK_C2C=2 SOAK_PEER=mito ./soak.py nemo 8   # keep two c2c alive at once
    SOAK_ONLY=cnt,lan ./soak.py nemo 4       # one fault at a time
    SOAK_MAX_LIVE=50 ./soak.py nemo 8        # a bigger population

Several worker threads each pick an object kind by weight and act on it.
Objects get a random lifetime and a reaper retires them, so creation and
destruction are always interleaved. The pace shifts on its own between
bursts, a normal rhythm and long pauses. Ctrl-C stops the workers, deletes
everything, waits for it to go, and checks the machine is as clean as it
was found.

**Weights**, which are estimates and one table at the top of the file so
they can be argued with: `cnt` 20, `lan` 14, `snf` 6, `link` 3, `tap` 3, `nat` 3,
`a2b` 1, `sat` 1 (1 or 2 gateways, 1 to 3 terminals), `lte` 1 (1 or 2
pdns, 1 to 3 ues), `kvm` 1 (skipped without an image), `c2c` 1 (needs
`SOAK_PEER`). The sides of an a2b, a sat and an lte are cabled as the eths
of a guest are; `snf` turns the capture on or off on an interface of any
kind that has one, or on the satellite of a sat and the air of an lte;
`link` cuts or mends the cable of an eth of a cnt or a kvm.
`phy` is absent on purpose: it takes a real interface off the host.

## What the soak has shown

**A daemon keeps its listener.** In `ctrl_link.c` a second connection of the
main server replaces the first, with a warning.

**The record is not the process.** A process outlives its record whenever the
record is freed by a path that never reaches it. In `snf.c` the record lives
from the launch to the close of the control link, which the kernel does at the
end of the process however it ends: no search in /proc, no history to keep.

**Every refused request says why**: `check_kerr.py` looks at each
`send_status_ko`. A condition said for the first time is often said too much:
read the digest, quieten by count, not in advance.

**Timing.** What each order waits for is a table of the developer book,
chapter *Conventions*.

**Traces.** Every KTRC goes into the recorder of its process, told as
`KERR ... TRACE` lines before a KERR, at a crash, at a failed test (the
runners send SIGURG to every recorder) or by `kill -URG <pid>`: the
developer book, *The recorder*.

## The other tools

    kerr_triage.py <syslog>...   the KERR lines folded by kind; --kinds <file> writes the
                                 kinds there, to compare with kerr_accepted.txt, those
                                 made on purpose by the suites
    demo_svg.py <demo.py>        the figure of a demo, drawn from its source
    demo_voice.py                the clips of the voice of the demos
    doc_speeds.py                the speeds of the books and of the site, from the figures
                                 of a run of testbigflows.py
    trace_tail.py                a trace kept in the background by a test

## clean_net.sh — what a run left of a net

    ./clean_net.sh nemo

It stops the net if it is running, kills leaked helper processes, unmounts
deepest-first and only then removes the tree. It refuses to delete anything if
a mount will not come free, and says what is holding it.

Run it between soak runs: debris from a previous run gets reported as this
run's fault otherwise.

## How to use these to find a bug

The method that worked, repeatedly:

  1. Find a place where something goes wrong and nothing is written.
  2. Add a KTRC there: it costs nothing until a fault, then its lines come
     before the KERR, or at the failure of the test.
  3. Run once. Count what went in against what came out.
  4. The gap names the branch.

The recorder and `KTRC_LIVE`, for a count over a whole run, are *The
recorder* of the developer book.

And the two habits that save the most time:

**Check the binary before the run.** `strings <binary> | grep "<marker>"`.
Several investigations were lost to a stale install.

**When a report and the code disagree, suspect the report.** A good share
of what these tools reported turned out to be the tools themselves --
a substring match, a check that ran before a wait instead of after, a
count taken while a teardown was still running. Every fault prints the
evidence it was based on for that reason.
