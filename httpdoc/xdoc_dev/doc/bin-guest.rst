=======================
The guest-side binaries
=======================

.. container:: inshort l2

   **The processes.** The guest side: cloonix-kvm, cloonix-box, dtach, and the insider
   agents. **Read before:** :doc:`suid-power`.

.. image:: /svg/guest_bins.svg
   :align: center
   :width: 100%

cloonix-kvm
===========

*cloonsrc/kvm*, some 7500 lines, the libc its one library: a machine that runs
a linux and nothing else, on the */dev/kvm* of the host::

    cloonix-kvm <vm> mem=<MB> cpus=<nb> run=<uid>:<gid> net=<namespace>
        disk=<image> | kept=<image>         written in its overlay, or itself
        more=<image> read=<image>           an added disk, a disk read only
        eth=<tap>,<mac>[,plain]             plain: finished frames of the mtu
        port=<name>,<socket>                a virtio serial port
        screen=<socket> order=<socket> log=<file> pid=<file>
        [noreboot]                          a reset ends it
    cloonix-kvm copy <image> <new qcow2>    a qcow2 or a raw image, compacted

::

    kvm.c        the line, the memory, the loop, the reset
    boot.c       the kernel of the image, put in the memory, started in 64 bits
    ext4.c       the reader of the file-system that holds it
    vfat.c       the same for the efi partition of a systemd-boot
    cpu.c        the vcpus, a thread each, their cpuid and registers
    acpi.c       the tables: cpus, pci, power off
    legacy.c     the serial line, the power off, the reset
    pci.c        a bus of virtio devices, msi-x alone
    virtio.c     the queues; v_blk.c v_net.c v_ports.c v_screen.c v_input.c
    image.c      qcow2: overlay, backing file, copy, save of a running disk
    inflate.c    the deflate of its compressed clusters
    order.c      the order socket
    jail.c       what is left to the program once it runs
    stats.c      its counters, a file beside its sockets

**The start.** No bios, no bootloader: *boot.c* reads the partition table and
the ext4 of the image, or its vfat when no ext4 has a kernel, takes the default
entry of *grub.cfg* or of
*/boot/loader/entries*, the one its *grubenv* saved included (*menu_read()*),
else the first of the one, the newest of the other, and starts its kernel with its initrd, the pieces of
it one behind the other, and its command line, by the 64 bit entry of the boot
protocol of linux. A guest that reboots
has the kernel its *grub.cfg* names then: the program execs itself, its
sockets, its taps and its disks kept (*fd_keep()*), its threads ended first
(*threads_end()*), and reads the image again. The initrd is read at its place in the
memory of the guest. What an image makes it read before its start is bounded, four times
the longest file (*boot_read()*).

**What holds it.** The guest is somebody else's: each word it writes in a ring,
in a register, in its own file-system is checked, read once, bounded by its
memory. Should one of these checks fail, the program that runs a kvm has little
to give:

- root is left as soon as the taps are open, before the first byte of an image
  is read (*root_left()* of *kvm.c*); no program it would start gets it back
  (*no_new_privs*).
- Once its files are open and before it looks for a kernel in the disk, a
  filter of system calls is set (*calls_left()* of *jail.c*), the same for all
  its threads, kept over the resets: no socket made nor connected, no process
  made, held or signalled, no file changed, removed, renamed; a file opened to
  be written is a new one only, that of a save. A call refused is an ERROR of
  the syslog with its number, and the machine goes on.
- With landlock, linux 5.13, no file can be opened to be read but those of
  */usr*, */lib* and */etc*, where its libraries are (*files_left()*). The
  disks and what lies under them are open already, and stay so over a reset.

A name that an image gives to what lies under it is followed when the file is
a disk, by its first bytes: a qcow2, partitions, an ext4, an xfs, or blank, as
a lvm or a btrfs is. A key of the user is none (*is_disk()* of *image.c*). The
tables of a qcow2 are bounded (*L1_MAX*, *L2_MAX*), as are the kernel and the
initrd by the memory of the guest, and the pictures of its display
(*PARTS_MAX*).

*check_kvm.py* plays */dev/kvm* and tries all this from inside the program,
before and after a reset; *check_disk.py* gives the images; the targets
*virtio*, *race*, *pci* and *image* of *fuzz.sh* are the guest that lies.

