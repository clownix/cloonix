#!/usr/bin/env python3
"""sub_kvm_no_agent - a machine with no agent, --no_qemu_ga, as an image of
somebody else: nothing but its console and its cables. A login on its serial
console, its address given there, its pings with a container both ways, of 1400
bytes too, for its frames come finished; ssh refused with its reason, why says
that it has no agent; no warning of an agent that does not answer; a poweroff
typed ends it. Where no kvm can be, the machine is played, as in
sub_kvm_disks: the console, the refusals and the end."""
import re
import socket
import struct
import tempfile
import time
from sublib import *
import sub_kvm_disks as disks

K, C, LAN = "tisubNa", "tisubNac", "tisubNal"


class Console:
    """The console of K, by the socket of its dtach."""

    def __init__(self):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect("/var/lib/cloonix/%s/dtach/%s" % (NET, K))
        self.s.settimeout(0.5)
        self.s.send(struct.pack("BB8s", 1, 0, bytes(8)))
        self.out = b""

    def until(self, want, secs):
        """what came before want, a regex of bytes, taken with it"""
        end = time.time() + secs
        while time.time() < end:
            m = re.search(want, self.out)
            if m:
                self.out = self.out[m.end():]
                return m
            try:
                data = self.s.recv(65536)
            except socket.timeout:
                continue
            if not data:
                break
            self.out += data
        raise Fail("the console of %s does not say %r in %d s: %r"
                   % (K, want, secs, self.out[-400:]))

    def typed(self, text):
        for i in range(0, len(text), 8):
            part = text[i:i + 8].encode()
            self.s.send(struct.pack("BB8s", 0, len(part), part))
            time.sleep(0.02)

    def runs(self, cmd, secs=60):
        """cmd in the shell of the console, its exit status 0"""
        show("(the console of %s) %s" % (K, cmd))
        self.typed(cmd + "; echo end-$((40+2))-$?\n")
        if self.until(rb"end-42-(\d+)", secs).group(1) != b"0":
            raise Fail("the console of %s: %s failed" % (K, cmd))


def login(console):
    # a guest in french writes "login :", "Mot de passe :"
    console.typed("\n")
    console.until(rb"login ?:", BOOT)
    console.typed("root\n")
    console.until(rb"(?i)pass\w* ?:", 60)
    console.typed("root\n")
    console.until(rb"[#$] ", 60)


def t_console(console):
    if disks.PLAYED:
        console.typed("hello\n")
        console.until(rb"heard hello", 30)
        return
    login(console)
    console.runs("ip addr add 10.97.0.1/24 dev eth0 && "
                 "ip link set dev eth0 up")
    console.runs("ping -c 3 -i 0.3 -W 5 10.97.0.2")
    ping(C, "10.97.0.1", 3)
    ssh(C, "ping -c 3 -i 0.3 -W 5 -s 1400 -M do 10.97.0.1")
    print("      its console, its address, its pings")


def t_refusals():
    r = subprocess.run(CLOONIX + ["cli", NET, "ssh", K, "true"], text=True,
                       capture_output=True, stdin=subprocess.DEVNULL,
                       timeout=120)
    said = (r.stdout + r.stderr).strip()
    if not r.returncode or "agent" not in said:
        raise Fail("ssh in a machine with no agent: exit %d, %s"
                   % (r.returncode, said))
    said = must(cli("why", K), "why %s" % K)
    if "--no_qemu_ga" not in said:
        raise Fail("why does not say that %s has no agent: %s" % (K, said))
    print("      ssh refused, why says that it has no agent")


def sub_kvm_no_agent():
    clean(K, C)
    with tempfile.TemporaryDirectory(prefix="tisub_na_") as top:
        mounts = [] if KVM_ROOTFS else disks.played(top)
        try:
            image = KVM_ROOTFS
            if mounts:
                disks.make_image()
                image = disks.IMG
            mark = ti.syslog_mark()
            must(cli("add", "kvm", K, "ram=1024", "cpu=1", "eth=1",
                     "--no_qemu_ga", image, ack=60), "add kvm %s" % K)
            add_cnt(C, "v")
            wait_answer(C)
            for name in K, C:
                must(cli("plug", name, "eth0", LAN), "plug %s" % name)
            address(C, 0, "10.97.0.2/24")
            if "--no_qemu_ga" not in dump_list():
                raise Fail("dump commands does not show --no_qemu_ga")
            console = Console()
            t_console(console)
            t_refusals()
            console.typed("off\n" if mounts else "poweroff\n")
            wait_topo(K, False, timeout=90)
            bad = [l for l in ti.syslog_after(mark).splitlines()
                   if K.encode() in l and (b"died without" in l or
                                           b"agent" in l and b"WARNING" in l)]
            if bad:
                raise Fail("a warning of a machine with no agent:\n%s"
                           % b"\n".join(bad[:5]).decode(errors="replace"))
            print("      a poweroff typed ends it, no warning")
        finally:
            clean(K, C)
            disks.rid()
            for dst in mounts:
                sudo("umount", "-l", dst)


if __name__ == "__main__":
    run("a kvm with no agent", sub_kvm_no_agent)
