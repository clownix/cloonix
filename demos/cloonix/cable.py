#!/usr/bin/env python3
"""cable - a cable cut under a ping and mended, dump reach before and after.

    ./cable.py [net]            the net defaults to nemo

Two containers and a router between them::

  cnt1 -- lan1 -- rt -- lan2 -- cnt2
 10.0.1.1   10.0.1.254  10.0.2.254   10.0.2.1

The cable of rt eth1 is cut 6 s while cnt1 pings cnt2 five times a second:
cnf <name> eth<i> link=down. Nothing is changed inside the guests: rt
loses the carrier of eth1, as when a plug is pulled out, and dump reach,
one ping from every guest to every address of the others, shows at a
glance which paths the cut broke. link=up mends it. Every cloonix command
it runs is written below as it is typed by hand, and printed as it runs.
Needs the image trixie in /var/lib/cloonix/bulk.

Image: trixie
Size:  3 containers, 2 lans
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
    HOLD, NET, STORY, erase_net, failed, guarded, need_image, run, show,
    story, wait_answer)


def cell(table, src, dst):
    """The cell of dump reach for a ping from src to every address of dst."""
    lines = [l for l in table.splitlines() if l.strip()]
    head = lines[1].split()
    for l in lines[2:]:
        w = l.split()
        if w and w[0] == src and dst in head:
            return w[1 + head.index(dst)]
    return None


def main():
    need_image("trixie")
    story("cnt1 -- lan1 -- rt -- lan2 -- cnt2")
    story("10.0.1.1   10.0.1.254  10.0.2.254   10.0.2.1")
    story()
    story("1. an empty canvas, and where the five items will be drawn")
    erase_net()
    run(f"""
cloonix cli {NET} cnf cnt1 x=-380 y=0
cloonix cli {NET} cnf lan1 x=-190 y=0
cloonix cli {NET} cnf rt x=0 y=0
cloonix cli {NET} cnf lan2 x=190 y=0
cloonix cli {NET} cnf cnt2 x=380 y=0
cloonix cli {NET} cnf cnt1 eth0 angle=90
cloonix cli {NET} cnf rt eth0 angle=270
cloonix cli {NET} cnf rt eth1 angle=90
cloonix cli {NET} cnf cnt2 eth0 angle=270
""")

    story("2. three containers on the image trixie, rt with two interfaces")
    run(f"""
cloonix cli {NET} add cnt cnt1 eth=1 trixie
cloonix cli {NET} add cnt rt eth=2 trixie
cloonix cli {NET} add cnt cnt2 eth=1 trixie
cloonix cli {NET} plug cnt1 eth0 lan1
cloonix cli {NET} plug rt eth0 lan1
cloonix cli {NET} plug rt eth1 lan2
cloonix cli {NET} plug cnt2 eth0 lan2
""")

    story("3. the addresses, rt forwarding, cnt1 and cnt2 routed through it")
    wait_answer("cnt1", 60)
    wait_answer("rt", 60)
    wait_answer("cnt2", 60)
    run(f"""
cloonix cli {NET} ssh cnt1 "ip addr add dev eth0 10.0.1.1/24"
cloonix cli {NET} ssh cnt1 "ip link set dev eth0 up"
cloonix cli {NET} ssh cnt1 "ip route add default via 10.0.1.254"
cloonix cli {NET} ssh rt "ip addr add dev eth0 10.0.1.254/24"
cloonix cli {NET} ssh rt "ip link set dev eth0 up"
cloonix cli {NET} ssh rt "ip addr add dev eth1 10.0.2.254/24"
cloonix cli {NET} ssh rt "ip link set dev eth1 up"
cloonix cli {NET} ssh rt "sysctl -w net.ipv4.ip_forward=1"
cloonix cli {NET} ssh cnt2 "ip addr add dev eth0 10.0.2.1/24"
cloonix cli {NET} ssh cnt2 "ip link set dev eth0 up"
cloonix cli {NET} ssh cnt2 "ip route add default via 10.0.2.254"
""")

    story("4. dump reach: every guest pings every address of the others")
    story("   A row per guest pinging, a column per guest pinged: ok when every")
    story("   address answered, -- when none did.")
    r = run(f"cloonix cli {NET} dump reach")
    story(r.stdout)
    if cell(r.stdout, "cnt1", "cnt2") != "ok":
        failed("cnt1 does not reach cnt2 with every cable whole")
    else:
        story("5. a ping from cnt1 to cnt2, five a second for 20 s, and the cable of")
        story("   rt eth1 cut under it")
        story("   link=down acts on the side of the switch: nothing is changed inside")
        story("   rt, whose eth1 loses its carrier, NO-CARRIER, as when a plug is")
        story("   pulled out. A routing protocol, a bond or a VRRP sees a real")
        story("   failure. On the canvas the cable is drawn dashed and red, with a")
        story("   cross; a right-click on the interface gives Cut the cable and")
        story("   Mend the cable, the same two commands.")

    run(f"""
