#!/usr/bin/env python3
"""mount - a host directory inside two containers, and a variable for each.

    ./mount.py [net]                    default net: nemo

Two options of add cnt::

      cnt1 ---- lan1 ---- cnt2
    10.0.0.1          10.0.0.2
        \\                /
         \\   host dir   /
          /tmp/cloonix_mount_<net>
            seen as /shared in both
            conf/ seen as /etc/demo in cnt1 only
          (a toy: /var/lib/cloonix/bulk/cloonix_mount_<net>, which its
           server sees as /root/bulk_host/cloonix_mount_<net>)

  vmount="<host dir>:<guest path> [<host dir>:<guest path> ...]"
      the host directory IS the guest directory, docker's -v. What one
      container writes there the other reads, the host too, and it stays
      when the container is deleted. Several mounts go in ONE vmount=,
      separated by a space, so the value is quoted.

  startup_env="VAR=value [VAR=value ...]"
      environment of pid 1 of the container, docker's -e. The same image
      started twice with a different value plays two roles.

  ACT 1  the host directory and the two containers, each with both options
  ACT 2  the variable, read from pid 1 of each container
  ACT 3  the shared directory: cnt1 writes, cnt2 reads, the host lists
  ACT 4  the host configures cnt1 through conf/, without touching the image
  ACT 5  what survives a delete: the mount does, the overlay does not


Image: trixie
Size:  2 containers, 1 lan

Important
  The host directory is made by this program ON THE MACHINE THAT RUNS
  THE SERVER: a mount takes its source from the server's file system,
  not from the client's. Run this demo where cloonix start <net> runs.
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
    NET, erase_net, failed, guarded, in_lst, need_image, run, shared_dir,
    step, story, wait_answer)


# the directory both containers share: on a bundle /tmp of the host; in a
# toy, whose server sees nothing of the host but its bulk, under the bulk
HOST_DIR, SEEN_DIR = shared_dir(f"cloonix_mount_{NET}")


def main():
    step("checking the net and the image")
    need_image("trixie")
    story("""
      cnt1 ---- lan1 ---- cnt2
    10.0.0.1          10.0.0.2
        \\                /
         \\   host dir   /
          %s
            seen as /shared in both
            conf/ seen as /etc/demo in cnt1 only
