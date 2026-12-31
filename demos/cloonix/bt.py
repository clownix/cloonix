#!/usr/bin/env python3
"""bt - two virtual machines on a Bluetooth air: one advertises, the other
scans and hears it, then no more once far away.

    ./bt.py [net]           the net defaults to nemo

      k1  - - -  bt1  - - -  k2
     x=0                   x=5, then x=300

add bt makes the air bt1, cloonix-bt-air on the host. cnf <kvm> bt=bt1
gives each kvm a controller on it: the agent of the guest loads hci_vhci
and opens /dev/vhci, the kernel of the guest makes hci0 and runs its init
against the controller of the air, and BlueZ drives it as on a laptop.
The cnf answers once that kernel drives its controller on the air.
bluetoothd started first, btmgmt, the tool of BlueZ that speaks to the
kernel, has k1 advertise on the channels 37, 38 and 39, connectable so
that it advertises from its own address and not a random one, and k2
scan them: k2 hears k1, its name in the answer to its scan request, with
the power it receives, the RSSI, that the distance of the map gives. k2
moved 300 m away on the map hears nothing.

Image: bt_trixie.qcow2
Size:  2 kvm, 1 bt

THE PACKET TO CATCH
-------------------
  The advertising of k1 on the air, ADV_IND, the SCAN_REQ of k2 and the
  SCAN_RSP of k1, its name in its data:

      cloonix cli nemo cnf bt1 sniff=on
      cloonix cli nemo sniff bt1
"""
import os
import re
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, run, step, story,
    wait_answer)


def address_of(kvm):
    """The address of the controller of a kvm, as the air shows it."""
    out = run(f"cloonix cli {NET} cnf bt1 show", quiet=True).stdout
    m = re.search(r"\n\s+%s (02:cb:[0-9a-f:]{11})" % kvm, out)
    return m.group(1) if m else ""


def heard(addr):
    """The rssi k2 receives of addr in a scan of 10 s, None if not heard,
    then what btmgmt said."""
    r = run(f'cloonix cli {NET} ssh k2 "timeout 12 btmgmt --index 0 find -l"',
            check=False)
    m = re.search(r"dev_found: %s type le \S+ rssi (-?\d+)" % addr,
                  r.stdout.lower())
    return (int(m.group(1)) if m else None), r.stdout + r.stderr


def main():
    need_image("bt_trixie.qcow2")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf k1 x=-150 y=0
cloonix cli {NET} cnf bt1 x=0 y=-90
cloonix cli {NET} cnf k2 x=150 y=0
""")

    step("the air bt1, two kvm, a controller each on it")
    run(f"""
cloonix cli {NET} add bt bt1
cloonix cli {NET} add kvm k1 ram=1000 cpu=2 eth=1 bt_trixie.qcow2
cloonix cli {NET} add kvm k2 ram=1000 cpu=2 eth=1 bt_trixie.qcow2
""")
    wait_answer("k1", 180)
    wait_answer("k2", 180)
    run(f"""
cloonix cli {NET} cnf k1 map x=0 y=0
cloonix cli {NET} cnf k2 map x=5 y=0
cloonix cli {NET} cnf k1 bt=bt1
cloonix cli {NET} cnf k2 bt=bt1
cloonix cli {NET} ssh k1 "ls /sys/class/bluetooth"
""")
    addr = address_of("k1")
    if not addr:
        sys.exit("the show of bt1 has no address of k1")

    step("bluetoothd in both, its init of hci0 done before btmgmt")
    run(f"""
cloonix cli {NET} ssh k1 "systemctl start bluetooth"
cloonix cli {NET} ssh k2 "systemctl start bluetooth"
cloonix cli {NET} ssh k1 "timeout 30 sh -c 'until bluetoothctl list | grep -q Controller; do sleep 1; done'"
cloonix cli {NET} ssh k2 "timeout 30 sh -c 'until bluetoothctl list | grep -q Controller; do sleep 1; done'"
""")

    step("k1 advertises its name, k2 scans at 5 m")
    run(f"""
cloonix cli {NET} ssh k1 "btmgmt --index 0 name cloonix-k1"
cloonix cli {NET} ssh k1 "btmgmt --index 0 power on"
cloonix cli {NET} ssh k1 "btmgmt --index 0 connectable on"
cloonix cli {NET} ssh k1 "btmgmt --index 0 advertising on"
cloonix cli {NET} ssh k2 "btmgmt --index 0 power on"
""")
    near, out = heard(addr)
    if near is None:
        show = run(f"cloonix cli {NET} cnf bt1 show", check=False,
                   quiet=True).stdout
        failed("k2 did not hear %s, k1, in a scan of 10 s at 5 m:\n%s%s"
               % (addr, out, show))
    elif "name cloonix-k1" not in out:
        failed("k2 heard k1 at 5 m but not its name, cloonix-k1, of its "
               "SCAN_RSP:\n" + out)
    else:
        story()
        story("  k2 hears k1, %s, at 5 m: rssi %d dBm" % (addr, near))
        story()
        story("""
    k1 sends ADV_IND on the channels 37, 38 and 39, its flags in its
    data; k2 listens on them in turn and sends SCAN_REQ, k1 answers
    SCAN_RSP, its name in it. The kernel of k2 tells btmgmt each address
    heard, with the power received: the power of k1, 0 dBm, less the
    path loss of the 5 m of the map. Not connectable, the kernel of k1
    would advertise from a random address, renewed, as a beacon does.""")
        hold()

    step("k2 300 m away on the map: out of range")
    run(f"cloonix cli {NET} cnf k2 map x=300 y=0")
    far, out = heard(addr)
    if far is not None:
        failed("k2 still hears k1 at 300 m: rssi %d dBm" % far)
    else:
        story()
        story("  k2 hears nothing of k1 at 300 m")
        story()
        story("""
    At 300 m indoors the path loss takes some 127 dB: k1 arrives far
    below the noise of -105 dBm, and BLE is the radio of the few metres
    around a person.""")
        hold()
    run(f"cloonix cli {NET} cnf bt1 show")
    story(f"""
The two kvm are left on the air bt1. Things to try:
cloonix cli {NET} cnf k2 map x=20 y=0
cloonix cli {NET} cnf bt1 sniff=on
cloonix cli {NET} sniff bt1""")


guarded(main, ["k1", "k2"])