cloonix cli {NET} ssh cnt1 "ping -i 0.2 -c 100 10.0.2.1 </dev/null >/tmp/ping.log 2>&1 &"
""")
    t0 = time.time()
    time.sleep(3)
    t_cut = time.time()
    run(f"""
cloonix cli {NET} cnf rt eth1 link=down
""")
    r = run(f'cloonix cli {NET} ssh rt "ip -br link show dev eth1"')
    story(r.stdout)

    story("6. dump reach with the cable cut")
    story("   The row and the column of cnt2 lose what crossed rt eth1; what does")
    story("   not cross it still answers.")
    r = run(f"cloonix cli {NET} dump reach")
    story(r.stdout)
    if cell(r.stdout, "cnt1", "cnt2") != "--":
        failed("cnt1 still reaches cnt2 with the cable of rt eth1 cut")
    else:
        story("   dump commands keeps the cut: the script it writes rebuilds the net")
        story("   with this cable cut.")
    r = run(f"cloonix cli {NET} dump commands")
    story("".join(l + "\n" for l in r.stdout.splitlines() if "link=" in l))

    story("7. the cable held cut 6 s, mended, then the end of the ping")
    story("   As its carrier went, rt forgot the mac of cnt2; it asks for it")
    story("   again, three times a second apart, keeping the packets meanwhile,")
    story("   then drops them and starts again. A cut shorter than some 3 s")
    story("   loses nothing, the echoes only come late: this one is held 6 s.")
    time.sleep(max(0, 6 - (time.time() - t_cut)))
    run(f"""
cloonix cli {NET} cnf rt eth1 link=up
""")
    time.sleep(max(0, 22 - (time.time() - t0)))
    r = run(f'cloonix cli {NET} ssh cnt1 "tail -n 2 /tmp/ping.log"')
    story(r.stdout)
    words = r.stdout.replace(",", " ").split()
    if "transmitted" not in words or "received" not in words:
        sys.exit("no summary of the ping in /tmp/ping.log of cnt1")
    sent = int(words[words.index("packets") - 1])
    got = int(words[words.index("received") - 1])
    story("   %d of %d echoes lost, those rt kept while it asked in vain; those"
          % (sent - got, sent))
    story("   it kept when the cable came back went through late, the rtt max")
    story("   says how late; the pings before and after crossed.")
    if got == 0 or got == sent:
        failed("the ping across the cut: %d of %d answered" % (got, sent))
    else:
        story("8. dump reach once mended: every pair ok again")

    r = run(f"cloonix cli {NET} dump reach")
    story(r.stdout)
    if cell(r.stdout, "cnt1", "cnt2") != "ok":
        failed("cnt1 does not reach cnt2 once the cable is mended")
    # The result stays in the Comments panel a moment before the end.
    if STORY:
        time.sleep(HOLD)
    story()
    story("The cable cut and mended. The net is left up: cut the cable of cnt2")
    story("itself and dump reach again, then mend it:")
    show(f"cloonix cli {NET} cnf cnt2 eth0 link=down")
    show(f"cloonix cli {NET} dump reach")
    show(f"cloonix cli {NET} cnf cnt2 eth0 link=up")


guarded(main, ["cnt1", "rt", "cnt2"])
