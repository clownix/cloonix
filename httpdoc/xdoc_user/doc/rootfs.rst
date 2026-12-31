================
The guest images
================

.. container:: inshort l2

   **Level 2, use.** What *bulk* holds, an image of your own from a delivered one, an image
   made elsewhere. To fetch the images: :doc:`installation`. **Read before:**
   :doc:`first-demo`.

.. image:: /svg/bulk.svg
   :align: center
   :width: 100%

::

    /var/lib/cloonix/bulk/<name>.qcow2      for add kvm
    /var/lib/cloonix/bulk/<name>.tar.gz     for add cnt
    /var/lib/cloonix/bulk/<name>_targz/     its extraction, made by cloonix; never edit it
    /var/lib/cloonix/bulk/<name>/           for add cnt too, and first: a directory of yours

For a toy on a machine that has no such directory, *bulk* is *~/cloonix_bulk*. An image holds nothing of cloonix.
*cloonix cli nemo dump images* lists what is there.


Change an image
===============

**A container that runs, kept as an image.** What was installed or written in it becomes *mine.tar.gz* of bulk, and it goes
on running::

    cloonix cli nemo ssh cnt1 "apt-get update; apt-get install -y nmap"
    cloonix cli nemo save cnt1 mine
    cloonix cli nemo add cnt cnt2 eth=1 mine

*apt-get* needs a nat on its lan (the recipe *The internet for a guest* of :doc:`recipes`). What is mounted is left out:
*/proc*, */dev*, */tmp*, a *vmount*. The image must have *tar* and *gzip*. A name that is taken is refused, with the line
that frees it.

**A container that writes in its image.** Make a directory from the delivered image, under another name, then run a
container on it with *--persistent*: what it writes stays in the directory::

    cd /var/lib/cloonix/bulk
    mkdir mytrixie
    tar xpf trixie.tar.gz -C mytrixie
    cloonix cli nemo add cnt c1 eth=1 mytrixie --persistent

The next containers, with no *--persistent*, start from the result. A persistent image takes one container at a
time, of all the nets of the machine.

*--persistent* is refused on a *.tar.gz* and on a *_targz* tree: all the nets of the machine share it. If one
was edited by mistake, *rm -rf trixie_targz*, and the next *add* extracts the archive again.

**A virtual machine.** Either run it with *--persistent*, and it writes in the image itself, or keep the disk
of a running one under a new name::

    cloonix cli nemo save vm1 mine.qcow2


An image of docker
==================

An image of Docker Hub is a container of cloonix, with no docker and no podman on the machine::

    cloonix cli nemo add cnt web eth=1 docker:nginx

The image is fetched if bulk has it not, then its program starts by itself, under its own user, in its own
directory, with its own variables. Fetch it before, take a version, another registry, or a file of *docker save*
or *podman save*::

    cloonix get docker:nginx                      # nginx in bulk
    cloonix get docker:postgres:17-alpine         # postgres_17-alpine in bulk
    cloonix get docker:quay.io/frrouting/frr:10.1.0 name=frr
    docker save my/app:2 -o app.tar
    cloonix get ./app.tar                         # app_2 in bulk

    cloonix cli nemo add cnt db eth=1 postgres_17-alpine startup_env="POSTGRES_PASSWORD=x"

* The setuid bits of its files are taken off: they have no effect in a container.
* What the program says, and the exit code if it ends: */var/log/cloonix_start.log* in the container.
* *startup_env=* gives it variables, as *docker run -e*. *CLOONIX_START=0* among them: it is not started.
  *vmount=* gives it files of the host, as *docker run -v*.
* Its interfaces have no address until you give one, as every guest; *ip addr add* works in it, though most of these
  images have no *ip*. To the internet, or to publish a port of it, plug it to a **nat** (:doc:`items`) and give it
  *ip=dhcp*, which sets its name servers too; until then it asks the names to 9.9.9.9.
* An image that is a shell or a language, *alpine*, *python*, *node*, has nothing to run alone: open a shell in it.
* The variables of the image, its PATH too, are given to its program alone: a shell in it has them not, they are in
  */etc/cloonix_start*.
* The image needs */bin/sh*, so those of one bare program are refused: take the tag made on alpine or debian. An
  image for amd64 only, and public: cloonix has no account anywhere.
* In a toy, a program that changes of user, nginx or postgres, wants *newuidmap* on the host (:doc:`cloonix-toy`).
* A script of yours in place of its program, started by root with the variables of the image: *start=./mine.sh*,
  as *docker run --entrypoint*. *init=./mine.sh* makes it the first program of the container, for an image that
  brings its own systemd: the script ends by *exec /sbin/init*. Not in a toy, whose containers have no cgroup.


The delivered images
====================

**The distributions**, as a container and as a machine: debian (*trixie*), ubuntu (*resolute*), fedora, rocky,
opensuse (*leap*), arch, alpine. *trixie_systemd* is the container with an init.

**The desktops**, machines with firefox, chromium and epiphany, or epiphany alone on ubuntu. Open them by
*Desktop* on the canvas.

**The images of the demos**: *trixie* with one piece of software, *frr_trixie*, *wg_trixie*, *dns_trixie*. No
configuration is in them: the demos write it.

The machines log in as *root*, password *root*, on the console; the desktops as *user*, password *user*.

A container looks for its packages at the public address of its distribution, through a nat. A machine looks at
*http://10.117.0.1/<distro>*, a mirror on the host: with no mirror there, write the public address in it, for debian::

    cloonix cli nemo ssh vm1 "echo 'deb http://deb.debian.org/debian trixie main' > /etc/apt/sources.list"


An image of your own
====================

**A container** is any directory that holds the root of a linux, */usr*, */etc*, */bin* with its *sh*, or a *.tar.gz* of
one; an */sbin/init* serves only with *CLOONIX_WITH_SYSTEMD=1*. Its owner does not matter: it is
seen as the root of the container. The other files belong to the ids 1 to 65535 of a range that starts at the owner of the
directory; one outside that range shows as *nobody:nogroup*, and the container cannot write it.

**A virtual machine** is a qcow2 with:

* a gpt or a dos partition table, or none;
* an ext2, ext3 or ext4 file-system that holds */boot*, or the vfat of a systemd-boot; xfs and btrfs are refused there;
* in it, a *grub.cfg* or */boot/loader/entries*: the default entry is started, the one of *grub-set-default* included;
* a kernel with virtio-pci and virtio-blk;
* *qemu-guest-agent* installed and enabled, for *ssh*; else *--no_qemu_ga* in its *add*, and the *Console*.

Many cloud images are right as they are. A qcow2 that is encrypted, or compressed with zstd, is refused.

To build the delivered images again from the distributions: the `developer book
<../../build-dev/doc/building.html>`_.
