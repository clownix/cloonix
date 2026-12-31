=======================================
The autotest: the suites in four kvm
=======================================

.. container:: inshort l3

   **The work on it.** The non-regression in kvm: the deep run on trixie,
   the fast one on every distro, what the host needs, what comes back.
   **Read before:** :doc:`demo-rules`.

All of it is in *build_tools/vmbuild*. One script makes the machines, the others test on them what *doitall.sh* of that
directory leaves in *${HOME}*::

    builder_testqcow.sh  the machines kvm_autotest_<distro>.qcow2: listed, built when missing, erased
    baked.sh             trixie only, four kvm side by side, net oven: everything once,
                         BAKED_QUICK=1, or what that run leaves
    distro_baked.sh      the installation and a fast non-regression on every distro,
                         some 15 minutes each, two kvm, net nemo
    not_so_top_baked.sh  the quick run, that of every day, some 90 minutes: side by side
                         baked.sh quick and distro_baked.sh of the distros but trixie
    top_baked.sh         the quick run, then the long baked.sh, some 4 hours in all, with
                         nobody there

The suites run in each kvm as the user *user*, with the tests of *${HOME}/sources.tar.gz*, copied at the start: a tree
changed meanwhile changes nothing. Each script follows its runs to their end and brings back its tarballs.

.. image:: /svg/autotest.svg
   :align: center
   :width: 100%

::

    cd build_tools/vmbuild
    ./builder_testqcow.sh --list        the machines, in bulk or missing
    ./builder_testqcow.sh --create      the missing ones built
    ./doitall.sh quick                  the bundle, the toy and the special toy of the next quick run,
                                        no package: the distros then install the bundle
    ./not_so_top_baked.sh               the quick run: ~/not_so_top_baked.tar.gz, ~/not_so_top_baked.log
    ./doitall.sh                        the bundle, the packages made of it, the toy, every special toy
    ./top_baked.sh                      the chain in the background: ~/top_baked.tar.gz, ~/top_baked.log
    TOP_BAKED_GO_ON=1 ./top_baked.sh    the same, the long part whatever the quick one gave
    ./baked.sh                          the long run alone: ~/top_baked.tar.gz
    ./distro_baked.sh                   every distro whose machine is in bulk: ~/autotest.tar.gz
    ./distro_baked.sh rocky alpine
    ./deliver.sh                        after ./doitall.sh, all of it: the web site, ~/cloonix_site.tar.gz
    cloonix cli oven ssh kvm1 "tail -f /home/user/results_outputs.log"
    cloonix cli oven ssh kvm2 "tail -f /home/user/results_outputs.log"

The machines are made of the local mirror (:doc:`building`). *top_baked.sh*, *not_so_top_baked.sh*,
*baked.sh* and *distro_baked.sh* ask it first and stop at once, with the reason, when it does not answer: a disk not
plugged, a directory that apache may not read. *NO_REPO=1* before the command goes on without, with the machines of
bulk as they are: what a machine too old lacks is skipped. *doitall.sh* needs no mirror: when it does not answer, a
WARNING says so at the start, for the tests that follow, and the build goes on.

**Work goes by the quick run**: change, *doitall.sh quick*, *not_so_top_baked.sh*, read, correct, again. It plays
everything once but the long floods, the long storms and eleven of the twelve special toys, a toy each its turn.
*top_baked.sh* adds those, before a delivery or after a change of the toys. The distros are there for their kernels: a toy
is a user namespace, and each kernel allows other things in one. Six kvm ask for 38000 MB of memory available; with less,
rocky and leap only, the oldest kernels, once the four others are done.


The parts of a suite, shared by four kvm
========================================

*top_testitall.sh* and *top_testitalltoy.sh* are cut in parts, *TESTITALL_PARTS*, a list of names, each kvm of *baked.sh*
given its own (*parts_of*), all of them when it is empty::

    subs_first    1.1  the subs of debug/subs_first, the newest work, but
    radios        1.1  those of the sat, lte, nr, bt and map (radio_sub of steps.sh)
    demos_first   1.1  the demos of debug/demos_first
    specials      1.2  the special toys as delivered, TESTITALL_SPECIALS (the toy)
    docs          2    check_tree.sh
    items         3    testitall.py
    subs          4    every other sub
    demos         5    every other demo
    toy_demos     5    the demos of the special toys, on the bundle
    failures      6    testfailures.py
    fuzz          6.1  fuzz/fuzz.sh, ten seconds a target (the bundle, with clang)
    flows         7    testbigflows.py
    storm         8    teststorm.py