**Its counters** (*stats.c*): *vm<id>_stats* beside its sockets, a line for
each part, words and numbers, written each second when one has changed. *boot*:
the ms from the start of the program to its files open, the kernel in memory,
the first exit, the driver of the disk, the agent. *cpu<n>*: the exits for a
port, for the memory of a device, for a signal, and the time of one in 64.
*disk<n>_q<n>* and the other queues: its doorbell, the times it was looked at,
the chains, the times all were waiting, the interrupts and those the driver
did not want, the bytes each way, the time of its thread. *port<n>*: the pieces
read from doorways and sent to it, its socket full, no buffer of the guest.
The queues of an eth are those of vhost, in the kernel: nothing of them is
there. *flowprof.py* reads it around a flow.

**Its disks.** A queue and a thread for each vcpu, four at most. The image,
read only and the same for many kvm, and the overlay that goes with it are in
the page cache of the host, the flushes of the guest not passed on: as a cnt
in its tmpfs, a guest never waits for the disk of the host, and what a deleted
kvm had written is mostly never written. The flushes of a *--persistent*
disk are honoured. A disk open for writing is locked (*flock*), as what lies
under an overlay is for reading: a second machine that would ruin it is
refused at its start. A cluster compressed by deflate is read by *packed_read()*,
the last ones opened kept; written, it takes a new cluster, plain. What a guest
gives back, *fstrim* or *mkfs*, is given back to the host, a hole in the file
(*image_zero()*), never in a disk under it, nor in a cluster that a save reads
yet. When the host has no room left, the write waits, and the guest with it: it
is tried again each second, a KERR when it begins and one when it goes on
(*written()* of *v_blk.c*).

**Its network.** Each eth is the vhost of the kernel on a tap of the
namespace of the net: no frame crosses the program. The doorbell of a queue is
a port turned into an eventfd by kvm, the interrupt an eventfd too: neither
comes back to user space. Before it sleeps, vhost looks for the next frame
50 us on the queue the guest sends by (*POLL_TX_US*), 10 us on the one it
receives by (*POLL_RX_US*).

**The order socket** (*kvm_order.c* of the switch, *order.c*). A line is
*<id> hello*, *link <n> up|down*, *save <path>* or *reset*, its answer *<id>
ok* or *<id> ko <why>*; *event reset* and *event off* come by themselves. The
ok of an *add kvm* waits for the one of *hello*. The guest agent inside,
*qga*, is another matter: *qga_dialog.c*, on a virtio port, is how cloonix
knows a guest has booted and how it writes the launcher in. The qcow2 overlay
is made by *qcow2_hdr.c* of the switch.

**A save** (*image.c*): the disk is frozen for the time to note where each
cluster is; the guest goes on, a cluster it writes is copied away first if the
save has not passed there; the result is one qcow2 with nothing under it. The
file has its name once it is whole and synced (*O_TMPFILE*, *linkat*), then its
ok is given: a save cut by the end of the machine leaves no file.

**Its screen.** A virtio-gpu of 2D and an rfb server for the noVNC of the
canvas, which holds what this server does and no more: raw and hextile, no
password, no clipboard. The tiles whose pixels changed are sent, in hextile.
*debug/sub_desktop.py* plays that page with no kvm. A keyboard and a
tablet, virtio too, take the codes of the keys as the browser has them, so the
layout is the one set in the guest.

**What it says** is a KERR line of the net and of *dtach/<vm>.stderr*, the
machine named first. One that ends at its start or dies without a guest
shutdown is reported with the last line it wrote there
(*utils_kvm_said()* of *utils_cmd_line_maker.c*).

**The launch of the agent** (*qga_dialog.c*): ping, sync, the script
written, run by */bin/sh*, its end asked. Each request leaves at once behind
the answer of the last; the beat of 100 ms is for what waits, the pings of a
guest that boots and the end of the script. *cli <net> why <kvm>* says the
step.


cloonix-box
===========

*cloonsrc/box*, some 1200 lines: what makes a container, and a
toy, by the system calls of the kernel alone, no library but the libc::

    cloonix-box create <file> <pid file>    made, its first process waiting
    kill -USR1 <pid>                        its program starts
    cloonix-box exec <pid> <program> ...    one more process in it, on the
                                            terminal of the caller

