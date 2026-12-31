#!/usr/bin/env python3
r"""ebpf - a program loaded into the kernel to drop packets at the wire.

    ./ebpf.py [net]                the net defaults to nemo

A container and a kvm on one lan::

  h1 --- lan1 --- h2
  cnt             kvm

  h2 carries a tiny eBPF program, compiled from C on h1 and attached to h2's
  network card with XDP -- the hook that runs on a packet the instant it
  arrives, before the kernel's own stack sees it. The program reads far
  enough into each frame to find IP and its protocol, and drops ICMP;
  everything else passes.

  ACT 1  no program is loaded. h1 pings h2 and it answers, the baseline.
  ACT 2  h1 compiles the C to a bpf object, which is copied to h2 and
         attached to its card. h1 pings again: the echo requests still
         arrive on the wire but are dropped by the program before the stack,
         so nothing comes back.
  ACT 3  the program is detached. h1 pings once more and h2 answers again --
         the drop was the program's doing and nothing else's.

Image: ebpf_trixie (clang, llvm, libbpf) for h1, trixie.qcow2 for h2
Size:  1 container, 1 kvm, 1 lan

THE PACKET TO CATCH
-------------------
  The point is that the packet reaches the wire and is dropped past it. Watch
  the echo requests arrive while no replies come back:

    cloonix cli nemo cnf h2 eth0 sniff=on
    cloonix cli nemo sniff h2 eth0 --dump icmp

Important
  Attaching an XDP program is checked against the initial user namespace,
  which a container never has, and a net run as root has no container: so
  h2 is a kvm, whose kernel is its own. Nothing is baked into the images:
  the C is written and compiled on h1, and the object, a few hundred bytes,
  goes to h2 in base64.
"""
import os
import sys

HISTORY = """\
eBPF comes from the filter of tcpdump, of the 1990s. From 2014 Alexei
Starovoitov and Daniel Borkmann made it a way to run checked programs inside
the kernel. XDP is the place where such a program sees a frame first, at the
driver.
"""

import base64

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, address, cable_all, check_net, choose_rootfs, cli, count_on,
    create, cut_off, erase_net, eth_spec, failed, guarded, hold,
    in_parallel, place, reached, ssh, step, story, tools_present,
    unavailable, wait_answer)

ROOTFS_CHOICES = ("ebpf_trixie",)
# XDP needs the initial user namespace: h2 is a kvm
KVM_ROOTFS = "trixie.qcow2"

H1, H2 = "h1", "h2"
ALL = (H1, H2)
LAN = "lan1"

WIRING = {
    H1: [(0, LAN, "10.0.0.1/24")],
    H2: [(0, LAN, "10.0.0.2/24")],
}
GATEWAY = {}

BPF_C = """\
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/in.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

SEC("xdp")
int drop_icmp(struct xdp_md *ctx)
{
    void *data = (void *)(long)ctx->data;
    void *data_end = (void *)(long)ctx->data_end;
    struct ethhdr *eth = data;
    if ((void *)(eth + 1) > data_end)
        return XDP_PASS;
    if (eth->h_proto != bpf_htons(ETH_P_IP))
        return XDP_PASS;
    struct iphdr *ip = (void *)(eth + 1);
    if ((void *)(ip + 1) > data_end)
        return XDP_PASS;
    if (ip->protocol == IPPROTO_ICMP)
        return XDP_DROP;
    return XDP_PASS;
}

char _license[] SEC("license") = "GPL";
"""

def create_kvm(node):
    r = cli("add", "kvm", node, "ram=1000", "cpu=2", eth_spec(node),
            KVM_ROOTFS, check=False)
    if r.returncode:
        unavailable("the server would not start a kvm on %s.\n"
                    "  it said: %s\n"
                    "  fetch it:\n"
                    "cloonix get %s\n"
                    "  or build it:\n"
                    "cd vm_create/cnt_kvm && ./kvm_trixie.sh"
                    % (KVM_ROOTFS, (r.stdout + r.stderr).strip() or "nothing",
                       KVM_ROOTFS))

def ship_source():
    ssh(H1, "mkdir -p /root/bpf")
    b64 = base64.b64encode(BPF_C.encode()).decode()
    # base64 has no quote or percent: the C keeps its % and quotes intact
    ssh(H1, "echo %s | base64 -d > /root/bpf/drop.c" % b64)