The quick run, *BAKED_QUICK=1*, some 75 minutes and its preparation::

    kvm1  6000 MB  bundle  subs_first docs flows storm              baked_quick_testitall
    kvm2  4000 MB  toy     all but toy_demos and fuzz, one special  baked_quick_testitalltoy
    kvm3  8000 MB  bundle  radios demos_first demos fuzz storm      baked_quick_demos
    kvm4  6000 MB  bundle  toy_demos items subs failures storm      baked_quick_items

The long run, what the quick one leaves, some 105 minutes::

    kvm1  6000 MB  bundle  flows storm                              baked_testitall
    kvm2  4000 MB  toy     flows storm                              baked_testitalltoy
    kvm3  4000 MB  toy     specials (one toy in two) storm          baked_toys1
    kvm4  4000 MB  toy     specials (the others) storm              baked_toys2

The demos of kvm3 and kvm4 play on three nets, *TESTITALL_DEMO_NETS*. Under 22600 MB of memory available, 17200 for the
long run, or 50000 MB of disk, the four kvm run two by two, a WARNING saying so: twice the time. So does the long run
under 12 cpus: its floods fill 4 cpus a kvm. The same line names the memory kept in huge pages, that no kvm takes.

**The maxima have the machine for themselves.** Before phase 7 a suite asks its turn in */home/user/flows_turn*
(*flows_turn* of *debug/steps.sh*), and the loop that follows the kvm grants it to one at a time (*flows_turns* of
*autotest_common.sh*). *testbigflows.py* gives the turn back before its endurance, everything at once, which gives no
figure (*maxima_over()*); once no kvm has maxima left, the endurances and the storms run together. The toy measures its
maxima first, while kvm1 plays its subs.

**A quick run** has short floods, *TESTITALL_QUICK=1* of *debug/steps.sh*: 8 seconds a flow, 90 for the long one, 10
minutes of storm; its maxima take 6 seconds as those of a long run and share its history (*flows_put*). The toy measures the
paths that its proxymous carries, *TESTBIGFLOWS_ONLY*.

**The player**, *sub_player.py*, throws dice against a model: add, plug, unplug, cnf, del of every kind on five names, one
request at a time or two at the same instant by two clients, a hundred throws a second. After each one the topology of the
server is that of the model, two requests at once being as the one then the other. A throw that fails is played again from
an empty net with fewer and fewer of those before it, and the shortest list is printed as commands to paste.
*PLAYER_SEED* repeats a run, *PLAYER_SECS* makes it last, *fuzz/suites_san.sh* plays it under the sanitizers::

    PLAYER_SECS=600 ./fuzz/suites_san.sh address ./sub_player.py nemo mito

**The pages**, *sub_page.py*, are opened in a chromium with no window, driven as a user does, by presses of its mouse and
its keyboard (*browser.py*, the DevTools protocol on a pipe, python alone). What is done on the page is looked for on the
server by the command line, and the other way round; an error of the console or a resource that the browser refuses fails
the step. It is skipped where no chromium is. A step alone, its pictures, the functions of the pages that never ran::

    PAGE_STEPS="login build" PAGE_SHOTS=/tmp PAGE_COVER=/tmp/cover.txt ./sub_page.py nemo mito

**The storm**, *teststorm.py*, is 2 to 6 threads at work on one net under its flows, with no pause: bursts of containers
created, cabled and deleted at once, chains through an a2b under a ping flood, items of every kind created and deleted at
once, cables pulled and put back, clients by dozens (*many_clients.py*). It prints how many items were made, what each
gesture took, the median and the worst, and how busy the cpus were.

