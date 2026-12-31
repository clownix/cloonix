=========================
Building from the sources
=========================

.. container:: inshort l2

   **Around the processes.** The lines that build everything: the bundle, the packages, the
   toys, the guest images, these books. What each script does inside: :doc:`bin-build`.
   **Read before:** the chapter *Installing the bundle* of the user book.

::

    git clone --depth=1 https://github.com/clownix/cloonix.git

or *cloonix-source-__LAST__.tar.gz* of https://clownix.net/downloads.html. The tree is whole:
nothing is to be put in it.


The bundle
==========

On a debian trixie machine, as an ordinary user, at the root of the tree, in a path with no space. The first line once, the
last one installs what was made::

    sudo apt install build-essential pkg-config libssl-dev xorriso python3
    ./doitall
    sudo ~/cloonix-bundle/install_cloonfs

*./doitall* checks its tools before it compiles, and leaves in the home *cloonix-bundle.tar.gz*, the same extracted,
*cloonix-bundle*, and *cloonix-debug.tar.gz*, for the developer. *./allclean* erases the objects and the build zone.

**The same sources give the same bundle**, byte for byte, in any directory: two people who build them compare one line,
*sha256sum cloonix-bundle.tar.gz*. It takes the same trixie, with the same version of gcc and of the libraries. The dates
inside are that of the last file changed in the tree; a git checkout gives today to every file, so the date is given to
it::

    SOURCE_DATE_EPOCH=$(git log -1 --format=%ct) ./doitall

*cloonix-debug.tar.gz* stays with who builds: the programs with their debug tables, that name the addresses of a crash,
and the selftests of the radios, *cloonix-sat-selftest*, *cloonix-lte-selftest* and *cloonix-bt-air-selftest*. No
delivery holds them: the bundle, the packages and the toys have the demos and the labs. The tests of *debug/* take the
selftests from *~/cloonix-debug.tar.gz*, or from the file *TESTITALL_DEBUG* names; a test that does not find it fails and
says so.

Nothing in the bundle comes from outside the tree but the libraries under the programs, those of this machine. The root
of the toys is one file more, */var/lib/cloonix/bulk/trixie_base_rootfs.tar.gz*, made by
*build_tools/vmbuild/rootfs_targz_store.sh* from the mirror (*The mirrors*, below), or downloaded, cloonix once installed::

    wget -P /var/lib/cloonix/bulk https://clownix.net/downloads/trixie_base_rootfs.tar.gz


In a builder machine
====================

The same build in a debian trixie virtual machine of cloonix, whatever the workstation::

    cd build_tools/vmbuild
    ./rootfs_targz_store.sh       once: the root of the toys, when it was not downloaded
    ./seedbuilder.sh              once: a small machine, made with mmdebstrap
    ./builder.sh                  once: the machine with every package of the build and the
                                  images of the toys
    ./doitall.sh                  everything
    ./doitall.sh bundle           the bundle, the packages, the sources
    ./doitall.sh toy              the toy
    ./doitall.sh lte frr          two specialised toys; three are built at a time (TOYS_AT_ONCE)
    ./doitall.sh quick            the bundle, the toy, one specialised toy

The builder runs as the kvm *dev* of the net *mito* of the installed cloonix, so a first bundle is needed:
downloaded, or made by *./doitall*. It takes 4 cpus and 8 GB of memory; *cloonix cli mito ssh dev* is a root shell in it, with
no password, and its console wants *root*, password *root*. The first three scripts take their packages from a local mirror
(*The mirrors*, below), and are run again when the packages or the images of the toys change;
*doitall.sh* takes from no repository: the mirror not
there, it says so for the tests that follow it, and builds. The results come into the home. The voice of the
demos is not made by a build: a phrase with no clip is a WARNING, and *debug/demo_voice.py --missing* makes the clip
(:doc:`demo-rules`).

The tests of what was built, in kvm (:doc:`autotest`)::

    ./builder_testqcow.sh --create
    ./doitall.sh quick && ./not_so_top_baked.sh


