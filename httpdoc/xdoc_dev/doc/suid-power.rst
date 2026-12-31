==========================================
cloonix-suid-power, the privilege boundary
==========================================

.. container:: inshort l2

   **The processes.** The one setuid binary: how it makes a container, its
   console socket, the uid map, the owner of an image, its guards. **Read
   before:** :doc:`rpc`.

One binary of the delivery is setuid root, and every operation the kernel
refuses to an ordinary user happens here. Source: *cloonsrc/suid_power*.
One process per net, started by the main server, dying with it.

.. image:: /svg/suid_power.svg
   :align: center
   :width: 100%

It is one long-lived process behind one unix socket in the work directory of the net, not a setuid helper per
operation. The socket is 0600, in a directory 0700, and the kernel says who connects (*SO_PEERCRED*,
*peer_uid_is_owner()*): the owner of the net or root, no other. Its whole interface is the vocabulary below.


The vocabulary
==============

Requests, one text line each on the rpc::

    cloonsuid_req_launch      name=%s vm_id=%d dtach=%s argc=%d: ...   start a cloonix-kvm
    cloonsuid_req_vm_kill
    cloonsuid_req_pid_kill
    cloonsuid_req_phy         the nics of the host, those with a device: info_phy, offered by tab and canvas
    cloonsuid_req_known       name=%s vm_id=%d pid=%d: a kvm that a suid-power now gone has started
    cloonsuid_req_ns_pid      name=%s pid=%d: one process of the net, for the namespaces
    cloonsuid_req_ns_go       mark=%d: read /proc/<pid>/ns of the pids received, a line for each
    cloonsuid_req_spawn       start a helper: lan, snf, a2b, sat, lte, c2c, nat, bt-air
    cloonsuid_req_suidroot
    cloonsuid_air_cnt         name=%s idx=%d air=%s: a cnt radio onto an air, "-" none
    cloonsuid_air_kvm         name=%s idx=%d mac=%s air=%s: a kvm radio, made the first time
    cloonsuid_air_kvm_del     name=%s: the radios of a kvm that died
    cloonsuid_air_snf         air=%s on=%d: the capture of an air, snf/<air>_0_pcap_sock
    cloonsuid_air_map _env _show   id=%d ...: the map, in the chapter of the air
    cloonsuid_box_create      name=%s vm_id=%d bulk=%s image=%s ...: a container, whole
    cloonsuid_box_known       the same line: a container that a suid-power now gone has made
    cloonsuid_box_delete      name=%s
    cloonsuid_box_update      name=%s cpu=%d ram=%d: the caps of a running container

Answers::

    cloonsuid_resp_launch_vm_ok   cloonsuid_resp_launch_vm_ko
    cloonsuid_resp_pid_ok         cloonsuid_resp_pid_ko
    cloonsuid_resp_phy
    cloonsuid_resp_ns_line        cloonsuid_resp_ns_end      the lines of dump namespaces
    cloonsuid_resp_suidroot_ok    cloonsuid_resp_suidroot_ko
    cloonsuid_air_cnt_resp_ok     cloonsuid_air_cnt_resp_ko
    cloonsuid_air_kvm_resp_ok     cloonsuid_air_kvm_resp_ko
    cloonsuid_air_snf_resp        cloonsuid_air_map_resp _env_resp _show_resp
    cloonsuid_box_create_resp_ok  cloonsuid_box_create_resp_ko     its pid, or the reason
    cloonsuid_box_delete_resp_ok
    cloonsuid_box_update_resp_ok  cloonsuid_box_update_resp_ko
    cloonsuid_box_killed          a container whose first process died, unasked
    cloonsuid_trace               a line for trace box or trace nspace

An image given as a tar.gz is extracted before, by the main server as the user (*targz.c*).


What it runs
============

The programs of cloonix and no other: *cloonix-box*, *cloonix-kvm* under its
dtach, the helpers of *cloonsuid_req_spawn*. No shell and no tool of a
distribution is run as root: *execute_cmd()* of *utils.c* cuts the line in its
words, runs the first with the others, waits 6 s at most, and logs what a
failed one said. The rest is asked of the kernel: a radio is moved by *vwifi_radio_move()*;
the generic netlink of the radios is
*glob_include/hwsim_nl.c*, shared with the agent of the kvm guests. It links
no library but the libc.

A *cloonix-suid-power* that is not setuid root, its files copied or chowned,
is said by *cloonix start*, with the two lines that repair it.


Making a container
==================

.. image:: /svg/box_steps.svg
   :align: center
   :width: 100%

