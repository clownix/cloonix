=========================================
Things set aside: systemd inside the toy
=========================================

.. container:: inshort l3

   **The work on it.** A service set aside, systemd as the first process of a container of a toy, and
   the architecture that would bring it back. **Read before:** :doc:`suid-power`,
   :doc:`starved-proxymous`.

*startup_env="CLOONIX_WITH_SYSTEMD=1"* starts the init of the image as pid 1 of a container. In the bundle it
works. In a toy the container starts without it, and says why::

    cloonix cli nemo ssh c1 "cat /run/cloonix_no_systemd"
    CLOONIX_WITH_SYSTEMD=1 asked, but /sys/fs/cgroup is not writable here: systemd cannot run, started without it


Why it went
===========

systemd keeps track of its services by a sub-folder of its cgroup for each: with no cgroup it may write in, it
stops at boot. A plain user has none. On a machine with systemd his *user manager* can give him one,
**delegated**, asked on the user bus, */run/user/<uid>/bus*; alpine has neither.

Until September 2026 the toy asked for such a cgroup and lived in it, *cloonix-proxymous* left outside. Under load, on one
kernel, proxymous got no cpu any more: :doc:`starved-proxymous`. Now both halves are in the cgroup of the shell, which
belongs to root, so nothing can be written there.

A user can ask for a delegated cgroup himself, the whole toy in it::

    systemd-run --user --scope -p Delegate=yes ./nemocmd start


The architecture that would bring it back
=========================================

**One delegated cgroup that holds the whole toy, proxymous included**: one, so the kernel shares the cpus between
processes and starves none; delegated, so systemd can write in it.

.. image:: /svg/cgroup_scope.svg
   :align: center
   :width: 100%

*nemocmd start* would run first a small program of the toy, **toyscope**, which does what the *systemd-run* above does,
since cloonix runs no command of the host: it asks the user manager for *toy-nemo.scope*, is moved in it, then starts
proxymous and the box. The rest is inheritance: a process is born in the cgroup of its parent. With no user bus it starts
the same two things, and a container says that it has no systemd, as today.

To write: about a hundred lines of C, *StartTransientUnit* of *org.freedesktop.systemd1.Manager* with *PIDs* and *Delegate*,
by the *sd-bus* of the *libsystemd* of cloonfs; its place in *create_toy_targz.sh*, one line of *setup.sh*. The probe of
*cloonixsbininit* and the test, *sub_systemd_image.py*, exist.

To see on real machines first:

* that the user manager may move a process out of *session-<n>.scope*, a cgroup of root, on each of the six distributions with
  systemd. The answer must name a cgroup under *user@<uid>.service*::

      systemd-run --user --scope -p Delegate=yes cat /proc/self/cgroup

* that systemd in the container takes a cgroup that already holds processes: the kernel refuses to account for its
  sub-folders then;
* that the storm still passes on rocky, proxymous inside.