The packages
============

*doitall.sh* makes them where it has just made the bundle, from it alone: its programs and its libraries, put in the
envelope of each manager by a python program, with no repository and no tool of a distribution::

    build_tools/packages/bundle_packages.py ~/cloonix-bundle /tmp/out

    cloonix_<num>_amd64.deb             debian, ubuntu
    cloonix-<num>-1.x86_64.rpm          fedora, rocky, opensuse
    cloonix-<num>-1-x86_64.pkg.tar.xz   arch
    cloonix-<num>-r0.apk                alpine

An official distribution takes no such package: it compiles, with its own libraries. The recipes for that day are
beside, played by hand. On the distribution itself, as root, then for the seven from one machine, each in a container of
its own, the first step from the mirror::

    build_tools/packages/make_package.sh --deps
    build_tools/packages/make_package.sh /tmp/out

    cd build_tools/vmbuild
    ./builder_packages.sh --create          once: build_<distro>.tar.gz of bulk
    ./builder_packages.sh --make            ~/cloonix_packages_native/<distro>/


The toys
========

From an installed bundle and the base root file-system of bulk. A specialised toy also needs the images
of its project in bulk, the third column. With no mirror they come from the site, *cloonix get frr_trixie*. The toy is left in
the home::

    cd toy_targz
    ./create_toy_targz.sh               cloonix-toy.tar.xz
    ./create_frr_toy_targz.sh           cloonix-frr-toy.tar.xz            frr_trixie
    ./create_bird_toy_targz.sh          cloonix-bird-toy.tar.xz           bird_trixie
    ./create_suricata_toy_targz.sh      cloonix-suricata-toy.tar.xz       suricata_trixie
    ./create_bind_toy_targz.sh          cloonix-bind-toy.tar.xz           dns_trixie
    ./create_asterisk_toy_targz.sh      cloonix-asterisk-toy.tar.xz       asterisk_trixie
    ./create_strongswan_toy_targz.sh    cloonix-strongswan-toy.tar.xz     strongswan_trixie libreswan_trixie
    ./create_ovs_toy_targz.sh           cloonix-ovs-toy.tar.xz            ovs_trixie
    ./create_transport_toy_targz.sh     cloonix-transport-toy.tar.xz      transport_trixie
    ./create_housekeeping_toy_targz.sh  cloonix-housekeeping-toy.tar.xz   housekeeping_trixie
    ./create_sat_toy_targz.sh           cloonix-sat-toy.tar.xz            trixie proxy_trixie mqtt_trixie
    ./create_lte_toy_targz.sh           cloonix-lte-toy.tar.xz            trixie perf_trixie drone_trixie
    ./create_wifi_toy_targz.sh          cloonix-wifi-toy.tar.xz           trixie v2x_trixie drone_trixie


The mirrors
===========

The builders of images install from a web server of the workstation, never from the internet. One script
per distribution in *vm_create/get_distro* fills it::

    get_debian.sh get_ubuntu.sh get_fedora.sh get_rocky.sh
    get_opensuse.sh get_arch.sh get_alpine.sh
    get_sources.sh          the programs no distribution carries, the table at its top: their url,
                            their version, pinned by a sha256 or a commit

They alone go to internet. What a build needs is on this disk or is not asked for: *get_sources.sh --here*, that the
builders run, looks at the disk only and says what is not there.

They write under *STORE*, at the top of *distro_common.sh*: put there a directory at the top of a mounted disk of yours, large
enough for whole distributions. They want *debmirror*, *rsync*, *wget* and *git*, and a web server on the port 80 whose
root is */var/www/html*, *apache2* for one. All of them at once, in the background::

    ./mydistros.sh
    grep '\[mydistros\]' /var/log/mydistros
    ./mydistros.sh --stop
    sudo ./check_www_links.sh