One request makes it, one answer says it runs: *cloonsuid_box_create* has its image, its macs, its variables, its volumes. The
loop reads and checks the request (*create_read()* of *box.c*), then a child does the work, *box_utils_make()*, so that nobody waits
for it. The loop hears the end of the child, and later that of the container, by a *pidfd*: no timer looks for them. The child:

1. takes away what a container of the same name left, its processes, its eths;
2. makes the root: the image of bulk read-only below, a writable layer in a *tmpfs* above, an overlay. Twenty containers share
   one image;
3. gives *cloonix-box create* its orders, a line each (*box_utils_cnf()*), a read-only bind for each file of the agent among them. rp_filter is 0 among them: a new namespace takes the
   ipv4 settings of the host, 2 on systemd distributions, which drops what enters through an interface without address, a VRF
   device. The box answers a pid, whose first process waits: the handle on every namespace. It is sent to the loop by a pipe, so
   that a step that fails after it still has something to kill. The box is *nice* *CNT_NICE* (10) above the daemons
   (:doc:`starved-proxymous`);
4. names the namespace of that pid (*netns_file_make()*), and asks the kernel for each veth whole, one end in the net, the other in
   the container, before anything runs inside (*cnt_eths_make()*).

Then the loop has the radios made, if any, and a second child starts the program by a SIGUSR1 (*box_utils_start()*): its answer
waits until the command line of the pid is that of the program. A step that fails has all of it unmade, then the create refused with
the reason.

**The delete** is a SIGKILL to that pid, the kernel ends the others with it, then a child that waits for the end and takes away the
cgroup, the namespace, the mounts, the files; the eths go beside, the kernel wants 10 to 20 ms for them (*box_utils_unmake()*). Asked while
a child makes the container, it waits for the end of that child. At the stop of the net all the containers are unmade at once
(*box_kill_all()*).


The console socket
==================

Entering a container's namespaces needs root. The gui server asks on
*CONSOLE_SOCK* in the work directory, one line, *console_box
name=<guest>*; what is forked is a dtach session running *cloonix-box exec
<pid> /bin/sh*, at the nice of the container, and the reply names the
socket to attach to. The socket is
chowned to the caller, 0600; the attach is an ordinary *dtach -a* as the
user. A second request for the same container gets the existing socket.


The uid map
===========

Container uid 0 maps to the user running cloonix -- the caller uid of
*cloonix-suid-power*, not the owner of the image -- and container 1 upward
to that user's subuid window, added to */etc/subuid* and */etc/subgid* by
*tar_img.c* when it is missing. The image is not chowned: *idmap.c* mounts
it on *<cnt>/lower* through a user namespace that maps its owner to the
caller and the owner's window to the caller's (*open_tree*,
*mount_setattr* with *MOUNT_ATTR_IDMAP*, *move_mount*; kernel 5.19 or later
for the overlay on it). Non persistent, the overlay's lower is that mount,
made read only in the same call (*idmap_mount_ro*, *MOUNT_ATTR_RDONLY*): the
modes of an image are the guest's and cannot protect it, the mount does,
which is what keeps a *_targz* tree equal to its tar.gz;
persistent, that mount is the rootfs (*idmap_mount*) and writes reach bulk
translated back. A file whose owner or group is outside the map
shows as *nobody:nogroup*, and container root can neither write, chown nor
list it whatever *CapEff* says; *setgroups* is denied for the life of the
namespace; *chown* to an unmapped id answers EINVAL.

In the two cases the root of a container is without devices (*MOUNT_ATTR_NODEV*, *MS_NODEV*). What is
written for a guest in the directory of its container is 0644, its
directories 0755, and */cloonixmnt/tmp* and that of the agent socket 0700:
the simple users of a container write nothing there.

The box makes no device: it binds those of the host a container may have,
*g_dev* of *box/src/box.c*. One rule of its cgroup (*box_cgroup.c*) refuses a write in
*/dev/rfkill*: hostapd and wpa_supplicant read the radio state there, and
rfkill has no namespace, a write would block the host's radios.

A privileged container is one whose *box.cnf* has neither *uid* nor *cgroup*
line. Container root is then the root of what is around it, and there is no
limit but the system calls refused by *box_calls.c* (:doc:`bin-guest`).
The namespace report of *trace nspace* has no *user* line for one. No
client flag asks for it: it exists for the toy alone, where the
promotion below makes every container one, and *box.c* refuses the bit
outside the toy.


The owner of an image
=====================

*users_of()* of *tar_img.c* takes the uid of the caller, never the
owner of the image: *idmap.c* reads the owner off the tree (*tree_owner*)
and builds the user namespace that maps that owner to the caller, so an
image unpacked with sudo, by another user, or copied from another machine
runs as it is and is never chowned. uid 0 as caller means the toy, whose
own box maps one uid::

    uid 0 __USER_UID__ 1

