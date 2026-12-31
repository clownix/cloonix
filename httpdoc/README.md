# httpdoc — the clownix.net pages

Six pages, one stylesheet, the images and the three books. `./cmd` builds the
books and writes the version and the sizes in the pages, to read them here;
`./allclean` removes what it built. The site itself is made by
`build_tools/vmbuild/deliver.sh`, below.

    index.html     what cloonix is, the four media, what is protected, the demos
                   by area, the toy, the package or the bundle
    learn.html     where to start, the course of fifteen packages, the limits
    demos.html     four demos as the browser shows them, six of the radios
    start.html     from a tarball to a running network, in three steps
    downloads.html every file, by purpose
    commencer.html start.html in french
    style.css      the whole design, the icons included
    img/           the screenshots, 256 colours each, a film, and the logos
    xdoc_user/     the user book: its first page is the list of the chapters and
                   a button for each demo
    xdoc_toy/      the toy book: one page per toy, one button per demo
    xdoc_dev/      the developer book
    xdoc_theme/    the header and the footer of the pages around a chapter
    demo_cards.py  the demo buttons and the toy pages, written at build time

## The rules

* No javascript, no framework, no webfont, nothing fetched from elsewhere. A
  list that opens on a click is a `<details>`.
* Each thing is said once, at the place where it is looked for; elsewhere a
  link. The user book says how to use cloonix, the developer book how it works.
* No underscore in the address of a page or of an image: the line under a link
  hides it. `debug/check_site.py` refuses one. The downloads keep the names of
  their files.
* Short sentences, present tense, no history of the changes, no version by
  hand: the books write `__LAST__`.
* Every sentence carries a fact and no judgement: `debug/check_doc_words.sh`.
* A chapter opens with a box, `.. container:: inshort l1` (`l2`, `l3`): its
  level, discover, use, understand the inside, what it holds, what to read
  before.
* Boxes beside the text: `callout key`, `try`, `warn`, `login`; the label is
  written by the stylesheet. A command to type is a dark `pre class="term"` on
  the pages.
* The colours are those of the media: blue the cable, green wifi, amber the
  sky, purple the cells, red a refusal, by a class, `acc-blue` ... `acc-grey`.
  The icons are masks of the stylesheet, `ico i-<name>`.
* The figures are SVG, inline in the pages, files of `svg/` in the books; a
  figure no page shows is refused by `debug/check_site.py`.

## What follows the tree by itself, and what does not

`./cmd` reads the version in `cloonix/cloonix_config.py` and writes it in
index.html, downloads.html and the books. When `downloads/` holds the toy and
the bundle, it writes their sizes too. The buttons of the demos come from
`demos/packages` and from the `toy_targz/<name>_demo/packages` of the toys
listed in `xdoc_toy/doc/using.rst`: a demo added there is a button at the next
build, and a demo with no section in a chapter stops the build.

After a run, by `debug/doc_speeds.py`: the rates of index.html and of the
chapter *The speed of a net*, its table and `svg/flow_speeds.svg`, from the
figures of `debug/testbigflows.py` (`testbigflows_max_nemo.txt` of
`~/top_baked.tar.gz`).

By hand: commencer.html, that says what start.html says; the images listed in
downloads.html, those of `./doitall.sh --list` in `vm_create/cnt_kvm` and
`vm_create/cnt_kvm_demo`; the screenshots, taken again when the canvas
changes.

## The downloads

The pages link to a `downloads/` directory beside them, which this tree does
not hold. After a whole `./doitall.sh`, `build_tools/vmbuild/deliver.sh` makes
the site, pages, books and downloads, in one file, `~/cloonix_site.tar.gz`, and
prints the lines to type: the old site replaced by it, the tree sent to github.
The images are not in it: those of the site stay in place, the four directories
of `~/delivered_allbulk` are uploaded by hand.
The web server must list a directory that has no index.

    downloads/cloonix-source-<num>.tar.gz
    downloads/trixie_base_rootfs.tar.gz  build_tools/vmbuild/rootfs_targz_store.sh
    downloads/cloonix_<num>_amd64.deb, .rpm, .pkg.tar.xz, .apk   ~/cloonix_packages of vmbuild/doitall.sh
    downloads/cloonix-bundle.tar.gz     ./doitall at the root of the tree
    downloads/cloonix-toy.tar.xz        toy_targz/create_toy_targz.sh
    downloads/cloonix-frr-toy.tar.xz          toy_targz/create_frr_toy_targz.sh
    downloads/cloonix-bird-toy.tar.xz         toy_targz/create_bird_toy_targz.sh
    downloads/cloonix-suricata-toy.tar.xz     toy_targz/create_suricata_toy_targz.sh
    downloads/cloonix-bind-toy.tar.xz         toy_targz/create_bind_toy_targz.sh
    downloads/cloonix-asterisk-toy.tar.xz     toy_targz/create_asterisk_toy_targz.sh
    downloads/cloonix-strongswan-toy.tar.xz   toy_targz/create_strongswan_toy_targz.sh
    downloads/cloonix-ovs-toy.tar.xz          toy_targz/create_ovs_toy_targz.sh
    downloads/cloonix-transport-toy.tar.xz    toy_targz/create_transport_toy_targz.sh
    downloads/cloonix-housekeeping-toy.tar.xz toy_targz/create_housekeeping_toy_targz.sh
    downloads/cloonix-sat-toy.tar.xz          toy_targz/create_sat_toy_targz.sh
    downloads/cloonix-lte-toy.tar.xz          toy_targz/create_lte_toy_targz.sh
    downloads/cloonix-wifi-toy.tar.xz         toy_targz/create_wifi_toy_targz.sh
    downloads/cnt_bulk/<image>.tar.gz         the four directories of
    downloads/kvm_bulk/<image>.qcow2.gz       ~/delivered_allbulk, made from
    downloads/cnt_demo_bulk/<image>.tar.gz    bulk by vm_create/allbulk.sh
    downloads/kvm_demo_bulk/<image>.qcow2.gz  --deliver after its --go
    downloads/SHA256SUMS                      the checksum of each tarball