The last line makes the links of */var/www/html* and checks every file that the builders read. The log says
which mirror failed twice, and *UPDATE* when a pinned tree has a newer release: the pin moves by hand. A file
*verify_<tree>* made in the store has the content of that tree checked at the next launch, not its sizes
alone: a mirror cut in its middle gets it by itself.

Two addresses go into the images: *http://127.0.0.1/<distro>* while building, *http://10.117.0.1/<distro>* in the
result, which a guest reaches through a nat.


The guest images
================

From the mirrors, with cloonix installed. On debian the builders want::

    sudo apt install mmdebstrap uidmap gdisk e2fsprogs openssl wget dnf rpm zstd

::

    cd vm_create/cnt_kvm            the distributions and the desktops
    ./doitall.sh --list
    ./doitall.sh --cnt --kvm
    ./doitall.sh --cnt --kvm trixie rocky
    ./doitall.sh --desktop

    cd vm_create/cnt_kvm_demo       the images of the demos, by the name of the demo
    ./doitall.sh --all
    ./doitall.sh frr dns

    tail -f /var/log/doitall_cnt_kvm.log

No root: each builder works in a user namespace (*unshare --map-auto*) and writes into bulk only. A failed build
leaves the old image and does not stop the others; the log ends with a report. A new image takes the place of the
old one in one rename, so the nets go on meanwhile. *--wait* follows the run. One builder alone::

    cd vm_create/cnt_kvm
    ./cnt_trixie.sh                 bulk/trixie.tar.gz; refused when it is there
    KEEP_TREE=1 ./kvm_trixie.sh     keeps the tree, the next run skips the bootstrap

A machine image is made with no loop device and no mount: *mkfs.ext4 -E offset= -d* writes the file-system at
its place. What it holds for cloonix: *qemu-guest-agent* enabled, the virtio modules, no wait in grub, no wait for the
network at boot, a login on *ttyS0*. A desktop, and *python_trixie*, are made by booting the plain image on the net
*bake* and installing in it.

The routers of the vendors are apart, no *doitall.sh* builds them: their images are not ours to give::

    cd vm_create/vendors
    ./get_srlinux.sh                bulk/srlinux.tar.gz, from the registry of Nokia
    ./get_ceos.sh                   bulk/ceos.tar.gz, from the file downloaded at Arista
    ./lab_srlinux.py nemo           the image got when bulk has it not, BGP with frr
    ./lab_ceos.py nemo

All the images again, then the four directories of the site with their *SHA256SUMS*::

    ./allbulk.sh --go            hours: erases, builds, reports in /var/log/allbulk.log
    ./allbulk.sh --deliver       ~/delivered_allbulk, from bulk
    ./allbulk.sh --kill          stops a run and cleans

*--go* erases nothing unless every file that the builders read is served. The desktops stay as they are. The images of
bulk look for their packages on the mirror of the host; *--deliver* writes the public address of the distribution in each
container that it copies, *public_repo.sh*, the packages signed. The machines go as they are in bulk.

The web site, once *./doitall.sh* has made everything::

    cd build_tools/vmbuild
    ./deliver.sh                 # ~/cloonix_site.tar.gz: the pages, the books, the downloads

It prints what to type then, *~/cloonix_site.txt* has it too: one line in the shell of the site, that puts the new one in
the place of the old one, one line here, that sends the tree to github. The images, some 30 GB, are never in it: those of
the site stay in place, and the four directories of *~/delivered_allbulk* are uploaded by hand in its *downloads*.


The books
=========

*python3-sphinx*, then::

    cd httpdoc && ./cmd

It writes the version in the pages and makes *build-user*, *build-toy* and *build-dev*; *httpdoc/index.html* opens the
whole site. *./allclean* removes them. The checkers of the documentation, in *debug/*::

    check_docs.sh          every cloonix-* name is in the delivery, no version by hand
    check_site.py          every link of the pages, every figure of the books
    check_doc_words.sh     every line carries a fact and no judgement
    check_doc_cli.py       every cli line of the books parses in the client
    check_demos.py         the demos and their paragraphs in the books
