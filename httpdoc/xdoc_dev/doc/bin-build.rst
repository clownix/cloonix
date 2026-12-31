==========================
The build chain and elfset
==========================

.. container:: inshort l2

   **The processes.** The build chain: elfset, the scripts that make a
   delivery, the specialised toys, reading a build failure. **Read
   before:** :doc:`bin-core`.

The bundle comes out of the tree with every library in it, the libc and its
loader, libcrypto, libssl and libgcc_s, nothing taken from
the host, and the packages are that bundle in the envelope of each manager.
Nothing here runs when a net is up.

.. image:: /svg/build_chain.svg
   :align: center
   :width: 100%


elfset
======

::

    elfset <loader> <rpath> <file or directory>...

*build_tools/toolbox/elfset.c*, one static program of the tree, made first by
*./doitall*. It writes in x86-64 binaries and libraries the loader and the
directories of libraries they use; a directory stands for the files right in
it, what is not an elf or loads no library is left as it is. *pack_cloonfs*
gives it the directories of *cloonfs*, *create_toy_targz.sh* those of the
toy; the agents of the guests have theirs from the linker, in *cmd_mk_iso*.
It is not in the bundle; the toy has its own in *bin/*, with which *setup.sh*
points the host-side binaries and their libraries at that *bin/*, wherever
the toy was unpacked.

The code of the file does not move. A page added at its end holds the new
strings of the dynamic section, the old ones first at their former places,
then the rpath and the loader. The program header that loads this page is
the one of a note, of which nothing is lost that the loader reads. Run again,
it finds its page by its first word and makes it again: the file does not
grow. The rpath is a *DT_RPATH*, which the libraries of a program inherit,
not a *DT_RUNPATH*. A binary it cannot set stops the build, with its name.


The scripts that make a delivery
================================

::

    vmbuild/rootfs_targz_store.sh  the base root file-system, once, in bulk: mmdebstrap into a
                                   tree, then a curated copy: the root of the toy, rsyslog and a shell, what the
                                   tests run in a container of self_rootfs (ping, iperf3, tcpdump,
                                   tc, trafgen, hostapd, wpa_supplicant), no tool of a demo
    toolbox/copy_libs              ldd every program of bin, sbin, bin/jscloonix and the plug-ins of
                                   rsyslog; copies the libraries and the loader, stops on one that is not there
    toolbox/slim_libs              libssl and libcrypto linked again from the archives of libssl-dev with
                                   the functions the programs of cloonix call; whole, with a WARNING in
                                   the build, when that does not hold; the toy takes the whole ones of
                                   its root, iperf3 and hostapd call more
    toolbox/licences.py            share/cloonix/licences: the licence of each package of debian a file
                                   came from, those of the tree, and sbom.json, by pack_cloonfs, by
                                   rootfs_targz_store.sh and by the scripts of the toys
    build_cloonfs                  checks every tool it needs, all those missing told at once, each with its
                                   package, then compiles everything; the eight daemons of a net by the
                                   makefile of each over cloonsrc/daemon.mk; linked with packed
                                   relocations, which want glibc 2.36 or musl 1.2.4
    layout_cloonfs                 puts what is of cloonix in its place: each binary, the client, the
                                   canvas, the demos, the agents, make_cloonix_cert
    pack_cloonfs                   the bundle: layout_cloonfs, the debug tables and the selftests in
                                   cloonix-debug.tar.gz, copy_libs, libgcc_s.so.1, that the libc opens
                                   itself and ldd never names, slim_libs, licences.py, and elfset
    packages/bundle_packages.py    the bundle as a .deb, a .rpm, a .pkg.tar.xz and an .apk, written
                                   by python alone; the scripts are those of the recipes below
    packages/native.sh             for an official distribution: build_cloonfs and layout_cloonfs with the
                                   libraries of this distribution, cloonix.cfg in /etc/cloonix; nothing
                                   imported, no elfset
    packages/make_package.sh       the package of the distribution it runs on, from its recipe:
                                   debian/, cloonix.spec, arch/PKGBUILD, alpine/APKBUILD, each
                                   calling native.sh; --deps installs what the compilation needs
    vmbuild/builder_packages.sh    make_package.sh in a container of each distribution: --create
                                   its image, build_<distro>.tar.gz of bulk, --make the packages
    create_toy_targz.sh            the rootless tarball, the base root file-system under an
                                   installed bundle: the box that
                                   wraps cloonix, the init starter and the eight shell tools it runs
                                   before cloonfs is its root (startup_bin), the <net>cmd script
    create_<name>_toy_targz.sh     a specialised toy, through lib/special_toy.sh: the toy without
                                   kvm, the image of its project merged into its root,
                                   <name>_trixie, dns_trixie for bind
    lib/special_needs.py           what of that image the demos use
    lib/pack_toy.sh                the .tar.xz of a toy
    toy_drop                       the demos the toy leaves out, read by demo_test.py too

A package in the *LIST* of *rootfs_targz_store.sh* is not shipped unless a
copy list names it.


The specialised toys
====================

*lib/special_toy.sh* unpacks the toy, takes kvm out, and merges
into its root what *lib/special_needs.py* selects of the image. The demos
of the bundle a toy keeps (*KEEP*) are scanned with the libraries of
*demos/lib* they import; a toy of a medium of cloonix, sat, lte or wifi,
keeps only such demos, has no demo of its own in *<name>_demo/*, and
merges every image they name, each read with its *needs.<image>*, the
*ROOTFS_CHOICES* naming one of them turned into *self_rootfs*::

    the commands the demo strings run       a word in command position that is an executable
                                            of the image, the guest command of a cloonix
                                            line written out after its ssh <guest> included
    the packages of <name>_demo/needs       whole: dpkg names or globs
    the alternatives of those packages      the master link and its /etc/alternatives link,
                                            when it leads into them: sounds/en of asterisk
    the scripts and libraries they need     transitively
    a library a program names by its path   to preload or dlopen: the one of mptcpize

The lines of a *needs* file::

    frr                         a package, taken whole
    !import                     a word of a configuration that is not a command
    ?usr/lib/frr/sharpd         a file of those packages, taken only when a demo names it
    @python                     of the python of the image, the modules the scripts written
                                into the containers import, the code of a python3 -c, and
                                what a python3 -m <module> runs: the module run with --help
                                in a chroot of the image
    @python:<module>            one more module, imported at run time only

A toy of several images reads each with its own *needs.<image>*, against
every demo it keeps; a module the python of one image does not have is
left to the others, said *TOY-PY not in this image, left to ...*: the
copter's pymavlink is in drone_trixie, not perf_trixie. The import in the
root of the toy, below, is the proof.

Before the long part, *lib/special_toy.sh* checks that every demo of
*<name>_demo/* has its narration clip, *audio/<demo>.ogg*, and every act
line of its voice its clip, *audio/<demo>.act<n>.ogg*, and names the
*debug/demo_voice.py* line that makes a missing one. Python test files
(*test_\*.py*, *tests/*) are never taken. Then every elf
added must load in the root of the toy; with *@python*, the interpreter
must start silently and every selected module import, and a
*sitecustomize.py* writes a module missing at run time as a KERR line.
*lib/pack_toy.sh* writes the .tar.xz: directories first, then the files
sorted by name, so that a library and its twin sit side by side for xz,
*-9e* on one thread.


Reading a build failure
=======================

Three shapes, in the order they bite::

    a package taken out of LIST whose files a copy list names    the copy fails
    a file taken out whose path another script rewrites          a sed fails
    a library no longer harvested, its binary in a directory     nothing fails at build;
    copy_libs does not scan                                      the binary does not start on the target

After any change to the rootfs::

    for f in cloonfs/bin/*; do ldd $f | grep "not found"; done


Into the official distributions
===============================

The packages of the site hold the libraries of the bundle, which no
distribution accepts. Those of *make_package.sh* are compiled on it, with its
own. It takes a program in its repository after someone it knows has read the
recipe; what its reviewers and their tools ask, and where the recipe stands::

    compiled from the sources alone           yes: native.sh, nothing imported
    the libraries of the distribution         yes, but in the agents of the guests: a guest may
                                              have another libc, or an older one; each reason is
                                              in debian/cloonix.lintian-overrides
    hardened                                  yes, the flags of build_cloonfs
    the same package from the same sources    yes, byte for byte: SOURCE_DATE_EPOCH dates the disc
                                              of the agents and the canvas
    every licence named                       yes, debian/copyright, from licensecheck
    the source of every file                  not of xterm.js and its addon-fit.js, which come
                                              already compressed: node-xterm of the distribution
                                              in their place
    no copy of another program                a part of wireshark in the webshark, noVNC, dtach,
                                              changed for cloonix: to be argued with the reviewer
    one setuid program                        suid-power, that the security team of opensuse reads
                                              first; the chapter Safety of the user book is for it
    a person who answers                      a name and a mail address in debian/control, in the
                                              changelog and in the spec: a site is not enough

What to run on a new package, on the distribution that made it::

    lintian -I cloonix_*.deb        debian, ubuntu: only the address above is left
    rpmlint cloonix-*.rpm           fedora, rocky, opensuse
    namcap cloonix-*.pkg.tar.zst    arch

The way in, the shortest first: the AUR of arch takes a *PKGBUILD* from
anyone who has an account; alpine a merge request on *aports*, in
*testing*; opensuse a project of the build service, open to anyone, that
also compiles for fedora, debian and ubuntu, then a request to *Factory*
once its security team has read the setuid program; fedora a review request
in its bugzilla, and a sponsor for a first package; debian an *ITP* bug, the
package on *mentors.debian.net*, and a sponsor; ubuntu takes what is in
debian.


What the delivery is not
========================

frr is a guest image, *vm_create/cnt_kvm_demo/cnt_frr_trixie.sh*. The server
runs no program but those of the tree: *untar.c* and *gz.c* extract the images.
