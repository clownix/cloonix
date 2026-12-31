#!/usr/bin/env python3
"""kvm - two virtual machines on one lan, and a ping between them.

    ./kvm.py [net]              the net defaults to nemo

The first network of the user book, played by a program::

  kvm1 -- lan1 -- kvm2
 1.1.1.1        1.1.1.2

Every cloonix command it runs is printed as it can be typed by hand, so
the demo is the chapter *The first network* without the cut and paste. Needs
cloonix on the PATH and the image trixie.qcow2 in /var/lib/cloonix/bulk.

Image: trixie.qcow2
Size:  2 kvm, 1 lan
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
    HOLD, NET, STORY, erase_net, failed, guarded, need_image, run,
    story, wait_answer)


def main():
    need_image("trixie.qcow2")
    story("kvm1 -- lan1 -- kvm2")
    story(" 1.1.1.1        1.1.1.2")
    story()
    story("1. an empty canvas, and where the three items will be drawn")
    story("   del all erases whatever an earlier run left. cnf x= y= and angle= are")
    story("   sent before the items exist: the canvas then draws the line above")
    story("   instead of choosing places itself.")
    erase_net()
    run(f"""
cloonix cli {NET} cnf kvm1 x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf kvm2 x=250 y=0
cloonix cli {NET} cnf kvm1 eth0 angle=90
cloonix cli {NET} cnf kvm2 eth0 angle=270
""")

    story("2. two virtual machines on the image trixie, one cable each to lan1")
    story("   A virtual machine is a qcow2 of bulk run by kvm, here with 1000")
    story("   MB and 2 cpus. eth=1 gives it one interface, eth0, born not")
    story("   capturable, a cyan dot. plug cables an interface to a lan, which")
    story("   exists from its first cable on: no command creates a lan.")
    run(f"""
cloonix cli {NET} add kvm kvm1 ram=1000 cpu=2 eth=1 trixie.qcow2
cloonix cli {NET} add kvm kvm2 ram=1000 cpu=2 eth=1 trixie.qcow2
cloonix cli {NET} plug kvm1 eth0 lan1
cloonix cli {NET} plug kvm2 eth0 lan1
""")

    story("3. the guests answer ssh once started; then an address each, the link up")
    story("   the ssh verb reaches a guest by a channel of its own, not through its")
    story("   network: it works before any address exists, which is how the")
    story("   addresses get there. A virtual machine boots a kernel first: allow")
    story("   half a minute.")
    wait_answer("kvm1", 120)
    wait_answer("kvm2", 120)
    run(f"""
cloonix cli {NET} ssh kvm1 "ip addr add dev eth0 1.1.1.1/24"
cloonix cli {NET} ssh kvm1 "ip link set dev eth0 up"
cloonix cli {NET} ssh kvm2 "ip addr add dev eth0 1.1.1.2/24"
cloonix cli {NET} ssh kvm2 "ip link set dev eth0 up"
""")
    story("   cnf note= writes a comment beside an item on the canvas, here its")
    story("   address; the server keeps it for every browser, note= removes it.")
    run(f"""
cloonix cli {NET} cnf kvm1 note="eth0 1.1.1.1/24"
cloonix cli {NET} cnf kvm2 note="eth0 1.1.1.2/24"
""")

    story("4. the proof: kvm1 pings kvm2 across lan1")
    story("   Five echo requests cross the bridge of the kernel that is lan1. The")
    story("   summary of ping is printed below; 0% packet loss is the success.")
    r = run(f'cloonix cli {NET} ssh kvm1 "ping -c 5 1.1.1.2"', check=False)
    story()
    story(r.stdout)
    if r.returncode:
        failed("the ping failed")
    # The result stays in the Comments panel a moment before the erase.
    if STORY:
        time.sleep(HOLD)
    story()
    story("kvm1 pings kvm2. Erase everything, the server stays:")
    story(f"cloonix cli {NET} del all")


guarded(main, ["kvm1", "kvm2"])