A line of *<file>* is a word and what it sets, the mounts done in their
order::

    net <net>                               the net its KERR lines name
    root <directory>                        the root file-system
    uid <inside> <outside> <count>          the maps of a user namespace,
    gid <inside> <outside> <count>          none: it stays in the one around
    cgroup <path> <uid> <gid>               its cgroup, given to its root
    mount <type> <place> <flags> <data> [rshared]
    bind <source> <place> [ro]
    mask <path>  ro <path>                  not to be read, not to be written
    sysctl <path under /proc/sys> <value>
    env <name>=<value>  arg <word>  cwd <directory>
    host <name>  nofile <soft> <hard>  shared  quiet

*create()* clones the first process in its namespaces, writes the maps, itself
or by *newuidmap* for a simple user, puts it in its cgroup, and waits;
*inside()* does the rest in the box: the sources of the binds, opened by its
root (*sources_open()*), the mounts, looked for under the root whatever the
links of the image say (*openat2*, *RESOLVE_IN_ROOT*), the devices of the host
a container may have, *pivot_root*, the capabilities. What fails comes back on the stderr
of *create* with its exit status 1, and suid-power writes it in its own
ERROR; once the box waits, in the syslog. suid-power runs *create - -*: the
orders by its stdin, the pid by its stdout, no file between.

**What holds it.** The root of a container is the user of the net on the host,
in a user namespace, and has every capability of that namespace: it mounts, it
makes namespaces, it runs a whole cloonix. What it has not:

- A new right: *no_new_privs* (*box_privileges()*), so nothing by a setuid
  program.
- The files its user could not open. Being opened from inside, a volume keeps
  what the host set on it: a container cannot mount again with devices, setuid
  programs or writes what the host mounts without.
- A device: it can make none, its root is *nodev*, it has the few of the host
  bound in */dev*. */proc/kcore*, */proc/keys*, */sys/firmware* and
  others are masked, */proc/sysrq-trigger*, */proc/irq* and others not to be
  written (*BOX_COMMON* of *suid_power*).
- The system calls of a list, *g_refused* of *box_calls.c*, by their numbers of
  64 and of 32 bits, x32 refused whole: the modules, kexec, the ports of the
  cpu, the swap, the clock, the accounting, the quotas, *open_by_handle_at*,
  the log of the kernel, *userfaultfd*, *perf_event_open*, io_uring, the keys.
- 19 families of sockets, *g_families*: those of no network namespace, for
  which the host would load a module, and AF_ALG and AF_VSOCK, which reach the
  host. By *socketcall()* a program of 32 bits still asks for them.

iwd, which wants AF_ALG and the keys, does not run in a container; hostapd and
wpa_supplicant do without.

It is a list of what is refused, where *cloonix-kvm* has one of what is allowed:
a container runs any program. It holds in a privileged container too, that of a
toy. *sub_escape_cnt.py* plays each of these ways out from a container.


cloonix-dtach
=============

*cloonsrc/dtach* keeps a program attached to a pty alive when
nobody watches: a console survives its browser tab. The socket per session
is in the work directory, *utils_get_dtach_sock_path* for a kvm, *cnt_<n>*
made by suid-power for a cnt. *web_pty.c* runs *cloonix-dtach -a <sock>*
under *forkpty*, not setuid, as the user.

The pty is read on whatever its clients do: each attached client is given
what its socket takes, the rest lost for it, and told in its next output,
*[dtach: N bytes of the console lost, this console did not read them]*. A
console that does not read never holds the program: the serial port of a
kvm, whose kernel waits on each character of a console line with its
interrupts off, the whole guest with it. The last 2 KB of the output are in
*<sock>.tail*, rewritten at most once a second and at the end, kept after
the program: the warning of an agent that does not start quotes its last
two lines, *Its console ends: "..."* (*console_end()* of *qga_dialog.c*).
*sub_kvm_console.py* writes 400 KB on the serial port of a kvm under a
client that reads nothing.


The insider agents
==================

*cloonsrc/insider_agents* holds the sources and *cmd_mk_iso*::

    cloonix_agent          the agent, and cloonix_cxp_serv.c, the exec server
    init_starter           cloonixsbininit, pid 1 of a cnt

