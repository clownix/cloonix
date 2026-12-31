#!/usr/bin/env python3
"""systemd - a container with an init beside two without, and what it costs.

    ./systemd.py [net]                  default net: nemo

A cloonix container runs no init unless it asks for one::

      sysd1 ---- lan1 ---- plain1
    10.0.0.1             10.0.0.2
        |
       lan1 ---- plain2
               10.0.0.3

sysd1 is created on the image trixie_systemd with
startup_env=CLOONIX_WITH_SYSTEMD=1, the other two with nothing extra: no
systemd is the default, and no flag says so.

  ACT 1  the three containers, the lan, the addresses
  ACT 2  the ping, which works for all three
  ACT 3  the difference, read from inside: pid 1, systemctl, process count
  ACT 4  the host side: the inotify instances and the limit they count against

Image: trixie_systemd for the one with init, trixie for the others
Size:  3 containers, 1 lan

WHY NO INIT BY DEFAULT
----------------------
Each systemd takes several inotify instances, counted by the kernel per
user across every container of the machine. With the debian default of
128, near the twenty-fourth container inotify_init returns EMFILE, systemd
exits, pid 1 with it, and the container disappears having logged nothing: a
soak run measured 66 of 1324 containers dying that way, between 0.2 and 4.8
seconds old. A guest that routes packets
has no use for an init.

An init is for a demonstration whose subject is a service unit: started by
systemd, ordered against another unit, socket-activated or restarted by it.
For many of them, raise the limit on the host first, and make it permanent
in /etc/sysctl.d/:

    sudo sysctl -w fs.inotify.max_user_instances=1024

Important
  trixie_systemd is a build of its own, every other cnt image being built
  without systemd; the demo stops and says so when it is absent:

    cd vm_create/cnt_kvm && ./cnt_trixie_systemd.sh
"""
import os
import subprocess
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, guarded, in_lst, need_image, run, step, story,
    wait_answer)


def inotify_picture():
    """What this user holds against the per user limit.

    Counted on the HOST and not in a container on purpose: the limit is
    per uid across every container, which is exactly why one container
    cannot see the problem it is part of.
    """
    try:
        with open("/proc/sys/fs/inotify/max_user_instances") as f:
            limit = f.read().strip()
    except OSError as err:
        limit = "unreadable (%s)" % err
    used = "?"
    try:
        out = subprocess.run(["sh", "-c",
                              "find /proc/*/fd -lname anon_inode:inotify "
                              "2>/dev/null | wc -l"],
                             capture_output=True, text=True).stdout.strip()
        used = out or "?"
    except OSError:
        pass
    story("  fs.inotify.max_user_instances = %s" % limit)
    story("  inotify instances open right now (all visible pids) = %s" % used)
    story()
    story("  The limit is counted PER USER, over every container together.")
    story("  Past it, inotify_init gives EMFILE, systemd exits, pid 1 goes")
    story("  with it, and the container disappears having logged nothing.")
    story("  To carry many of them:")
    story("sudo sysctl -w fs.inotify.max_user_instances=1024")