**top_baked.sh** goes to the background at once and waits for a *doitall.sh* still building. It runs the quick run, *baked.sh*
on oven beside *distro_baked.sh* on nemo, then the long *baked.sh*, unless the quick one did not reach its end or left more than
*FAILED_MAX* (15) failed steps, one that fails in several machines counted once. *TOP_BAKED_GO_ON=1* runs it in every case. Each past
its hours (*QUICK_HOURS* 3, *DISTRO_HOURS* 4, *BAKED_HOURS_MAX* 12) is stopped by a SIGINT and packs what ran; one that ran no
suite and ended within an hour is tried once more. *kill -INT <its pid>*, the line it prints, stops it. It leaves one file,
*~/top_baked.tar.gz*: the tarballs of all that ran, its log, *~/cloonix_toys_build.log*, *~/cloonix_sizes.txt* and
*~/cloonix_baked_history* but its runs. *not_so_top_baked.sh* is the same with *BAKED_QUICK=1*, its file
*~/not_so_top_baked.tar.gz*. The quick tarballs, *baked_quick_\**, have a history of their own.


What is built for it
====================

*doitall.sh* of *build_tools/vmbuild* builds every specialised toy whatever the others did, the toy of an earlier build
removed first. The ones not built are named at its end and in the log of *top_baked.sh*: a failed step of the toy suite, not a
stop. *baked.sh* and *distro_baked.sh* launched by hand wait for a *doitall.sh* too, and leave the same *~/top_baked.tar.gz*
(*baked_chain.sh*). In one line::

    ./doitall.sh quick && ./not_so_top_baked.sh
    ./doitall.sh && ./top_baked.sh

*doitall.sh* leaves *~/sources.tar.gz*, the tree it built: the tests played are those of the bundle tested. With a target
named, it leaves the others as an earlier build made them; *top_baked.sh* warns of each one older than *~/sources.tar.gz*.

*doitall.sh quick* builds the special toy of the next quick run, the one whose last play is the oldest in
*~/cloonix_baked_history/special_toys.txt* (*special_next* of *baked_chain.sh*): twelve quick runs play the twelve.

What no test runs is counted by a build of its own, never delivered::

    COUNT=1 ./doitall.sh && ./top_baked.sh

*debug/count/count_report.py* reads the *top_baked.tar.gz* it gives: for each program and each module of the client the
functions never entered, the lines never run.

The size of the bundle and of each toy is kept in *~/cloonix_sizes.txt*: one grown past 10 % since the build before is a
WARNING.


The machines, made once
=======================

There is one machine per distro, *kvm_autotest_<distro>.qcow2*: trixie, alpine, arch, fedora45, resolute, rocky and leap;
*baked.sh* takes the trixie one. In *distro_baked.sh* cloonix is installed in kvm1 by the package of the distro,
*~/cloonix_packages/*, with no network: installed, removed, nothing of it left, installed again. One not there or refused
is a *PACKAGE KO* in the summary, and the bundle takes its place. *distro_baked.sh* takes the distros as its arguments, else every
distro whose machine is in bulk.

::

    ./builder_testqcow.sh --list                each machine: its size and date, or missing
                                                and whether its base <distro>.qcow2 is in bulk
    ./builder_testqcow.sh --create              every machine missing or old, its base first when missing
    ./builder_testqcow.sh --create rocky leap   those, when missing
    ./builder_testqcow.sh --erase rocky         erased; no distro named, every one

A machine is *old* when what the tests ask of one has changed since: a number in the script, *holds()*, not the same in
*.kvm_autotest_<distro>.holds* of bulk. *--create* makes an old one again and leaves the others: *--erase* those first;
*top_baked.sh* does it for trixie, and goes on with the old one when that fails. Each is built as
*kvm_autotest_<distro>_build.qcow2*, renamed at its end, so that a build stopped leaves nothing that could pass for a machine. The
first failure stops it, its log in */tmp/builder_testqcow-<uid>/<distro>.log*. The bases that bulk lacks are built first, by
*vm_create/cnt_kvm/doitall.sh --wait --kvm* (*/var/log/doitall_cnt_kvm.log*).

