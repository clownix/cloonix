#!/usr/bin/env python3
"""sub_container_devices - the box gives a container the base device nodes
always, and each host-dependent one on its own when the host has it. So the
base six are present, and every one of /dev/net/tun, /dev/kvm, /dev/vhost-net
and /dev/rfkill that exists on the host is present in the container too. A
host device missing from the container is the bug this guards -- it is what
the old all-or-nothing device gate did when the host lacked one of the set.
A node present is not a node usable: /dev/net/tun must open read-write and
/dev/rfkill read only (hostapd reads it), the device rules of the container
allowing them; /dev/kvm and /dev/vhost-net are only said.
"""
import os
from sublib import *

C = "tisubDev"
BASE = ["null", "zero", "full", "tty", "random", "urandom"]
OPTIONAL = ["net/tun", "kvm", "vhost-net", "rfkill"]
# the redirection each is opened with, and whether it must open
OPEN = {"net/tun": ("<>", True), "kvm": ("<>", False),
        "vhost-net": ("<>", False), "rfkill": ("<", True)}


def is_char(node):
    return "yes" in ssh(C, "test -c /dev/%s && echo yes || echo no" % node,
                        check=False)


def opens(node, mode):
    """(True, "") when /dev/node opens with the redirection mode, else
    (False, what the shell said)."""
    out = ssh(C, "(exec 3%s/dev/%s) 2>&1 && echo opens; true" % (mode, node),
              check=False).strip()
    return out.endswith("opens"), out


def sub_container_devices():
    clean(C)
    try:
        add_cnt(C, "s")
        wait_answer(C)
        missing = [d for d in BASE if not is_char(d)]
        if missing:
            raise Fail("base device(s) missing in the container: %s"
                       % " ".join("/dev/" + d for d in missing))
        print("      base devices present: %s"
              % " ".join("/dev/" + d for d in BASE))
        for d in OPTIONAL:
            on_host = os.path.exists("/dev/" + d)
            in_cnt = is_char(d)
            print("      /dev/%-10s host %-3s container %s"
                  % (d, "yes" if on_host else "no", "yes" if in_cnt else "no"))
            if on_host and not in_cnt:
                raise Fail("/dev/%s is on the host but not in the container: "
                           "its box did not bind it (the per-device "
                           "list is not working)" % d)
            if not in_cnt:
                continue
            mode, must = OPEN[d]
            ok, said = opens(d, mode)
            how = "read-write" if mode == "<>" else "read"
            print("      /dev/%-10s opens %s: %s"
                  % (d, how, "yes" if ok else said or "no"))
            if d == "rfkill" and (not TOY) and opens(d, "<>")[0]:
                raise Fail("/dev/rfkill opens read-write in the container: a "
                           "write there blocks the radios of the host")
            if must and not ok:
                raise Fail("/dev/%s is in the container but does not open %s:"
                           " %s (the device rules of the container's cgroup)"
                           % (d, how, said or "no answer"))
        delete(C)
    finally:
        clean(C)


if __name__ == "__main__":
    run("container devices", sub_container_devices)
