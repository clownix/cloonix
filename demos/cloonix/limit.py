#!/usr/bin/env python3
"""limit - a cpu and ram cap put on a running container, and measured.

    ./limit.py [net]                    default net: nemo

Two containers from the same image, one capped, one not::

      hog ---- lan1 ---- free
    10.0.0.1          10.0.0.2
    cpu=25 ram=100    no cap

    cloonix cli nemo cnf hog cpu=25 ram=100     the cap, on a running one
    cloonix cli nemo cnf hog cpu=0 ram=0        lifted

cpu is a percent of ONE core, ram is in megabytes, 0 means no cap. The
server answers ok only after reading the cap back from the kernel's
cgroup files, so an ok is a cap that is in force.

  ACT 1  the two containers, the lan, a ping
  ACT 2  the cap, and the cgroup files inside hog that now say so
  ACT 3  cpu: a busy loop in each, the cgroup counts what it got over 5s
  ACT 4  ram: 300 M allocated in each -- hog is killed at 100 M, free is not
  ACT 5  the cap lifted, the files read again
  ACT 6  dump pid, the cost of every guest as the server sees it

A container of a toy has no cgroup and cannot be capped; the server
says so instead of pretending. So does a net whose host has no cgroup v2.


Image: trixie
Size:  2 containers, 1 lan
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, in_lst, need_image, run, step, story,
    wait_answer)


def cgroup(out, node):
    """The cpu.max and memory.max a node read in its own cgroup."""
    story("      %-5s %s" % (node, out.strip()))
    return out


def main():
    step("checking the net and the image")
    need_image("trixie")
    story("""
      hog ---- lan1 ---- free
    10.0.0.1          10.0.0.2
    cpu=25 ram=100     no cap
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf hog x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf free x=250 y=0
cloonix cli {NET} cnf hog eth0 angle=90
cloonix cli {NET} cnf free eth0 angle=270
""")

    step("ACT 1: the two containers")
    run(f"""
cloonix cli {NET} add cnt hog eth=1 trixie
cloonix cli {NET} add cnt free eth=1 trixie
cloonix cli {NET} plug hog eth0 lan1
cloonix cli {NET} plug free eth0 lan1
""")
    wait_answer("hog")
    wait_answer("free")
    run(f"""
cloonix cli {NET} ssh hog "ip addr add 10.0.0.1/24 dev eth0"
cloonix cli {NET} ssh hog "ip link set dev eth0 up"
cloonix cli {NET} ssh free "ip addr add 10.0.0.2/24 dev eth0"
cloonix cli {NET} ssh free "ip link set dev eth0 up"
""")
    r = run(f'cloonix cli {NET} ssh hog "ping -c 5 -W 2 10.0.0.2"', check=False)
    story()
    story(r.stdout)
    if r.returncode:
        failed("hog does not ping free")

    step("ACT 2: the cap on hog, cpu=25 ram=100")
    # answered ok only once the cgroup files hold it
    r = run(f"cloonix cli {NET} cnf hog cpu=25 ram=100", check=False)
    said = (r.stdout + r.stderr).strip()
    if r.returncode:
        failed("the cap was refused: %s\n"
               "  A container of a toy cannot be capped, nor any container\n"
               "  of a host with no cgroup v2." % (said or "no reason"))
    story("      the server said: %s" % (said or "ok"))
    story()
    # /sys/fs/cgroup inside a container is its own cgroup: cpu.max and
    # memory.max there are the cap on it and nothing else
    got = cgroup(run(f"cloonix cli {NET} ssh hog 'echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) memory.max=$(cat /sys/fs/cgroup/memory.max)'").stdout, "hog")
    cgroup(run(f"cloonix cli {NET} ssh free 'echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) memory.max=$(cat /sys/fs/cgroup/memory.max)'").stdout, "free")
    if "cpu.max=25000 100000" not in got or "memory.max=104857600" not in got:
        failed("hog's cgroup does not hold the cap the server said ok to")
    else:
        story()
        story("  cpu.max is <quota> <period> in microseconds: 25000 of every")
        story("  100000, that is 25% of one core. memory.max is bytes.")

    step("ACT 3: cpu, a busy loop in each")
    run(f"""
