#!/usr/bin/env python3
"""sub_kvm_no_reboot - --no_reboot: a reboot from inside ends the
cloonix-kvm, the server sees the pid gone and the kvm leaves the topology with
no process left for it.
"""
import subprocess
import time
from sublib import *

K = "tisubR"


def kvm_pids():
    r = subprocess.run(["pgrep", "-f", "cloonix-kvm %s " % K], capture_output=True,
                       text=True)
    return r.stdout.split()


def sub_kvm_no_reboot():
    need_kvm()
    clean(K)
    try:
        kvm(K, "--no_reboot")
        if "--no_reboot" not in dump_list():
            raise Fail("dump commands does not show --no_reboot")
        ssh(K, "reboot", check=False, timeout=60)
        wait_topo(K, False, timeout=90)
        end = time.time() + 20
        while time.time() < end and kvm_pids():
            time.sleep(0.2)
        if kvm_pids():
            raise Fail("a cloonix-kvm for %s is still running: %s" % (K, kvm_pids()))
        # its name at once for another, which is not said ended with it
        kvm(K, "--no_reboot")
        ssh(K, "reboot", check=False, timeout=60)
        wait_topo(K, False, timeout=90)
        kvm(K)
        delete(K)
    finally:
        clean(K)


if __name__ == "__main__":
    run("no_reboot kvm", sub_kvm_no_reboot)