*builder_testqcow.sh* boots the base on nemo with a nat to the mirror and writes into it what the suites ask: *common_setup* for
all, *<distro>_install* the package command, *<distro>_setup* what its init and its syslog need::

    python3 gcc, a libc-dev, sudo       the client and the tests, check_wire.sh
    chromium, nodejs, python3-sphinx,   trixie alone: the pages in a browser, the canvas in node,
    libssl-dev, clang                   the books, the fuzz; without one its tests are skipped
    newuidmap (uidmap, shadow...)       the second uid mapping of the toy
    rsyslog                             /var/log/syslog, read by demo_test.py: Debian's
                                        writes it, elsewhere rsyslog.d adds the file, 0644,
                                        and journald forwards where rsyslog reads /dev/log;
                                        arch has no rsyslog, syslog-ng writes the file
    sysctl.d/60-autotest-userns.conf    on ubuntu, the user namespaces AppArmor closes
                                        opened for the toy
    user                                created when the base has none
    /etc/sudoers.d/user                 passwordless sudo, clean_net.sh and the tap check use it
    /etc/subuid /etc/subgid             user:100000:65536
    linger for user                     user@<uid> and its bus, with no login (systemd)
    kvm, vhost-net, tun                 mode 0666, the nested kvm: udev rules, or a local.d
                                        script on alpine (openrc, mdev)
    /etc/hosts                          the hostname, so sudo says nothing
    /var/lib/cloonix/bulk               mode 777
    no firewall                         firewalld, ufw, nftables, iptables: stopped, disabled, masked, flushed

A machine is kept only if every tool that the suites call answers (*TOOLS* in *autotest_common.sh*), and the autotest asks the
same of each kvm before pushing anything to it; *iperf3* is optional.

RHEL kernels (fedora45, rocky) ship no *mac80211_hwsim*: the wifi sub test and the wifi demos are skipped there, each saying so.
The toy needs no user bus; the runner still says when a systemd machine has none, and why. fedora45 splits pam_systemd out into
systemd-pam, which its machine gets.


What the host needs at a run
============================

::

    ${HOME}/cloonix-bundle.tar.gz          what doitall.sh of build_tools/vmbuild leaves
    ${HOME}/cloonix-toy.tar.xz
    ${HOME}/cloonix-<name>-toy.tar.xz      baked.sh: the specialised toys it plays
    ${HOME}/cloonix-debug.tar.gz           the selftests of the radios, for debug/, copied in each kvm
    ${HOME}/sources.tar.gz                 the tree the bundle was built from, left by doitall.sh
                                           with it: its tests run
    /var/lib/cloonix/bulk/kvm_autotest_<distro>.qcow2
    trixie.qcow2 trixie perf_trixie        the images the suites name, copied into the bulk
    flow_trixie trixie_systemd             of the bundles (baked.sh all five, the fast one three)
    nested kvm                             the kvm of the inner nets
    sudo                                   baked.sh: the address of autotap
    bake with no build of vm_create        baked.sh: it refuses to restart a bake at work

The images are *IMAGES* of each script (*AUTOTEST_IMAGES* replaces it), and in *baked.sh* those of the demos, *DEMO_IMAGES*
(*AUTOTEST_DEMO_IMAGES*): every image of *vm_create/cnt_kvm_demo/doitall.sh --list*. An image that bulk lacks is built before
anything starts, by the *doitall.sh* of *vm_create* that holds it; one of *IMAGES* still missing ends the run, one of a demo warns
and its demo skips. A container image goes to the kvm as *<image>.tar.gz*, taken as it is in bulk, or packed once from its
directory.

The images are not copied in each kvm: they are on one read only disc for all, *autotest_images.img* of bulk, an ext4 of their
size, made at the first run and again when one of them has changed (*autotest_images.img.txt* names them). A kvm has it by
*added_cdrom=* and mounts each file at its place in its own bulk. With no *mke2fs* on the host, or less than 20 GB left in bulk
beside it, a WARNING says so and the images are copied by scp, some ten minutes of the disk before the first test.

Each kvm gets the source tree in */home/user/sources*. A bundle gets those images in its bulk, then *install_cloonfs*, or the
package of the distribution (*install_package()* of *autotest_common.sh*). A toy gets its tarball in */home/user*, with the
specialised toys of that kvm, and no image: every container of its tests runs on *self_rootfs*. Its skips, a demo on an image of
bulk, a kvm, a test that runs a binary of cloonix itself, are listed at its end.


The run
=======