""" % HOST_DIR)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf cnt1 x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf cnt2 x=250 y=0
cloonix cli {NET} cnf cnt1 eth0 angle=90
cloonix cli {NET} cnf cnt2 eth0 angle=270
""")

    step("ACT 1: the host directory and the two containers")
    # an earlier run may have left files: ACT 5 is about them, so the
    # directory is emptied here, not deleted
    os.makedirs(HOST_DIR + "/conf", exist_ok=True)
    for d in (HOST_DIR + "/conf", HOST_DIR):
        for f in os.listdir(d):
            if os.path.isfile(os.path.join(d, f)):
                os.unlink(os.path.join(d, f))
    story("  host directory %s made, empty" % HOST_DIR)
    run(f"""
cloonix cli {NET} add cnt cnt1 eth=1 trixie startup_env="NODE_ID=cnt1 ROLE=writer" vmount="{SEEN_DIR}:/shared {SEEN_DIR}/conf:/etc/demo"
cloonix cli {NET} add cnt cnt2 eth=1 trixie startup_env="NODE_ID=cnt2 ROLE=reader" vmount="{SEEN_DIR}:/shared"
cloonix cli {NET} plug cnt1 eth0 lan1
cloonix cli {NET} plug cnt2 eth0 lan1
""")
    wait_answer("cnt1")
    wait_answer("cnt2")
    run(f"""
cloonix cli {NET} ssh cnt1 "ip addr add 10.0.0.1/24 dev eth0"
cloonix cli {NET} ssh cnt1 "ip link set dev eth0 up"
cloonix cli {NET} ssh cnt2 "ip addr add 10.0.0.2/24 dev eth0"
cloonix cli {NET} ssh cnt2 "ip link set dev eth0 up"
""")
    out = run(f'cloonix cli {NET} ssh cnt1 "ping -c 5 -W 2 10.0.0.2"', check=False).stdout
    story()
    story(out)
    if " 0% packet loss" not in out:
        failed("cnt1 does not ping cnt2")
    else:
        story("  Both options are on the add cnt lines above: startup_env=")
        story("  for the variables, vmount= for the directories.")

    step("ACT 2: the variable, read from pid 1 of each container")
    # /proc/1/environ is the certain place: it is what the init was given;
    # cloonix also writes it in /cloonixmnt/cnf_fs/startup_env
    out1 = run(rf"""
cloonix cli {NET} ssh cnt1 "tr '\0' '\n' < /proc/1/environ | grep -E 'NODE_ID|ROLE'"
""").stdout
    out2 = run(rf"""
cloonix cli {NET} ssh cnt2 "tr '\0' '\n' < /proc/1/environ | grep -E 'NODE_ID|ROLE'"
""").stdout
    story()
    for line in out1.splitlines():
        story("      cnt1 says: %s" % line.strip())
    for line in out2.splitlines():
        story("      cnt2 says: %s" % line.strip())
    if "NODE_ID=cnt1" not in out1 or "NODE_ID=cnt2" not in out2:
        failed("NODE_ID is not in the environment of pid 1")
    else:
        story()
        story("  One image, two roles: the value came from the add cnt line.")

    step("ACT 3: the shared directory")
    run(f"cloonix cli {NET} ssh cnt1 'echo written by $(cat /proc/1/comm) of cnt1 > /shared/hello.txt'")
    out = run(f'cloonix cli {NET} ssh cnt2 "cat /shared/hello.txt"').stdout
    story()
    story("      cnt2 reads: %s" % out.strip())
    if "cnt1" not in out:
        sys.exit("cnt2 does not see what cnt1 wrote in /shared")
    story("      the host sees: %s" % ", ".join(sorted(os.listdir(HOST_DIR))))
    with open(os.path.join(HOST_DIR, "hello.txt")) as f:
        story("      the host reads: %s" % f.read().strip())
    story()
    story("  One directory, three views: the mount is the directory itself,")
    story("  not a copy of it.")

    step("ACT 4: the host configures cnt1 through conf/")
    # the second mount of cnt1 puts conf/ at /etc/demo: the host writes
    # there, the container reads; the image is the same
    with open(os.path.join(HOST_DIR, "conf", "demo.conf"), "w") as f:
        f.write("greeting=hello from the host\n")
    story("  the host wrote %s/conf/demo.conf" % HOST_DIR)
    out = run(f'cloonix cli {NET} ssh cnt1 "cat /etc/demo/demo.conf"').stdout
    story()
    story("      cnt1 reads /etc/demo/demo.conf: %s" % out.strip())
    if "hello from the host" not in out:
        failed("cnt1 does not see the file the host wrote in conf/")
    out = run(f'cloonix cli {NET} ssh cnt2 "ls /etc/demo 2>&1 || true"').stdout
    story("      cnt2 has no /etc/demo: %s" % (out.strip().splitlines() or ["?"])[0])
    story()
    story("  Two mounts in one vmount=, one for data, one for settings.")

    step("ACT 5: what survives a delete")
    run(f"""
cloonix cli {NET} ssh cnt1 "echo gone with the container > /root/gone.txt"
cloonix cli {NET} ssh cnt1 "echo still here > /shared/still.txt"
cloonix cli {NET} del cnt1
""")
    for _ in range(30):
        if not in_lst("cnt1"):
            break
        time.sleep(1)
    else:
        failed("cnt1 was not deleted")
    story()
    story("      cnt1 deleted. On the host, %s holds: %s"
          % (HOST_DIR, ", ".join(sorted(os.listdir(HOST_DIR)))))
    if not os.path.exists(os.path.join(HOST_DIR, "still.txt")):
        failed("still.txt did not survive the delete")
    run(f"""
cloonix cli {NET} add cnt cnt1 eth=1 trixie startup_env="NODE_ID=cnt1 ROLE=writer" vmount="{SEEN_DIR}:/shared {SEEN_DIR}/conf:/etc/demo"
cloonix cli {NET} plug cnt1 eth0 lan1
""")
    wait_answer("cnt1")
    out = run(f'cloonix cli {NET} ssh cnt1 "ls /root/gone.txt 2>&1 || true"').stdout.strip()
    story("      cnt1 again, /root/gone.txt: %s" % (out.splitlines() or ["?"])[0])
    out = run(f'cloonix cli {NET} ssh cnt1 "cat /shared/still.txt"').stdout.strip()
    story("      cnt1 again, /shared/still.txt: %s" % out)
    if os.path.exists(os.path.join(HOST_DIR, "gone.txt")):
        failed("gone.txt reached the host, it should not have")
    else:
        story()
        story("  What a container writes outside a mount lives in its overlay")
        story("  and dies with it. A mount is the one place that outlives it.")

        story()
    story("Still running: %s" % ", ".join(n for n in ("cnt1", "cnt2")
                                         if in_lst(n)))
    story(f"""
cloonix cli {NET} del cnt1
cloonix cli {NET} del cnt2
  the host directory stays:
rm -rf {HOST_DIR}
""")

if __name__ == "__main__":
    guarded(main, ["cnt1", "cnt2"])