They are one program, static: nothing of the guest is used, neither its libc nor its loader. It is the exec server under
the name *cloonix-cxp-srv*, a link to it, the agent under *cloonix-agent*. What it takes of the libc is in it, so it
keeps away from what is large there, *sscanf* and the local time: *scan_numbers()* reads its numbers, the log daemon of
the guest dates its lines, and the times of its TRACE lines are those of UTC (*GUEST_AGENT*). One disc for the kvm and a directory for the
cnt, each checked to carry its own and not the other's::

    insider_agent_x86_64.iso        SIDE="main_kvm.c wifi.c hwsim_nl.c radio_wifi.c bt.c"
    insider_agent_cnt/              SIDE="main_cnt.c wifi_none.c bt_none.c small_ip.c"

*SIDE* is the variable of the agent Makefile: *main_kvm.c* opens the virtio
port, *main_cnt.c* accepts on */cloonixmnt/mountbear/sock*, the dir
*sock/cnt_<name>* of the work dir bound there, in memory
(*box_utils_mountsock*); *wifi.c* is the
hwsim medium of a kvm, *wifi_none.c* answers that there is no radio;
*bt.c* the controller of a bt behind */dev/vhci*, *bt_none.c* answers that
there is none.

The disc is the last *read=* of the line of a kvm (*kvm_automaton.c*). For a
cnt, each file of *insider_agent_cnt* is bound read only in
*cnf_fs*; no iso is read. *cmd_mk_iso* refuses to produce a disc with a missing agent.

The exec server runs what it is asked as root: its socket and the one that
takes its KERR lines, in */cloonixmnt/tmp*, are open to root alone
(*listen_unix()* of *cloonix_cxp_serv.c*), a simple user of a guest is refused
there (*sub_guest_users.py*).

The agent is built in the same pass as the server and shipped beside it, in
*insider_agents*, and a guest image carries no cloonix. So there is no
version check on the agent channel; the doors port logs a version
difference for a separately installed client and lets it through.

An image with no ip, a program under its uid
--------------------------------------------

Most images of docker have no *ip* and name the uid their program runs under.
The agent of a cnt gives both, and the owners of the files, by its name or its
first argument::

    /usr/bin/ip -> /cloonixmnt/cnf_fs/cloonix-agent
    /cloonixmnt/cnf_fs/cloonix-agent as <uid>:<gid>[,<gid>...] <program> [args...]
    /cloonixmnt/cnf_fs/cloonix-agent own <file>

*cloonixsbininit* makes the link when the image has no *ip* in */sbin*,
*/usr/sbin*, */bin* nor */usr/bin*. *small_ip.c* takes, by rtnetlink::

    ip [-4|-6] [-br] [-o] ...
    link  set [dev] X up|down|mtu N      show [dev X]
    addr  add|replace|del A/M [brd +] dev X
          flush|show [dev X] [scope global|link|host]
    route add|del|replace|show default|P/M [via G] [dev X]

with the abbreviations, the text, the refusals and the exit code 2 of
iproute2. Any other word is refused, exit code 1, the word named and the
install of iproute2 advised. It is a command: it answers on its stderr, never
by a KERR.

*as* sets the groups, the gid and the uid, gives the program its stdout and its
stderr, which it may open again as */dev/stdout*, a device excepted, and
executes it: exit code 127 when it is not found, 126 when it cannot be
executed.

*own* reads lines *<uid> <gid> <mode in octal> <path>*: the owner, then the
mode when the path is not a link. A file already right is not touched, the
overlay would copy it whole. A path missing is passed over; what else fails is
counted on one line of its stderr, with the first path and its reason, exit
code 1.

*cloonixsbininit* writes the name of the container in its */etc/hosts*, as
127.0.1.1, when it is not there: a program that asks its own name, *python3 -m
http.server* before it listens, waits for no name server.

The executable file */etc/cloonix_start* of an image is started once by
*cloonixsbininit*, with no systemd, after the syslog daemon, with the
environment of pid 1, *startup_env=* in it. Its output, then one line with its
exit code, go to */var/log/cloonix_start.log*. *startup_env=CLOONIX_START=0*
leaves it alone, one line there says so.