*autotest_run.sh*, written by the script into */home/user* of each kvm, is started with *setsid -f* as *user*, *XDG_RUNTIME_DIR* and
*DBUS_SESSION_BUS_ADDRESS* naming the user bus. It is exec'd through *autotest_launch.py*, which puts the signals back to default: the
tests stop a *sniff --count* or a *trafgen* with SIGINT, and a signal ignored up the chain is inherited by every process.

**A failure does not stop the suite.** The nets are emptied, started again when gone, and the next step is played; the failed steps
are listed at the end, exit 1. Within a step too the rest is played, so that one run gives every failure to correct: the checks of
the four test programs (*checks_played()*, ended by a failure of *list* or *setup*, or by a server that answers no *dump commands* for
30 s, *server_gone()*), the steps of a sub (*steps()* of *sublib.py*, its *mend* making its item again), each checker of
*check_tree.sh*, each check of a demo (*failed()* of *demolib*). A python error of a test is a failure, its traceback in the report. The
report of a check asks the trace recorders, prints the last commands given and the topology of the net.

.. image:: /svg/suite_steps.svg
   :align: center
   :width: 100%

The runner empties */var/log/syslog*, runs its suite, *baked.sh* with
*TESTITALL_NO_ENDURANCE=1*, which stops *top_testitall.sh* and
*top_testitalltoy.sh* after phase 8, and writes, in */home/user*::

    results_outputs.log   SigBlk and SigIgn the suite runs with, SIGURG in neither,
                          the suite's output, a summary at its end: verdict, duration,
                          phases reached, steps failed, checks ok, demos skipped and why,
                          the failed checks and demos, KERR count, TRACE count, the
                          maximum flows and the LOW ones, under their usual;
                          every minute a time stamp line of *progress.py*: the clock,
                          the time elapsed against the expected total, the phase, the
                          demo that runs; under every phase title one line of the
                          machine: free memory, load, disk left; its last line
                          RESULTS COMPLETE, PASSED or FAILED
    kerr1_outputs.log     the KERR lines of /var/log/syslog during the suite, as they come;
                          of a toy also those of ~/cloonix_kerr/<net>.log, a file per
                          toy, one tail each; not the KERR-RUN lines of run_report.py,
                          the run told again
    kerr_kinds.txt        the kinds of KERR but TRACE of the suite, *kerr_triage.py
                          --kinds*: one per line, sorted, with no count nor line number;
                          with them the first line of each fault with no KERR of the
                          host and of the toys, a kernel WARN, an oom kill, a segfault,
                          that run_report.py told (*--faults*), as *<label>| <program>:
                          <text>*; a line, TRACE too, with a count of cpu, switches,
                          faults or KB below zero as *BUG negative count: <kind>*,
                          never accepted (the accounting of the loop wrong);
                          those not in *debug/kerr_accepted.txt* in the summary

**A stall that is not its own.** A stall line whose figures say that the time was lost elsewhere (*STALLS* of *kerr_triage.py*) is of the
kind *<family>, not its own time (by its figures)*, reviewed once in *kerr_accepted.txt*: a late loop woken late, or seen asleep in the
kernel with little disk of its own; a loop that did not beat with under half of the gap on a cpu. A stall where the process computed, or
blocked in a call of its own, keeps its kind: a fault of cloonix. *kerr_triage.py --selftest* holds the rule both ways and finds the
texts it reads in the C.

When a suite fails, the logs the toy names (the init-starter log)
and the last lines of the dtach logs of the nets follow the summary. The size
of a kvm is at the top of *autotest_common.sh*: *CPU*, 4 cpu, and *ram_of*,
6000 MB for the bundle, 4000 for a toy; *baked.sh* has a *ram_of* of its own.


What comes back
===============

The script on the host asks each kvm every minute whether its run is over (*follow* of *autotest_common.sh*): its *RESULTS COMPLETE* line, its
runner gone, the kvm silent for 10 minutes, or a limit passed (*BAKED_HOURS*, 10, 2 for a quick run; one hour a distro for the fast one).
Then root packs in the kvm what *debug/handback.sh* names for the suite: the logs of the runner, the KERR lines, the console, the logs of
the demos that did not pass, the skips, the syslog of every toy; the kvm is deleted. A script stopped, ctrl-c included, packs every run
not packed yet, its reason written.