def main():
    step("checking the net and the images")
    # trixie_systemd is a separate build: every other cnt image is built
    # without systemd, so the plain trixie cannot show this
    need_image("trixie_systemd")
    need_image("trixie")
    story("""
      sysd1 ---- lan1 ---- plain1   (trixie_systemd, WITH systemd)
    10.0.0.1             10.0.0.2
        |
       lan1 ---- plain2   (trixie, the default: no init)
               10.0.0.3
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf sysd1 x=-190 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf plain1 x=190 y=-75
cloonix cli {NET} cnf plain2 x=190 y=75
cloonix cli {NET} cnf plain1 eth0 angle=248
cloonix cli {NET} cnf plain2 eth0 angle=292
cloonix cli {NET} cnf sysd1 eth0 angle=90
""")

    step("ACT 1: the containers")
    # the one with an init is the ONLY one given anything
    run(f"""
cloonix cli {NET} add cnt sysd1 eth=1 trixie_systemd startup_env=CLOONIX_WITH_SYSTEMD=1
cloonix cli {NET} add cnt plain1 eth=1 trixie
cloonix cli {NET} add cnt plain2 eth=1 trixie
cloonix cli {NET} plug sysd1 eth0 lan1
cloonix cli {NET} plug plain1 eth0 lan1
cloonix cli {NET} plug plain2 eth0 lan1
""")
    try:
        wait_answer("sysd1")
        wait_answer("plain1")
        wait_answer("plain2")
    except RuntimeError as err:
        sys.exit("%s.\n"
                 "  A container that runs systemd and dies at once is\n"
                 "  the inotify limit -- see ACT 4 of this demo and\n"
                 "  fs.inotify.max_user_instances on the host." % err)
    run(f"""
cloonix cli {NET} ssh sysd1 "ip addr add 10.0.0.1/24 dev eth0"
cloonix cli {NET} ssh sysd1 "ip link set dev eth0 up"
cloonix cli {NET} ssh plain1 "ip addr add 10.0.0.2/24 dev eth0"
cloonix cli {NET} ssh plain1 "ip link set dev eth0 up"
cloonix cli {NET} ssh plain2 "ip addr add 10.0.0.3/24 dev eth0"
cloonix cli {NET} ssh plain2 "ip link set dev eth0 up"
""")
    story('  sysd1 created with startup_env=CLOONIX_WITH_SYSTEMD=1')
    story('  plain1 and plain2 created with nothing extra -- that is the default')

    step("ACT 2: the ping")
    ok1 = not run(f'cloonix cli {NET} ssh sysd1 "ping -c 5 -W 2 10.0.0.2"', check=False).returncode
    ok2 = not run(f'cloonix cli {NET} ssh plain1 "ping -c 5 -W 2 10.0.0.3"', check=False).returncode
    ok3 = not run(f'cloonix cli {NET} ssh plain2 "ping -c 5 -W 2 10.0.0.1"', check=False).returncode
    story("  sysd1    -> plain1   %s" % ("ok" if ok1 else "NO REPLY"))
    story("  plain1   -> plain2   %s" % ("ok" if ok2 else "NO REPLY"))
    story("  plain2   -> sysd1    %s" % ("ok" if ok3 else "NO REPLY"))
    if ok1 and ok2 and ok3:
        story("  An init changes what runs inside, not whether it is on the")
        story("  lan. Both kinds are ordinary cloonix containers.")

    step("ACT 3: the difference, from inside each one")
    rows = []
    comm = run(f'cloonix cli {NET} ssh sysd1 "cat /proc/1/comm"', check=False).stdout.strip()
    state = run(f'cloonix cli {NET} ssh sysd1 "systemctl is-system-running 2>&1 || true"', check=False).stdout.strip()
    procs = run(f'cloonix cli {NET} ssh sysd1 "ls -d /proc/[0-9]* 2>/dev/null | wc -l"', check=False).stdout.strip()
    why = run(f'cloonix cli {NET} ssh sysd1 "cat /run/cloonix_no_systemd 2>/dev/null; true"', check=False).stdout.strip()
    rows.append(("sysd1", comm or "unreadable", state.splitlines()[0][:40] if state else "no answer", procs or "?", why))
    comm = run(f'cloonix cli {NET} ssh plain1 "cat /proc/1/comm"', check=False).stdout.strip()
    state = run(f'cloonix cli {NET} ssh plain1 "systemctl is-system-running 2>&1 || true"', check=False).stdout.strip()
    procs = run(f'cloonix cli {NET} ssh plain1 "ls -d /proc/[0-9]* 2>/dev/null | wc -l"', check=False).stdout.strip()
    why = run(f'cloonix cli {NET} ssh plain1 "cat /run/cloonix_no_systemd 2>/dev/null; true"', check=False).stdout.strip()
    rows.append(("plain1", comm or "unreadable", state.splitlines()[0][:40] if state else "no answer", procs or "?", why))
    comm = run(f'cloonix cli {NET} ssh plain2 "cat /proc/1/comm"', check=False).stdout.strip()
    state = run(f'cloonix cli {NET} ssh plain2 "systemctl is-system-running 2>&1 || true"', check=False).stdout.strip()
    procs = run(f'cloonix cli {NET} ssh plain2 "ls -d /proc/[0-9]* 2>/dev/null | wc -l"', check=False).stdout.strip()
    why = run(f'cloonix cli {NET} ssh plain2 "cat /run/cloonix_no_systemd 2>/dev/null; true"', check=False).stdout.strip()
    rows.append(("plain2", comm or "unreadable", state.splitlines()[0][:40] if state else "no answer", procs or "?", why))
    story("  %-8s %-14s %-24s %s" % ("node", "pid 1", "systemctl", "procs"))
    for node, comm, state, procs, _ in rows:
        story("  %-8s %-14s %-24s %s" % (node, comm, state, procs))
    for node, _, _, _, why in rows:
        if why:
            story("  %s: %s" % (node, why))
    story()
    story("  the same thing seen with ps, process 1 of each container,")
    story("  /proc where the image has no ps:")
    out = run(rf"""
cloonix cli {NET} ssh sysd1 "ps -o pid,user,comm,args -p 1 2>/dev/null || (echo 'PID COMM'; echo \"1 \$(cat /proc/1/comm)\")"
""", check=False).stdout
    for line in out.splitlines():
        story("      " + line)
    story()
    out = run(rf"""
cloonix cli {NET} ssh plain1 "ps -o pid,user,comm,args -p 1 2>/dev/null || (echo 'PID COMM'; echo \"1 \$(cat /proc/1/comm)\")"
""", check=False).stdout
    for line in out.splitlines():
        story("      " + line)
    story()
    out = run(rf"""
cloonix cli {NET} ssh plain2 "ps -o pid,user,comm,args -p 1 2>/dev/null || (echo 'PID COMM'; echo \"1 \$(cat /proc/1/comm)\")"
""", check=False).stdout
    for line in out.splitlines():
        story("      " + line)
    story()

    step("ACT 4: what it costs on the host")
    inotify_picture()

    story()
    story("Still running: %s" % ", ".join(
        n for n in ("sysd1", "plain1", "plain2") if in_lst(n)))
    story(f"""
cloonix cli {NET} del sysd1
cloonix cli {NET} del plain1
cloonix cli {NET} del plain2
""")

if __name__ == "__main__":
    guarded(main, ["sysd1", "plain1", "plain2"])