cloonix cli {NET} ssh hog 'sh -c "while :; do :; done" >/dev/null 2>&1 & echo $! > /tmp/burn.pid'
cloonix cli {NET} ssh free 'sh -c "while :; do :; done" >/dev/null 2>&1 & echo $! > /tmp/burn.pid'
""")
    story("      one busy loop running in each, measuring over 5 seconds")
    # usage_usec of cpu.stat: the cpu time the whole container has had;
    # two readings 5 seconds apart give the share it is getting
    hog0 = int(run(f'cloonix cli {NET} ssh hog "grep usage_usec /sys/fs/cgroup/cpu.stat"').stdout.split()[1])
    free0 = int(run(f'cloonix cli {NET} ssh free "grep usage_usec /sys/fs/cgroup/cpu.stat"').stdout.split()[1])
    time.sleep(5)
    hog1 = int(run(f'cloonix cli {NET} ssh hog "grep usage_usec /sys/fs/cgroup/cpu.stat"').stdout.split()[1])
    free1 = int(run(f'cloonix cli {NET} ssh free "grep usage_usec /sys/fs/cgroup/cpu.stat"').stdout.split()[1])
    hog_pct = (hog1 - hog0) / 50000.0
    free_pct = (free1 - free0) / 50000.0
    story()
    story("      hog   used %5.1f%% of one core" % hog_pct)
    story("      free  used %5.1f%% of one core" % free_pct)
    run(f"""
cloonix cli {NET} ssh hog 'kill $(cat /tmp/burn.pid)'
cloonix cli {NET} ssh free 'kill $(cat /tmp/burn.pid)'
""", check=False)
    if hog_pct > 25 * 1.5:
        failed("hog got %.0f%%, the 25%% cap is not holding" % hog_pct)
    else:
        story()
        story("  Both loops want a whole core. hog is held at its 25%.")

    step("ACT 4: ram, 300 M allocated in each")
    # perl is in every debian image; past memory.max the kernel kills the
    # process: a failed ssh with nothing printed
    r = run(rf"""
cloonix cli {NET} ssh hog "perl -e '\$x = q(x) x (300*1024*1024); print qq(allocated 300 M\n)'"
""", check=False)
    story("      hog   %s" % (r.stdout.strip() or
                              "killed (exit %d): the 100 M cap" % r.returncode))
    if r.returncode == 0:
        failed("hog allocated 300 M under a 100 M cap")
    r = run(rf"""
cloonix cli {NET} ssh free "perl -e '\$x = q(x) x (300*1024*1024); print qq(allocated 300 M\n)'"
""", check=False)
    story("      free  %s" % (r.stdout.strip() or "killed (exit %d)" % r.returncode))
    if r.returncode:
        failed("free could not allocate 300 M: the host is short of ram")
    else:
        story()
        story("  Above memory.max the kernel kills the process, not the")
        story("  container: hog is still there and still answers.")

    step("ACT 5: the cap lifted")
    r = run(f"cloonix cli {NET} cnf hog cpu=0 ram=0")
    story("      the server said: %s" % ((r.stdout + r.stderr).strip() or "ok"))
    story()
    got = cgroup(run(f"cloonix cli {NET} ssh hog 'echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) memory.max=$(cat /sys/fs/cgroup/memory.max)'").stdout, "hog")
    cgroup(run(f"cloonix cli {NET} ssh free 'echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) memory.max=$(cat /sys/fs/cgroup/memory.max)'").stdout, "free")
    if "cpu.max=max 100000" not in got or "memory.max=max" not in got:
        failed("hog's cgroup still holds a cap after cpu=0 ram=0")
    else:
        story()
        story("  max: no quota of the period, no limit of memory.")

    step("ACT 6: dump pid")
    r = run(f"cloonix cli {NET} dump pid")
    story()
    for line in r.stdout.splitlines():
        story("      " + line)
    story()
    story("  cpu there is the average over the life of the process,")
    story("  rss its resident memory now.")

    story()
    story("Still running: %s" % ", ".join(n for n in ("hog", "free")
                                         if in_lst(n)))
    story(f"""
cloonix cli {NET} del hog
cloonix cli {NET} del free
""")

if __name__ == "__main__":
    guarded(main, ["hog", "free"])