and the promotion to privileged in *box.c* is that path.

The image of a container is held by a *flock* on its directory (*held_by_another()*), shared, or alone when the container
is persistent: two nets of the machine do not write in one image, the second is refused.

A missing image is refused in the switch, *image_missing* in
*recv_from_client.c*, before *cloonsuid_box_create* is sent: the
client gets the reason at once and suid-power is not asked. The refusal
gives the *cloonix get* that fetches it and its builder of *vm_create*.


The guards
==========

Everything that reaches this process comes from the net owner, an account
that is not root, and *guard.c* is where each root action is bounded to
what that account could do alone. One function per shape of argument:

============================  ===============================================
guard                         what it decides
============================  ===============================================
*guard_group_allows*          at start: the caller is root or a member of
                              the group *cloonix*, read from */etc/group* with
                              *getgrouplist*, not from the process
                              credentials, so a *usermod* is effective
                              without a new login; no group, no gate
*guard_path_in_root*          absolute, no *..*, under
                              */var/lib/cloonix/<net>*: the dtach socket,
                              the sockets of a kvm, its log
*guard_caller_can_access*     as the caller, *faccessat()* with *AT_EACCESS*,
                              root again: can the caller open this file; an
                              absent file is judged by its directory
*guard_mount_point*           a directory of the caller to mount on, opened
                              and given as */proc/self/fd/<n>*: a link put
                              there meanwhile changes nothing
*guard_launch_line*           the line of a machine: pinned dtach, *-n*, its
                              socket in root, pinned cloonix-kvm, a name;
                              *net=* the namespace of this net and *run=*
                              the caller, both there
*guard_kvm_word*              each other word of it, by its key: a disk the
                              caller can open, a socket or a log in root, a
                              value without a slash; a key not known is
                              refused
*guard_pid_is_callers*        the pid's real uid is the caller, or its
                              command line names the net directory
============================  ===============================================

Outside *guard.c*: *spawn_bin_allowed* pins the eight helpers against
*pthexec_usr_libexec_cloonix()*, whose first two words are this net and a path
of it; *main* refuses an *argv[3]* that differs from the bin dir and an
*argv[2]* that is not */var/lib/cloonix/<net>*; *erase_workdir* removes a
directory the caller owns; *box.c* refuses a privileged container outside the
toy, whoever asks; *image_allowed* in *idmap.c* mounts a tree of the bulk or
one of the caller, no other.

The directory of the net is the caller's, a symbolic link can be anywhere in
it. *cloonix_as_caller(1)*, *glob_include/name_sane.c*, sets the fsuid and the
fsgid to those of the caller around each *mkdir*, *open*, *bind*, *unlink* or
*chmod* done there by a path, *cloonix_as_caller(0)* gives root back; the
programs started as root do the same, told by *CLOONIX_CALLER_UID* and
*CLOONIX_CALLER_GID*, and nothing else of the environment of the caller goes
to them (*env_clean*). *rm_tree_at* in *file_read_write.c* of the io library
erases by descriptors: *openat2* with *RESOLVE_NO_XDEV*, no link followed, no
mount entered. The main server erases with it too: the root of a persistent
container is a directory of the user, mounted in that of the net.

*cloonix-kvm* gets *run=<uid>:<gid>*: root is for its taps, *root_left()* then
takes these rights before it opens a file of its line. The helpers other than cloonix-lan call
*cloonix_drop_root()* from *glob_include/name_sane.c* right after their
tap is open: *setgroups*, *setresgid*, *setresuid* to the caller; their
*suidroot* answer is a handshake and takes nothing. None keeps a capability.

No shell and no script is run as root for a machine: the words of the line go
to the *execv* of dtach as they were read.

*debug/sub_suid_refusals.py* looks at all this as an account of the machine
would: one setuid program in the install, the modes and the owners of the
directories and of the sockets, a few hostile names given to the client.


Names that become paths
=======================

*name_is_sane()* and *path_is_sane()* in *glob_include/name_sane.c*,
compiled into every binary: a name is letters, digits, underscore, dash,
dot, no *..*, no leading dash or dot; a path is absolute, *..* refused in it. Every
argument that becomes a path is checked before it does, in suid-power and
in the helpers alike. *erase_workdir*, a verb of this binary
that removes */var/lib/cloonix/<net>*, checks its argument the same way.


In the rootless installation
============================

.. image:: /svg/namespaces.svg
   :align: center
   :width: 100%

The binary is not setuid there: it is root inside the box that wraps
cloonix, and root inside that namespace is your uid on the disk. Same code,
same verbs.