def compile_obj():
    # no -g: the object goes to h2 in one command, which the agent caps at 8 KB
    arch_inc = "/usr/include/x86_64-linux-gnu"
    r = ssh(H1, "clang -O2 -target bpf -c /root/bpf/drop.c "
                "-o /root/bpf/drop.o -I%s 2>&1; "
                "test -f /root/bpf/drop.o && echo BUILT" % arch_inc,
            check=False)
    if "BUILT" not in r:
        sys.exit("the bpf object did not compile:\n%s" % r.strip())

def ship_object():
    b64 = ssh(H1, "base64 -w0 /root/bpf/drop.o").strip()
    ssh(H2, "mkdir -p /root/bpf; echo %s | base64 -d > /root/bpf/drop.o" % b64)
    sums = [ssh(n, "md5sum < /root/bpf/drop.o", check=False).split()[:1]
            for n in (H1, H2)]
    if not sums[0] or sums[0] != sums[1]:
        sys.exit("drop.o did not reach h2 whole: md5 %s on h1, %s on h2"
                 % tuple(" ".join(x) or "none" for x in sums))

def attach():
    r = ssh(H2, "ip link set dev eth0 xdpgeneric obj /root/bpf/drop.o "
                "sec xdp 2>&1; ip -d link show dev eth0 | grep -q xdp "
                "&& echo ATTACHED || echo NO", check=False)
    if "ATTACHED" not in r:
        sys.exit("the XDP program would not attach to h2 eth0:\n%s"
                 % r.strip())

def detach():
    ssh(H2, "ip link set dev eth0 xdpgeneric off", check=False)

def ping(count=4):
    return ssh(H1, "ping -c %d -W 1 10.0.0.2" % count, check=False)

LAYOUT = {H1: (-260, 0), LAN: (0, 0), H2: (260, 0)}
ETHS = {(H1, "eth0"): 0, (H2, "eth0"): 180}

CARD = r"""
   h1 --- lan1 --- h2   (XDP program on h2 eth0)
   cnt             kvm

  h1 compiles a small eBPF program, h2 attaches it to its card. It drops
  ICMP at the wire, before the kernel stack -- so h1's ping goes unanswered.
"""

def main():
    story(HISTORY)
    step("checking the server")
    check_net()
    step("looking for the image")
    rootfs = choose_rootfs()
    erase_net()
    place()
    story(CARD)
    story("  images: %s for h1, %s for h2" % (rootfs, KVM_ROOTFS))

    step("creating and cabling the two machines")
    create_kvm(H2)
    create(H1, rootfs)
    wait_answer(H1)
    wait_answer(H2, 180)
    cable_all()
    in_parallel(address, list(ALL), "address")
    tools_present(H1, "clang")

    step("act 1: no program loaded, the ping is answered")
    story()
    r = ping()
    story("    h1 -> h2 with nothing loaded:")
    story(r.strip())
    ok_before = reached(r)
    hold()

    step("act 2: compile, attach, and watch ICMP arrive but die")
    story()
    ship_source()
    compile_obj()
    ship_object()
    got = count_on(H2, 0, "icmp",
                   lambda: (attach(), ping())[1], settle=3.0)
    story("    h2 eth0 with its program:")
    for line in ssh(H2, "ip -d link show dev eth0 | grep -i xdp",
                    check=False).strip().split("\n"):
        if line:
            story("      %s" % line.strip())
    if got is not None:
        story("    ICMP still reaching h2's wire while dropped: %d packet(s)"
              % got["count"])
    lost = ping()
    story("    h1 -> h2 with the program attached:")
    story(lost.strip())
    ok_dropped = cut_off(lost)
    story()
    story("    The echo requests arrive -- the sniff on the wire proves it --")
    story("    but the program drops them before the stack, so none is")
    story("    answered.")
    story()

    step("act 3: detach, and h2 answers again")
    story()
    detach()
    r = ping()
    story("    h1 -> h2 with the program removed:")
    story(r.strip())
    ok_after = reached(r)
    story()

    if not (ok_before and ok_dropped and ok_after):
        failed("a check failed: before=%s dropped=%s after=%s"
               % (ok_before, ok_dropped, ok_after))

    story("""
the network is left up. Things to try:

  the attached program, and attach or detach it by hand:
cloonix cli %s ssh h2 "ip -d link show dev eth0"
cloonix cli %s ssh h2 "ip link set dev eth0 xdpgeneric off"
cloonix cli %s ssh h2 "ip link set dev eth0 xdpgeneric obj /root/bpf/drop.o sec xdp"

  watch ICMP arrive at the wire while it is dropped:
cloonix cli %s sniff h2 eth0 --dump icmp
""" % (NET, NET, NET, NET))

guarded(main, ALL)