*baked.sh*, as soon as each run is over::

    ~/baked_testitall.tar.gz       baked_testitall/ kvm1/ (its files, at their path),
                                   kinds_since_previous.txt, sources.tar.gz, baked_info.txt
                                   (the verdict, its parts, the host pressed or not, the md5
                                   of the bundle, the toys and the sources), host_watch.log,
                                   baked.log
    ~/baked_testitalltoy.tar.gz    the same for kvm2, but the sources
    ~/baked_toys1.tar.gz           for kvm3, ~/baked_quick_demos.tar.gz of a quick run
    ~/baked_toys2.tar.gz           for kvm4, ~/baked_quick_items.tar.gz of a quick run

*host_watch.log* is the host seen every 2 s by *host_watch.py*: its cpu by mode, its pressure (PSI of cpu, memory, io), its memory, its
swap, and for the *cloonix-kvm* of each kvm the wait of its threads for a cpu, those blocked in the kernel (D) and those runnable (R). It
writes a line when something presses, one a minute else, in UTC as the syslog of the kvm. When it is the io that presses, the line has
each disk at work. A loop of a kvm that did not beat, with little cpu of its own, finds its moment there: a kvm cannot tell from inside
that the host did not run it.

Each LOW of *testbigflows.py* gets a line in *baked_info.txt*, from *host_watch.py --during*: the step it came from and the pressed moments
of the host in between. The host quiet, the cause is in the kvm. Under every MAX a *why* line gives the cpu that each process and thread
took while it was measured (*flowprof.py*): the thread near a whole core bounds the flow. A LOW shows it now and in the run whose figure
was nearest the median.

Behind the processes the *why* line has the counters of the items on the path (:doc:`bin-switch`): how many frames a read
and a write carry, what was refused, where the time of the thread went. *./flowprof.py 10* in *debug* says the same by hand,
of any flow, over ten seconds.

After the duration of the steps, the table *TEST POINTS* says what each program did in the run, the dearest first, and what became
dearer than usual (*points.py*, the test points of :doc:`bin-switch`). Its *DEARER*, *BIGGER* and *GROWN* lines are in the summary too.

**The walls have their tests**, played by every suite with the other subs, *check_kvm.py* and *check_disk.py* with
*check_tree.sh*. What each protects from is in the chapter *Safety* of the user book::

    sub_open_ports.py       somebody on the network with no password; a page of another site; a guest behind a nat
    sub_suid_refusals.py    another account of the machine
    sub_escape_cnt.py       a container that wants to be out
    sub_guest_users.py      a simple user of a guest that wants to be its root
    sub_webshark_confined.py  who got hold of a webshark
    check_kvm.py            who got hold of cloonix-kvm
    check_disk.py           an image made to read a file of the user
    check_get.py            a link laid in bulk, a detour out of https
    fuzz/fuzz.sh            each reader of what comes from outside, 10 s each in the quick run
    fuzz/suites_san.sh      by hand: the suites on the daemons compiled with the sanitizers

*distro_baked.sh*, at its end::

    ~/autotest.tar.gz              autotest/ summary.txt (a line per distro and kvm:
                                   PASSED or FAILED with its time, or why not), <distro>/kvm1/,
                                   <distro>/kvm2/ (each with kinds_since_previous.txt),
                                   sources.tar.gz, inputs.txt, autotest.log

*kinds_since_previous.txt* is *comm* of the kinds of the run and of the
run of the same name before: the kinds new since, the kinds gone since.

*debug/kerr_accepted.txt* holds the kinds reviewed as made on purpose by the suites, in the form of *kerr_kinds.txt*. The summary compares:
*KERR kinds not reviewed: N*, the first 40 listed; a run PASSED with none is *PASSED, perfect: every KERR kind reviewed*. A kind is added
there once reviewed, and taken out once fixed, so that it is said if it comes back.

