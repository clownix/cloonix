#!/usr/bin/env python3
"""sub_kvm_resources - ram= and cpu= are what the guest sees: nproc and
MemTotal, and dump commands echoes both; ram=1G is 1024 of them, and a machine
with neither eth= nor ram= nor cpu= starts.
"""
from sublib import *

K = "tisubRes"


def sub_kvm_resources():
    need_kvm()
    clean(K)
    try:
        kvm(K, ram=2048, cpu=3)
        n = int(ssh(K, "nproc").strip())
        if n != 3:
            raise Fail("cpu=3 and nproc says %d" % n)
        kb = int(ssh(K, "awk '/MemTotal/ {print $2}' /proc/meminfo").strip())
        if not 1700000 < kb < 2100000:
            raise Fail("ram=2048 and MemTotal is %d kB" % kb)
        if "add kvm %s ram=2048 cpu=3" % K not in dump_list():
            raise Fail("dump commands does not echo ram=2048 cpu=3")
        delete(K)
        for words, echoed in (("ram=1G",), "ram=1024 cpu=1"), \
                (("ram=768M", "eth=1"), "ram=768 cpu=1 eth=1"), \
                ((), "ram=1000 cpu=1"):
            must(cli("add", "kvm", K, *words, KVM_ROOTFS, ack=60), "add kvm")
            if "add kvm %s %s" % (K, echoed) not in dump_list():
                raise Fail("add kvm %s %s gives, in dump commands: %s"
                           % (K, " ".join(words), dump_list().strip()))
            delete(K)
    finally:
        clean(K)


if __name__ == "__main__":
    run("kvm ram and cpu", sub_kvm_resources)