The runs are kept across runs (*history_keep* and *kinds_since* of
*autotest_common.sh*)::

    ~/cloonix_baked_history/       sources.tar.gz, the last tested
                                   runs.txt, a line per run: its verdict, its FAIL, SLOWER,
                                   DEARER, BIGGER and GROWN lines
                                   runs/<name>_<stamp>.tar.gz, the last two of each name,
                                   without their sources.tar.gz
                                   kinds/<name>_<stamp>.txt, the last ten of each name
                                   flows/<name>/testbigflows_<net>.hist,
                                   steps_<suite>.hist, demos_<tree>.hist and
                                   points_<suite>.hist, the histories of the maximum flows,
                                   the step times, the demo times and the test points
                                   of the kvm, put back in it before its run (*flows_put*,
                                   *flows_take*)

*~/top_baked.tar.gz* holds it but its runs and its *sources.tar.gz*.


The web of the nets under test
==============================

*baked.sh*, once its kvm answer, adds the tap *autotap*, cables it and
eth0 of each kvm to *autolan*, and gives the addresses (*web_lan*, *web_ip*)::

    kvm1 eth0   10.9.9.1/24     https://10.9.9.1:4444 nemo, https://10.9.9.1:4454 mito
    kvm2 eth0   10.9.9.2/24     https://10.9.9.2:4444 nemo, https://10.9.9.2:4454 mito
    kvm3 eth0   10.9.9.4/24     the same on 10.9.9.4
    kvm4 eth0   10.9.9.5/24     the same on 10.9.9.5
    autotap     10.9.9.3/24     on the host, with sudo

user *nemo* password *nemoclown*, *mito* and *mitoclown*. No route on that lan. A failure in *web_lan* warns, and the suites start all the
same.

No test speaks to the internet, and the figures are the same on a host that has none. Each bundle holds the internet of the
tests (*vms_outside*, *debug/outside.py*): 9.9.9.9 and 1.1.1.1 on its lo, that answer a ping, a nameserver there that gives
9.9.9.9 for any name, a page on port 80. So nat.py plays all its acts and the guests of the nats resolve names.

*autotest_prepare* gives each kvm, before that, the nameserver 9.9.9.9, lo up, and *$RepeatedMsgReduction off* where an rsyslog has it
on: a line equal to the one before it was held back until another came. (A test run by hand on such a machine, an ubuntu, sends a line of its own to have it.) A dhcpcd (arch) is told *nohook resolv.conf*. The kvm of a toy,
which cannot force a buffer past the limits of its host, has them raised::

    sysctl -w net.core.rmem_max=8388608 net.core.wmem_max=8388608 fs.pipe-user-pages-soft=0

Four interfaces each: eth0 the lifeline, the others spare for the phy
sub test. kvm3 of a quick run has 8000 MB for
phy.py and realnet.py and their two kvm of 4000 MB.

A tab open on the web of a net under test fails no test: where a test counts descriptors, it sets aside 2 for each connection established
to the web port since its count (*web_aside()* of *testitall.py*).

*baked.sh* runs on *oven*, the image builders of *vm_create* on *bake*. A *--go* of *allbulk.sh* beside a run still shares the disks and
the cpus: its demos are timed. The fast autotest restarts nemo for each distro: not beside a run of the host on nemo.


The fast autotest, distro by distro
===================================

*distro_baked.sh* takes each distro in turn: the two kvm of its machine
with only *trixie.qcow2*, *trixie* and *perf_trixie* in the bulk of kvm1,
no demo image, cloonix installed in kvm1 by the package of the distro, the toy started in kvm2 with
*top_testitalltoy.sh start*, and in each *debug/top_testfast.sh*, no
endurance::

    1. the nets          top_testitall.sh start, on the bundle only
    2. testitall.py      every item of cloonix once, with its sniffs and flows
    3. SUBS              the short sub tests, those that boot no kvm of their own
    4. two demos         cloonix/cnt.py and cloonix/cntwifi.py

A failure of one distro ends that distro only, its line in *summary.txt* saying why. The log of each run has the table of the duration of
every step, the longest first, each against its last pass (*steps_times* of *steps.sh*): one past half as long again, and a minute more, says
SLOWER. The budget is held by taking the longest steps out of *SUBS* in *top_testfast.sh*. Left to *baked.sh*: the doc checks, the kvm
variants, *testfailures.py*, the flows above their limit, the storms, the demos and the specialised toys.
