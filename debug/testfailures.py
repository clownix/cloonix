#!/usr/bin/env python3
r"""testfailures - what cloonix does when something goes wrong, on purpose.

    ./testfailures.py [net] [peer]          defaults: nemo mito

Two nets up, trixie and trixie.qcow2 in bulk. Both nets are erased first.
The contract every scenario checks is the same one: a fault is reported
with a reason, nothing hangs, no ghost is left (an object the topology
shows that does not work, a process of an object that no longer exists),
the net stays usable for everything it did not touch, and the same name
can be created again afterwards.

  bad input     some 150 refusals, every verb: wrong names, no name, wrong
                numbers (above the cpus, ram and swap of the host too), a word
                that would be dropped, a value of two lines, unknown
                objects, a setting of one kind sent to an item of another
                (the refusal says what holds the name and where the setting
                goes), missing images and discs, bad keys and flags. Each
                comes back within 10 s with the exit code of who refused
                (1 the server, 2 the client), words of its fault and, from
                the server, a KERR in the syslog; dump topo must not have
                moved; a kvm with every cpu of the host is then taken. Then
                garbage on the doors port: random bytes, a huge length, a
                frame with a wrong hmac, a frame cut short: each one a KERR
                of doorways, and the server still answers
  killed        kill -9 on the helper of each item in turn: the snf of a
                sniff, the a2b, the sat, the lte, the nat, the c2c; with
                sudo, a setting the a2b had not answered told to its client;
                the socket of a running capture removed: another snf
                takes the place of the first, the sniff captures again, a
                sniff opened while its capture restarts waits for it and
                is not refused; on each side, the cloonix-kvm of a kvm, the init of a cnt, each
                one a KERR naming it.
                After each, within 60 s: the object is either back and
                working or gone from the topology, no process of it is
                left, the rest of the net still pings, and the same name
                can be added again
  aborted       a client killed in the middle of scp up, scp down, an ssh
                stream and a sniff: the fds of doorways and proxymous come
                back to what they were, the next scp is intact
  ports         100 connections held open for 15 s then dropped, random
                bytes, an oversized http request and a bad websocket on the
                web port, each refusal but the 401 a KERR of the gui server,
                then a wrong password refused, 401: the daemons answer, the
                fds come back
  guests        the agent killed inside a kvm and inside a cnt, a reboot
                from inside a kvm, an interface flapped: ssh comes back;
                an ssh to the rebooted kvm goes on while its cable is cut
                and mended
  image owner   with sudo: a copy of the image chowned to root, add cnt works
                (the tree is idmapped from whatever owner it has)
  net kill      a full topology, captures running, cloonix stop twice at
                once: one stop, both answered alike, one INFO stopped, no
                ERROR; no process, no namespace, no mount of the net left;
                the net starts again and works, its page timed: when the
                web port accepts, serves the page, gives the topo
  lan lost      cloonix-lan killed: a KERR says it, the net stops whole,
                nothing of it left, and starts again

A scenario that fails is told whole and the next one goes on, every
failure listed at the end; a failure of setup ends the run. Standard library
only; the helpers come from testitall.py beside this file.
"""
import os
import random
import re
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import testitall as ti
from testitall import (Fail, cli, must, ssh, answers, wait_answer, wait_topo,
                       topo, erase, add_cnt, address, ping, Sniff, show,
                       no_kvm, NO_KVM,
                       host_port_free, cfg_value, c2c_peered,
                       big_file, md5_host, pgrep, cmdline, carries)
from sublib import Web

NET, PEER = ti.NET, ti.PEER
CNT_ROOTFS, KVM_ROOTFS = ti.CNT_ROOTFS, ti.KVM_ROOTFS
BULK = ti.BULK


def meminfo_mb(key):
    for line in open("/proc/meminfo"):
        if line.startswith(key + ":"):
            return int(line.split()[1]) // 1024
    return 0


# the server bounds a kvm by its host, this host: cpus, ram and swap
HOST_CPUS = os.cpu_count() or 1
HOST_RAM = meminfo_mb("MemTotal") + meminfo_mb("SwapTotal")


# ------------------------------------------------------------------ helpers

def host_pid(inner):
    """The host pid of a process the toy knows by its own pid: the toy has
    a pid namespace, and /proc/<pid>/status of every host process lists
    its pids in each namespace it belongs to as NSpid, outermost first: the
    host's, then the toy's, then, for the init of a container of the toy,
    the container's own. The toy's is the second one. A pid of the toy is
    never a pid of the host: killing it as such would hit some process of
    the host, or nothing."""
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            status = open("/proc/%s/status" % entry).read()
        except OSError:
            continue
        for line in status.splitlines():
            if line.startswith("NSpid:"):
                ns = line.split()[1:]
                if len(ns) > 1 and ns[1] == str(inner):
                    return int(entry)
    return None


def pids_of(name):
    """pids of every process the net files under that object name, as the
    host sees them."""
    out = must(cli("dump", "pid", quiet=True), "dump pid")
    pids = []
    for line in out.splitlines():
        w = line.split()
        if len(w) >= 2 and w[0] == name and w[1].isdigit():
            pid = int(w[1])
            if ti.TOY:
                hp = host_pid(pid)
                if hp is None:
                    raise Fail("%s: the toy's pid %d has no host pid, the "
                               "process is gone or /proc is not readable"
                               % (name, pid))
                pid = hp
            pids.append(pid)
    return pids


def kill9(pid, what, sig=signal.SIGKILL):
    show("kill -%d %d   (%s)" % (sig, pid, what))
    try:
        os.kill(pid, sig)
        return
    except PermissionError:
        pass
    except ProcessLookupError:
        return
    if not ti.sudo_ok():
        raise Fail("%s runs as root and there is no passwordless sudo to "
                   "kill it" % what)
    r = ti.sudo("kill", "-%d" % sig, str(pid))
    if r.returncode and "No such process" not in r.stderr:
        raise Fail("sudo kill -%d %d: %s" % (sig, pid, r.stderr.strip()))


FDS_OF = ("cloonix-doorways", "cloonix-proxymous", "cloonix-main-server")


def fds_table():
    """the descriptors of each binary, and the connections to the web port
    then, under "web" """
    t = dict((b, ti.fds_of(b)) for b in FDS_OF)
    t["web"] = ti.web_conns()
    return t


def fds_back(before, what, slack=4, timeout=30):
    end = time.time() + timeout
    while True:
        now = fds_table()
        aside = {"cloonix-proxymous": ti.web_aside(before["web"])}
        high = ["%s %d->%d" % (b, before[b], now[b]) for b in FDS_OF
                if now[b] > before[b] + slack + aside.get(b, 0)]
        kept = len(ti.web_conns("08"))
        if kept:
            high.append("%d connection(s) of the web port closed by their "
                        "client, kept by proxymous" % kept)
        if not high:
            return
        if time.time() > end:
            raise Fail("%s: fds did not come back: %s"
                       % (what, ", ".join(high)))
        time.sleep(0.2)


def server_answers(what):
    r = cli("dump", "commands", timeout=10, quiet=True)
    if r.returncode:
        raise Fail("%s: the server does not answer dump commands" % what)


def settle(name, probe, timeout=60):
    """After a kill: the object is back and probe() holds, or it is gone.
    Returns "back" or "gone"."""
    end = time.time() + timeout
    state = "?"
    while time.time() < end:
        if not ti.in_topo(name):
            state = "gone"
            time.sleep(2)
            if not ti.in_topo(name):
                return "gone"
        else:
            try:
                if probe():
                    return "back"
            except Fail:
                pass
            state = "still in the topology, not working"
        time.sleep(0.2)
    raise Fail("%s: %s %ds after its process was killed"
               % (name, state, timeout))


def tap_deleted(name, kind):
    """A tap of a helper deleted under it, in the netns of the net: the
    helper stops and says so, its item goes. The name of
    the tap is in the fdinfo of its descriptor; a nat has another tap,
    "inner", in a namespace of its own."""
    if not ti.sudo_ok():
        print("      (no passwordless sudo: no tap of %s deleted)" % name)
        return False
    pids = pids_of(name)
    if len(pids) != 1:
        raise Fail("%d %s process(es) for %s, 1 wanted" % (len(pids), kind, name))
    said = ti.sudo("sh", "-c", "grep -hs ^iff: /proc/%d/fdinfo/*" % pids[0]).stdout
    taps = [t for t in said.split()[1::2] if t.startswith("_k_")]
    if not taps:
        raise Fail("no tap of the net in the descriptors of the %s %s: %s"
                   % (kind, name, said.split()))
    mark = ti.syslog_mark()
    # as the helper sees it: the /run of a toy is not that of the host
    must(ti.sudo("nsenter", "--net=/proc/%d/root/run/netns/cloonix_%s"
                 % (pids[0], NET), ti.sudo_path("ip"), "link", "del", taps[0]),
         "ip link del %s" % taps[0])
    settle(name, lambda: False)
    kerr_since(mark, "the tap %s of %s deleted" % (taps[0], name), timeout=30,
               words=("%s %s tap %s: it is gone" % (kind, name, taps[0]),))
    print("      tap of the %s deleted: %s is gone" % (kind, name))
    no_process_left(name, "its tap deleted")
    return True


def no_process_left(name, what):
    time.sleep(2)
    left = [p for p in pgrep(name) if carries(cmdline(p), name)
            and carries(cmdline(p), NET)
            and "testfailures" not in cmdline(p)]
    if left:
        raise Fail("%s: process(es) still carry the name %s: %s"
                   % (what, name, " ".join(str(p) for p in left)))


# ---------------------------------------------------------------- scenarios

def t_setup():
    for net in (NET, PEER):
        must(cli("dump", "commands", net=net), "dump commands on %s" % net)
        erase(net)
    images = must(cli("dump", "images"), "dump images")
    for name in {CNT_ROOTFS, KVM_ROOTFS} - {""}:
        if not ti.in_bulk(name, images):
            raise Fail("%s is not in bulk" % name)
    add_cnt("tfA", "s")
    add_cnt("tfB", "s")
    must(cli("plug", "tfA", "eth0", "tflan", ack=5), "plug")
    must(cli("plug", "tfB", "eth0", "tflan", ack=5), "plug")
    wait_answer("tfA")
    wait_answer("tfB")
    address("tfA", 0, "10.11.11.1/24")
    address("tfB", 0, "10.11.11.2/24")
    ping("tfA", "10.11.11.2", 3)


class W:
    """How a refusal comes back: the exit code (1 the server said no, 2 the
    client did, None any but 0 and 3), words of its fault, and a KERR of the
    net in the syslog, wanted when the server refused."""
    def __init__(self, rc, words="", kerr=None):
        self.rc = (rc,) if isinstance(rc, int) else rc
        self.words = words
        self.kerr = (self.rc == (1,)) if kerr is None else kerr


BAD = [
    # names
    ("add", "cnt", "x" * 70, "eth=1", CNT_ROOTFS, W(1, "bad name")),
    ("add", "cnt", "a/b", "eth=1", CNT_ROOTFS, W(1, "bad name")),
    ("add", "cnt", "a b", "eth=1", CNT_ROOTFS, W(1, "bad name")),
    ("add", "cnt", "", "eth=1", CNT_ROOTFS, W(1, "bad name")),
    ("add", "cnt", "tfA", "eth=1", CNT_ROOTFS, W(1, "the name tfA is taken, by a container")),
    ("add", "cnt", "tflan", "eth=1", CNT_ROOTFS, W(1, "the name tflan is taken, by a lan")),
    ("add", "nat", "tfA", W(1, "the name tfA is taken, by a container")),
    ("add", "a2b", "tfA", W(1, "the name tfA is taken, by a container")),
    ("add", "tap", "x" * 20, W(1, "15 chars at most")),   # ifname limit
    ("add", "tap", "tfA", W(1, "the name tfA is taken, by a container")),
    # no name, a variable of a script left empty, and one too long
    ("del", "", W(1, "nothing has that name")),
    ("del", "x" * 70, W(1, "nothing has that name")),
    ("cnf", "", "stp=on", W(1, "bad name")),
    ("cnf", "x" * 70, "stp=on", W(1, "bad name")),
    ("dump", "lans", "x" * 70, W(1, "no lan is named")),
    ("plug", "tfA", "eth0", "", W(1, "bad name")),
    ("add", "cnt", "tfbad", "eth=1", "", W(1, "no image named")),
    # a word that would be dropped
    ("add", "cnt", "tfbad", "tfbad2", "eth=1", CNT_ROOTFS,
     W(2, "one name and one image")),
    ("add", "tap", "tfbad", "delay=1", W(2, "nothing after its name")),
    ("add", "a2b", "tfbad", "delay=50", W(2, "nothing after its name")),
    ("add", "c2c", "tfbad", PEER, "delay=1", W(2, "nothing else")),
    # numbers and words
    # eth= with nothing after it is a guest with no interface, allowed
    ("add", "cnt", "tfbad", "eth=xyz", CNT_ROOTFS, W(2, "eth=xyz: a whole number")),
    ("add", "cnt", "tfbad", "eth=%d" % 40, CNT_ROOTFS, W(1)),
    ("add", "cnt", "tfbad", "eth=4294967297", CNT_ROOTFS,
     W(2, "eth=4294967297: a whole number")),
    ("add", "cnt", "tfbad", "eth=\u00b2", CNT_ROOTFS,
     W(2, "a whole number")),
    ("add", "sat", "tfbad", "gateways=4294967297", W(2, "whole numbers")),
    # ram=0 and cpu=0 are taken as defaults by the server, on purpose
    ("add", "kvm", "tfbad", "ram=99999999", "cpu=1", "eth=1", KVM_ROOTFS,
     W(1, "the ram and swap of this host")),
    ("add", "kvm", "tfbad", "ram=%d" % (HOST_RAM + 1024), "cpu=1", "eth=1",
     KVM_ROOTFS, W(1, "the ram and swap of this host")),
    ("add", "kvm", "tfbad", "ram=abc", "cpu=1", "eth=1", KVM_ROOTFS,
     W(2, "megabytes")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=999", "eth=1", KVM_ROOTFS,
     W(1, "those of this host")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=%d" % (HOST_CPUS + 1), "eth=1",
     KVM_ROOTFS, W(1, "those of this host")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=-1", "eth=1", KVM_ROOTFS,
     W(2, "cpu=-1: a whole number")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=abc", "eth=1", KVM_ROOTFS,
     W(2, "cpu=abc: a whole number")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=2.5", "eth=1", KVM_ROOTFS,
     W(2, "cpu=2.5: a whole number")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1", "wlan=x", KVM_ROOTFS,
     W(2, "wlan=x: a whole number")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1", "wlan=99",
     KVM_ROOTFS, W(1, "radios at most")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1", "--no_such_flag",
     KVM_ROOTFS, W(2, "does not take --no_such_flag")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1",
     "mac_addr=eth3:02:00:00:00:00:01", KVM_ROOTFS,
     W(2, "names an interface this machine has not got")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1",
     "mac_addr=eth0:zz:00:00:00:00:01", KVM_ROOTFS, W(2, "wants hex bytes")),
    ("add", "cnt", "tfbad", "eth=1", "wlan=x", CNT_ROOTFS,
     W(2, "wlan=x: a whole number")),
    ("add", "cnt", "tfbad", "eth=1", "wlan=99", CNT_ROOTFS,
     W(1, "radios asked")),
    *((("add", "cnt", "tfbad", "eth=1", "wlan=1", CNT_ROOTFS,
        W(1, "sudo modprobe mac80211_hwsim radios=0")),)
      if not os.path.isdir("/sys/module/mac80211_hwsim") else ()),
    ("add", "cnt", "tfbad", "eth=1", "--no_such_flag", CNT_ROOTFS,
     W(2, "does not take --no_such_flag")),
    ("add", "cnt", "tfbad", "eth=1", "vmount=/no/such/dir:/mnt", CNT_ROOTFS,
     W(1, "not a directory the server")),
    ("add", "cnt", "tfbad", "eth=1", "vmount=/tmp:", CNT_ROOTFS,
     W(1, "<dir>:<guest path> wanted")),
    ("add", "cnt", "tfbad", "eth=1", "startup_env=NOVALUE", CNT_ROOTFS,
     W(1, "VAR=value wanted")),
    ("add", "cnt", "tfbad", "eth=1", "startup_env=A=two words", CNT_ROOTFS,
     W(1, "startup_env words: VAR=value wanted")),
    ("add", "cnt", "tfbad", "eth=1", "startup_env=A=1\nhost tfbad",
     CNT_ROOTFS, W(1, "one line of printable text")),
    ("add", "cnt", "tfbad", "eth=1", "startup_env=A=" + "x" * 300,
     CNT_ROOTFS, W(2, "299 bytes at most")),
    ("add", "nat", "tfnat2", "publish=8080", W(2, "hostport:guestport")),
    ("add", "nat", "tfnat2", "publish=0:80", W(2, "0 is not a port")),
    ("add", "nat", "tfnat2", "publish=8080:80/sctp", W(2, "tcp or udp")),
    ("add", "nat", "tfnat2", "publish=1.2.3:8080:80",
     W(2, "1.2.3 is not an ipv4 address")),
    # images
    ("add", "cnt", "tfbad", "eth=1", "no_such_image", W(1, "is not in|not found")),
    ("add", "cnt", "tfbad", "eth=1", "../../etc", W(1)),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1", "no_such.qcow2",
     W(1, "is not in|not found")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1",
     "install_cdrom=no_such.iso", KVM_ROOTFS, W(2, "install_cdrom")),
    ("add", "kvm", "tfbad", "ram=1024", "cpu=1", "eth=1",
     "added_disk=no_such.qcow2", KVM_ROOTFS, W(1, "not found")),
    ("add", "phy", "tfnosuchif0", W(1, "no host interface")),
    ("add", "phy", "lo", W(1, "not an ethernet interface")),
    # cabling
    ("plug", "nosuch", "tflan", W(1, "nothing has that name")),
    ("plug", "tfA", "eth9", "tflan", W(1, r"tfA has no eth\d, \d eth in all")),
    ("plug", "tfA", -1, "tflan", W(2, "is not an interface")),
    ("plug", "tfA", "eth0", "x" * 70, W(1, "bad name")),
    ("plug", "tfA", "eth0", "eth1", W(2, "word of an interface")),
    ("plug", "tfA", "eth0", "B", W(2, "word of an interface")),
    ("unplug", "tfA", "eth1", "tflan", W(1, r"tfA has no eth\d, \d eth in all")),
    ("unplug", "nosuch", "tflan", W(1, "nothing has that name")),
    ("unplug", "nosuch", W(1, "there : .*tfA")),
    ("unplug", "tfA", "eth0", "tfnolan", W(1)),            # not its lan
    ("plug", "tflan", "tfA", W(1, "no item is called tflan", kerr=False)),
    ("plug", "tfA", "wlan0", "cntwifi", W(1, "has no wlan0")),
    ("del", "nosuch", W(1, "nothing has that name")),
    ("del", "nosuch", "nosuch2", W(1, "(?s)del nosuch\\n.*del nosuch2\\n")),
    ("cnf", "tfA", "eth0", "delay=10", W(1, "try   : an a2b on the cable")),
    ("cnf", "tfA", "eth0", "snif=on", W(2, "knows, sniff meant")),
    ("del", "tflan", W(1, "goes away with the unplug")),
    ("del", "cntwifi", W(1, "nothing has that name|goes away")),
    # cnf
    ("cnf", "nosuch", "A2B", "delay=1", W(1, "no a2b of that name")),
    ("cnf", "tfA", "eth9", "sniff=on", W(1)),
    ("cnf", "nosuch", "sniff=on", W(1)),
    ("cnf", "tfA", "cpu=-1", "ram=0", W(2, "cpu=-1: a whole number")),
    ("cnf", "tfA", "cpu=abc", W(2, "cpu=abc: a whole number")),
    ("cnf", "nosuch", "publish=1:1", W(1, "no nat of that name")),
    ("cnf", "nosuch", "stp=on", W(1, "no lan of that name")),
    ("why", "nosuch", W(1, "no kvm and no container is named nosuch")),
    ("cnf", "tflan", "stp=maybe", W(2, "stp=on or stp=off")),
    ("cnf", "tfA", "x=1", W(2, "together")),
    ("cnf", "tfA", "x=a", "y=1", W(2, "whole numbers")),
    ("cnf", "tfA", "x=99999999999", "y=1", W(2, "whole numbers")),
    ("cnf", "tfA", "eth0", "angle=abc", W(2, "whole numbers")),
    ("cnf", "tfA", "note=" + "n" * 101, W(2, "100 bytes at most")),
    ("cnf", "tfA", "eth0", "cpu=10", W(2, "sniff=, angle= and link= only")),
    ("cnf", "tfA", "eth0", "link=cut", W(2, "link=down or link=up")),
    ("cnf", "tfA", "link=down", W(2, "the cable of an eth")),
    ("cnf", "tfA", "wlan0", "link=down", W(2, "the cable of an eth")),
    ("cnf", "tfA", "eth9", "link=down", W(1, "tfA has no eth9, 1 eth in all")),
    ("cnf", "tflan", "eth0", "link=down",
     W(1, "tflan is a lan, link= goes on a cnt or kvm")),
    ("cnf", "nosuch", "eth0", "link=down", W(1, "no cnt or kvm of that name")),
    ("cnf", "tfA", "sniff=maybe", W(2, "sniff=on or sniff=off")),
    ("cnf", "tfA", "cpu=10", "stp=on", W(2, "not a setting cloonix knows")),
    ("cnf", "tfA", "bogus=1", W(2, "not a setting cloonix knows")),
    ("cnf", "tfA", "ram=abc", W(2, "megabytes")),
    ("cnf", "nosuch", "A2B", "delay=abc", W(2, "one of delay=")),
    ("cnf", "nosuch", "A2B", "jitter=-1", W(2, "one of delay=")),
    ("cnf", "nosuch", "A2B", "damams=-1", W(2, "one of delay=")),
    ("cnf", "nosuch", "A2B", "burstms=x", W(2, "one of delay=")),
    ("cnf", "nosuch", "A2B", "profile=", W(2, "profile=<file>")),
    ("cnf", "nosuch", "A2B", "profile=/no/such/file.prof",
     W(2, "No such file")),
    ("cnf", "nosuch", "A2B", "profile=/etc", W(2, "Is a directory")),
    ("cnf", "nosuch", "B2A", "profile=off", W(1, "no a2b of that name")),
    # sat
    ("add", "sat", "tfsat", "gateways=5", W(1, "gateways=1..4")),
    ("add", "sat", "tfsat", "terminals=0", W(1, "terminals=1..28")),
    ("add", "sat", "tfsat", "terminals=29", W(1, "terminals=1..28")),
    ("add", "sat", "tfsat", "speed=3", W(2, "gateways=1..4 and terminals")),
    ("add", "sat", "tfsat", "gateways=x", W(2, "whole numbers")),
    ("add", "sat", "tfA", W(1, "the name tfA is taken, by a container")),
    ("cnf", "nosuch", "st1", "cra=100", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "nosuch", "show", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "nosuch", "topology=mesh", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "tfA", "st1", "cra=100", W(1, "tfA is a container, that goes on a sat")),
    ("cnf", "nosuch", "fade_down=/no/such/file", W(2, "No such file")),
    ("plug", "nosuch", "st1", "tflan", W(1)),
    # lte
    ("add", "lte", "tflte", "enbs=9",
     W(1, "enbs=1..8, pdns=1..4 and ues=1..28, 9 1 and 1 asked")),
    ("add", "lte", "tflte", "pdns=0",
     W(1, "enbs=1..8, pdns=1..4 and ues=1..28, 1 0 and 1 asked")),
    ("add", "lte", "tflte", "ues=29",
     W(1, "enbs=1..8, pdns=1..4 and ues=1..28, 1 1 and 29 asked")),
    ("add", "lte", "tflte", "cells=3",
     W(2, "enbs=1..8, gnbs=0..7, pdns=1..4 and ues=1..28, nothing else")),
    ("add", "lte", "tflte", "gnbs=8",
     W(1, "gnbs=8 refused, the en-gnbs of an lte, enbs and gnbs 8 at most, "
          "ues 14 at most with them")),
    ("add", "lte", "tflte", "gnbs=1", "ues=15",
     W(1, "gnbs=1 refused, the en-gnbs of an lte")),
    ("add", "lte", "tflte", "ues=x", W(2, "whole numbers")),
    ("add", "lte", "tfA", W(1, "the name tfA is taken, by a container")),
    ("cnf", "nosuch", "ue1", "power=off", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "nosuch", "sched=rr", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "tfA", "enb1", "bw=5", W(1, "tfA is a container, that goes on a sat")),
    ("cnf", "nosuch", "ue1", "path=/no/such/file", W(2, "No such file")),
    ("plug", "nosuch", "ue1", "tflan", W(1)),
    # nr
    ("add", "nr", "tfnr", "gnbs=9",
     W(1, "gnbs=1..8, dns=1..4 and ues=1..28, 9 1 and 1 asked")),
    ("add", "nr", "tfnr", "dns=5",
     W(1, "gnbs=1..8, dns=1..4 and ues=1..28, 1 5 and 1 asked")),
    ("add", "nr", "tfnr", "enbs=2",
     W(2, "gnbs=1..8, dns=1..4 and ues=1..28, nothing else")),
    ("add", "nr", "tfnr", "ues=x", W(2, "whole numbers")),
    ("add", "nr", "tfA", W(1, "the name tfA is taken, by a container")),
    ("cnf", "nosuch", "scs=15", W(1, "no a2b, sat, lte, nr or bt of that name")),
    ("cnf", "tfA", "gnb1", "bw=20", W(1, "tfA is a container, that goes on a sat")),
    ("cnf", "tfA", "dn1", "sst=2", W(1, "tfA is a container, that goes on a sat")),
    ("plug", "nosuch", "dn1", "tflan", W(1)),
    ("cnf", "nosuch", "publish=0:80", W(2, "0 is not a port")),
    ("cnf", "tflan", "mac_mangle=zz", W(1, "mac_mangle=zz")),
    # a setting of one kind sent to an item of another: what it is said
    ("cnf", "tfA", "publish=8080:80", W(1, "tfA is a container, publish= goes "
                                          "on a nat")),
    ("cnf", "tfA", "A2B", "delay=1", W(1, r"tfA is a container, A2B\|B2A "
                                       "goes on an a2b")),
    ("cnf", "tfA", "stp=on", W(1, "tfA is a container, stp= goes on a lan")),
    ("cnf", "tflan", "cpu=10", W(1, "tflan is a lan, cpu=\\|ram= goes on a "
                                    "cnt")),
    ("cnf", "nosuch", "cpu=10", W(1, "no cnt of that name")),
    ("cnf", "tflan", "mac_mangle=02:00:00:00:00:01",
     W(1, "tflan is a lan, mac_mangle= goes on a c2c")),
    ("dump", "ip", "tfA", "tfB", W(1, "tfA is a container, dump ip goes on a "
                                    "nat")),
    ("cnf", "nosuch", "eth0", "sniff=on", W(1, "nothing named nosuch is a "
                                               "kvm, cnt, tap, phy, nat")),
    # c2c
    ("add", "c2c", "tfc2c", "no_such_net", W(2, "unknown c2c destination")),
    ("add", "c2c", "tfA", PEER, W(1, "the name tfA is taken, by a container")),
    # the rest (x= y= and angle= take any name: a layout may be filed
    # before its object exists)
    ("save", "nosuch", "/tmp/x.qcow2", W(1, "no kvm and no container has "
                                           "that name")),
    ("save", "tfA", "/tmp/x.qcow2", W(2, "is not the name of an image")),
    ("scp", "/etc/hostname", "nosuch:/tmp/", W(None)),
    ("scp", "nosuch:/etc/hostname", "/tmp/", W(None)),
    ("scp", "/no/such/file", "tfA:/tmp/", W(2, "No such file")),
    ("ssh", "nosuch", "true", W(None)),
    ("dump", "nosuchkind", W(2, "missing or not known")),
    ("dump", "tpoo", W(2, "'tpoo' is none of them, topo meant")),
    ("add", "tpa", "tfY", W(2, "'tpa' is none of them, tap meant")),
    ("add", "nat", W(2, "takes : cloonix cli .* add nat <name>")),
    ("ssh", "tffA", "true", W(None, "there : .*tfA.* meant")),
    ("dump", "ip", "nosuch", "tfA", W(1, "no nat of that name")),
    ("trace", "nosuchkind", W(2, "no trace called")),
    ("sniff", "tfA", "eth0", "--count", "--bytes", W(2, "pick one of")),
    ("rpc", "[]", W(2, "one json object")),
    ("save", "tfA", W(2, "missing or not known")),
    ("scp", "/etc/hostname", "/tmp/x", W(2, "one of the two paths")),
    ("scp", "-r", "/no/such/dir", "tfA:/tmp/", W(2, "No such file")),
]


def kerr_since(mark, what, net=NET, timeout=5, words=()):
    """A KERR of the net in its syslog since mark (a mark of that syslog),
    with one of words in it when words are given: a path that leaves the
    normal one says so."""
    stamp = ("KERR: %s " % net).encode()
    words = [w.encode() for w in words]
    end = time.time() + timeout
    while not [l for l in ti.syslog_after(mark, ti.syslog_path(net))
               .splitlines() if stamp in l
               and (not words or any(w in l for w in words))]:
        if time.time() > end:
            raise Fail("%s: no KERR of %s%s in the syslog since" % (what, net,
                       " with %s" % " or ".join(w.decode() for w in words)
                       if words else ""))
        time.sleep(0.3)


def t_bad_input():
    before = topo()
    rows = BAD
    if no_kvm("the refusals of an add kvm beside a kvm image that exists"):
        rows = [l for l in BAD if not (l[:2] == ("add", "kvm") and "" in l)]
    wrong = []
    for line in rows:
        cmd, want = [str(x) for x in line[:-1]], line[-1]
        said = " ".join(cmd)
        busy_end = time.time() + 30
        while True:
            mark = ti.syslog_mark() if want.kerr else 0
            t = time.time()
            r = cli(*cmd, timeout=10, ack=40)
            dt = time.time() - t
            out = (r.stderr + r.stdout).strip()
            # a cloonix-kvm dying at its start keeps the name tfbad while it is
            # deleted: the next tfbad line waits, refused for its own fault
            if not ("tfbad" in cmd and "is a kvm" in out
                    and time.time() < busy_end):
                break
            time.sleep(1)
        # each line checked, every wrong one noted: one run, every fix
        if r.returncode == 0:
            wrong.append("accepted, should have been refused: %s\n%s"
                         % (said, r.stdout))
        elif r.returncode == 3:
            wrong.append("the client broke instead of refusing: %s\n%s"
                         % (said, out))
        elif not out:
            wrong.append("refused with no reason: %s" % said)
        elif want.rc and r.returncode not in want.rc:
            wrong.append("refused with exit %d, %s wanted (1 the server said "
                         "no, 2 the client did): %s\n%s"
                         % (r.returncode, " or ".join(str(c) for c in
                                                      want.rc), said, out))
        elif want.words and not re.search(want.words, out):
            wrong.append("refused, but not for its fault (%r wanted): %s\n%s"
                         % (want.words, said, out))
        elif dt > 45:
            wrong.append("took %.0fs to refuse: %s" % (dt, said))
        if want.kerr and r.returncode not in (0, 3):
            try:
                kerr_since(mark, said)
            except Fail as e:
                wrong.append(str(e))
            # one KERR site lets 10 lines through in 10 s: stay under that
            time.sleep(max(0.0, 1.1 - (time.time() - t)))
    time.sleep(2)
    after = topo()
    if after != before:
        raise Fail("dump topo moved under refused requests:\nbefore:\n%s\n"
                   "after:\n%s" % (before, after))
    server_answers("after the refusals")
    # the bound itself is taken: a kvm with every cpu of the host
    if not no_kvm("a kvm with every cpu of the host"):
        must(cli("add", "kvm", "tfmax", "ram=512", "cpu=%d" % HOST_CPUS,
                 KVM_ROOTFS, ack=60),
             "add kvm with the %d cpus of the host" % HOST_CPUS)
        must(cli("del", "tfmax", ack=60), "del tfmax")
        wait_topo("tfmax", False, timeout=60)
    # garbage on the doors port, each one said by doorways: a frame refused,
    # or a peer gone in the middle of one; the first byte is never 0x16, the
    # tls hello
    ip = cfg_value(NET, "cloonix_ip") or "127.0.0.1"
    port = int(cfg_value(NET, "cloonix_port") or 45211)
    rnd = random.Random(7)
    noise = lambda n: b"\x00" + bytes(rnd.randrange(256) for _ in range(n - 1))
    shapes = [noise(64), noise(4096), b"\xff" * 16,
              b"\x00\x00\x00\x00", b"\x7f\xff\xff\xff" + b"A" * 100,
              b"GET / HTTP/1.1\r\n\r\n", b'{"fctident":"dump","tid":0}\n',
              b"\x00" * 65536]
    for i, blob in enumerate(shapes):
        show("python socket -> %s:%d: %d bytes of garbage" % (ip, port, len(blob)))
        mark = ti.syslog_mark()
        try:
            s = socket.create_connection((ip, port), timeout=5)
            s.sendall(blob)
            s.settimeout(3)
            try:
                s.recv(4096)
            except OSError:
                pass
            s.close()
        except OSError as err:
            raise Fail("the doors port refused a connection: %s" % err)
        kerr_since(mark, "%d bytes of garbage on the doors port" % len(blob),
                   words=("doorways_sock.c:",))
    server_answers("after garbage on the doors port")
    if wrong:
        raise Fail("%d of the %d refusals wrong:\n%s"
                   % (len(wrong), len(rows), "\n".join(wrong)))


def kill_in_cnf(name, pids):
    """The a2b killed with a setting it has not answered: its client is told,
    not left to its 30 s."""
    for p in pids:
        kill9(p, "the a2b %s stopped" % name, signal.SIGSTOP)
    cnf = subprocess.Popen(ti.CLOONIX + ["cli", NET, "cnf", name, "A2B",
                                         "delay=1"], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True)
    time.sleep(1)
    for p in pids:
        kill9(p, "the a2b %s" % name)
    said = cnf.communicate(timeout=60)[0]
    if "gone before its answer" not in said:
        raise Fail("the cnf in flight at the kill of %s was told: %s"
                   % (name, said.strip() or "nothing"))


def sock_removed(node, num):
    """the socket of a capture removed from outside, a directory cleaned by
    hand: the next sniff finds it gone, another snf takes the place of the
    first, and the sniff captures"""
    name_num = "%s_%d" % (node, num)
    snfs = [p for p in pgrep("cloonix-snf")
            if cmdline(p).split()[1:2] == [NET] and
            cmdline(p).split()[-1] == name_num]
    if not ti.sudo_ok() or len(snfs) != 1:
        print("      (%s: the socket of the capture of %s not removed)"
              % ("%d snf seen" % len(snfs) if ti.sudo_ok() else
                 "no passwordless sudo", name_num))
        return
    # its own view of the files: the toy keeps them in its container
    sock = "/proc/%d/root%s/snf/%s_pcap_sock" % (
        snfs[0], cmdline(snfs[0]).split()[2], name_num)
    mark = ti.syslog_mark()
    must(ti.sudo("rm", sock), "rm the socket of the capture of %s" % name_num)
    s = Sniff(node, num, "icmp").start()
    ping(node, "10.11.11.2", 3)
    if s.stop() < 6:
        raise Fail("the sniff after the socket of %s was removed counts "
                   "nothing" % name_num)
    kerr_since(mark, "the socket of the capture of %s removed" % name_num,
               timeout=10, words=("its capture is up and",))
    print("      the socket of the capture of %s removed: another snf, the "
          "sniff captures" % name_num)


def t_killed():
    # the snf of a sniff: its client told, the next one waits for another
    s = Sniff("tfA", 0, "icmp").start()
    s.stop()
    snfs = [p for p in pgrep("cloonix-snf")
            if " %s" % NET in cmdline(p) and "tfA_0" in cmdline(p)]
    if snfs:
        mark = ti.syslog_mark()
        kill9(snfs[0], "the snf of tfA")
        kerr_since(mark, "the snf of tfA killed", timeout=30,
                   words=("snf of tfA",))
        s2 = Sniff("tfA", 0, "icmp").start()
        ping("tfA", "10.11.11.2", 3)
        if s2.stop() < 6:
            raise Fail("the sniff after the killed snf counts nothing")
    else:
        print("      (no cloonix-snf with tfA_0 in its command line, not "
              "killed)")
    sock_removed("tfA", 0)
    ping("tfA", "10.11.11.2", 3)

    # the a2b
    must(cli("add", "a2b", "tfa2b"), "add a2b")
    wait_topo("tfa2b", True)
    must(cli("unplug", "tfB", "eth0", "tflan"), "unplug")
    must(cli("plug", "tfa2b", "A", "tflan", ack=5), "plug")
    must(cli("plug", "tfa2b", "B", "tflanB", ack=5), "plug")
    must(cli("plug", "tfB", "eth0", "tflanB", ack=5), "plug")
    time.sleep(1)
    ping("tfA", "10.11.11.2", 3)
    mark = ti.syslog_mark()
    kill_in_cnf("tfa2b", pids_of("tfa2b") or
                pgrep("cloonix-a2b .* %s .* tfa2b" % NET))
    state = settle("tfa2b", lambda: ping("tfA", "10.11.11.2", 2, check=False))
    kerr_since(mark, "the a2b tfa2b killed", timeout=30, words=("a2b tfa2b",))
    print("      a2b killed: %s" % state)
    if state == "gone":
        no_process_left("tfa2b", "a2b killed")
    server_answers("after the a2b kill")
    if state == "back":
        must(cli("del", "tfa2b"), "del a2b")
        wait_topo("tfa2b", False)
    must(cli("add", "a2b", "tfa2b"), "add a2b again")
    wait_topo("tfa2b", True)
    if tap_deleted("tfa2b", "a2b"):
        must(cli("add", "a2b", "tfa2b"), "add a2b again")
        wait_topo("tfa2b", True)
    must(cli("del", "tfa2b"), "del a2b")
    wait_topo("tfa2b", False)

    # the sat: its helper, then a tap of it
    must(cli("add", "sat", "tfsat", "gateways=1", "terminals=1"), "add sat")
    wait_topo("tfsat", True)
    must(cli("plug", "tfsat", "st1", "tflan", ack=5), "plug")
    must(cli("plug", "tfsat", "gw1", "tflanB", ack=5), "plug")
    mark = ti.syslog_mark()
    for p in pids_of("tfsat") or pgrep("cloonix-sat .* %s .* tfsat" % NET):
        kill9(p, "the sat tfsat")
    state = settle("tfsat", lambda: False)
    kerr_since(mark, "the sat tfsat killed", timeout=30, words=("tfsat",))
    print("      sat killed: %s" % state)
    no_process_left("tfsat", "sat killed")
    server_answers("after the sat kill")
    must(cli("add", "sat", "tfsat", "gateways=1", "terminals=1"),
         "add sat again")
    wait_topo("tfsat", True)
    if tap_deleted("tfsat", "sat"):
        must(cli("add", "sat", "tfsat"), "add sat again")
        wait_topo("tfsat", True)
    must(cli("del", "tfsat"), "del tfsat")
    wait_topo("tfsat", False)

    # the lte: its helper, then a tap of it
    must(cli("add", "lte", "tflte", "enbs=1", "pdns=1", "ues=1"), "add lte")
    wait_topo("tflte", True)
    must(cli("plug", "tflte", "ue1", "tflan", ack=5), "plug")
    must(cli("plug", "tflte", "pdn1", "tflanB", ack=5), "plug")
    mark = ti.syslog_mark()
    for p in pids_of("tflte") or pgrep("cloonix-lte .* %s .* tflte" % NET):
        kill9(p, "the lte tflte")
    state = settle("tflte", lambda: False)
    kerr_since(mark, "the lte tflte killed", timeout=30, words=("tflte",))
    print("      lte killed: %s" % state)
    no_process_left("tflte", "lte killed")
    server_answers("after the lte kill")
    must(cli("add", "lte", "tflte", "enbs=1", "pdns=1", "ues=1"),
         "add lte again")
    wait_topo("tflte", True)
    if tap_deleted("tflte", "lte"):
        must(cli("add", "lte", "tflte"), "add lte again")
        wait_topo("tflte", True)
    must(cli("del", "tflte"), "del tflte")
    wait_topo("tflte", False)
    must(cli("unplug", "tfB", "eth0", "tflanB"), "unplug")
    must(cli("plug", "tfB", "eth0", "tflan", ack=5), "plug")
    time.sleep(1)
    ping("tfA", "10.11.11.2", 3)

    # the nat
    port = host_port_free()
    srv = subprocess.Popen([sys.executable, "-m", "http.server", str(port),
                            "--bind", "127.0.0.1"], cwd="/tmp",
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    probe = ("timeout 5 bash -c \"exec 3<>/dev/tcp/10.117.0.1/%d; "
             "printf 'GET / HTTP/1.0\\r\\n\\r\\n' >&3; head -c 8 <&3\"" % port)
    try:
        add_cnt("tfN", "s")
        must(cli("add", "nat", "tfnat"), "add nat")
        wait_topo("tfnat", True)
        must(cli("plug", "tfnat", "tflanN"), "plug")
        must(cli("plug", "tfN", "eth0", "tflanN"), "plug")
        wait_answer("tfN")
        address("tfN", 0, "10.117.0.10/24")
        ssh("tfN", "ip route replace default via 10.117.0.1")
        time.sleep(1)
        if not ssh("tfN", probe, check=False).startswith("HTTP/1.0"):
            raise Fail("the nat does not work before its kill")

        def nat_ok():
            return ssh("tfN", probe, check=False, quiet=True,
                       timeout=30).startswith("HTTP/1.0")
        # each the process named, never another in its place
        victims = {"nat": lambda: pids_of("tfnat")}
        says = {"nat": ("nat tfnat: its channel closed",)}
        for what in ("nat",):
            pids = victims[what]()
            if len(pids) != 1:
                raise Fail("%d %s process(es) for tfnat, 1 wanted"
                           % (len(pids), what))
            mark = ti.syslog_mark()
            kill9(pids[0], "the %s of tfnat" % what)
            state = settle("tfnat", nat_ok, timeout=120)
            kerr_since(mark, "the %s of tfnat killed" % what, timeout=30,
                       words=says[what])
            print("      %s killed: nat is %s" % (what, state))
            if state == "gone":
                no_process_left("tfnat", "%s killed" % what)
            server_answers("after the %s kill" % what)
            if state == "gone":
                must(cli("add", "nat", "tfnat"), "add nat again")
                wait_topo("tfnat", True)
                must(cli("plug", "tfnat", "tflanN"), "plug")
                time.sleep(2)
                if not nat_ok():
                    raise Fail("the nat added again after the %s kill does "
                               "not work" % what)
        if tap_deleted("tfnat", "nat"):
            must(cli("add", "nat", "tfnat"), "add nat again")
            wait_topo("tfnat", True)
        must(cli("del", "tfnat"), "del nat")
        wait_topo("tfnat", False)
        must(cli("del", "tfN"), "del")
        wait_topo("tfN", False)
    finally:
        srv.terminate()

    # the c2c
    name = "%s2%s" % (NET, PEER)
    add_cnt("tfP", "s", net=PEER)
    ti.add_c2c(name, "tflan", "tflanp")
    must(cli("plug", "tfP", "eth0", "tflanp", net=PEER), "plug peer")
    wait_answer("tfP", PEER)
    address("tfP", 0, "10.11.11.9/24", net=PEER)
    end = time.time() + 30
    while not ping("tfA", "10.11.11.9", 1, check=False) and time.time() < end:
        time.sleep(0.2)
    ping("tfA", "10.11.11.9", 3)
    # a c2c side is one process, it reads its tap itself: each side killed
    for net in (NET, PEER):
        victims = [p for p in pgrep("cloonix-c2c %s " % net)
                   if name in cmdline(p)]
        if len(victims) != 1:
            raise Fail("%d cloonix-c2c process(es) for %s on %s, 1 wanted"
                       % (len(victims), name, net))
        mark = ti.syslog_mark(ti.syslog_path(net))
        kill9(victims[0], "the c2c on %s" % net)
        # the side whose process died destroys itself and tells the other;
        # the master starts again and peers
        state = settle(name, lambda: c2c_peered(name, NET) and
                       ping("tfA", "10.11.11.9", 2, check=False), timeout=150)
        kerr_since(mark, "the c2c on %s killed" % net, net=net, timeout=30,
                   words=("c2c %s: its channel closed" % name,))
        print("      c2c killed on %s: c2c is %s" % (net, state))
        server_answers("after the c2c kill on %s" % net)
        if state == "gone":
            wait_topo(name, False, net=PEER, timeout=60)
            ti.add_c2c(name, "tflan", "tflanp")
            end = time.time() + 30
            while (not ping("tfA", "10.11.11.9", 1, check=False)
                   and time.time() < end):
                time.sleep(1)
            ping("tfA", "10.11.11.9", 3)
    must(cli("del", name), "del c2c")
    wait_topo(name, False)
    wait_topo(name, False, net=PEER)
    must(cli("del", "tfP", net=PEER), "del peer")

    # the cloonix-kvm of a kvm
    if not no_kvm("the cloonix-kvm of a kvm killed"):
        must(cli("add", "kvm", "tfK", "ram=1024", "cpu=1", "eth=1", KVM_ROOTFS),
             "add kvm")
        must(cli("plug", "tfK", "eth0", "tflan", ack=5), "plug")
        wait_answer("tfK", timeout=180)
        address("tfK", 0, "10.11.11.5/24")
        ping("tfA", "10.11.11.5", 3)
        kvms = [p for p in pgrep("cloonix-kvm") if
                re.match(r"\S*/cloonix-kvm tfK ", cmdline(p))]
        if not kvms:
            raise Fail("no cloonix-kvm process found for tfK")
        mark = ti.syslog_mark()
        kill9(kvms[0], "the cloonix-kvm of tfK")
        state = settle("tfK", lambda: answers("tfK", timeout=3), timeout=90)
        kerr_since(mark, "the cloonix-kvm of tfK killed")
        print("      cloonix-kvm killed: kvm is %s" % state)
        if state == "gone":
            no_process_left("tfK", "cloonix-kvm killed")
        server_answers("after the kill of cloonix-kvm")
        ping("tfA", "10.11.11.2", 3)
        if state == "back":
            must(cli("del", "tfK"), "del kvm")
            wait_topo("tfK", False)
        must(cli("add", "kvm", "tfK", "ram=1024", "cpu=1", "eth=1", KVM_ROOTFS),
             "add kvm again")
        wait_topo("tfK", True)
        must(cli("del", "tfK"), "del kvm")
        wait_topo("tfK", False, timeout=60)

    # the init of a cnt
    inits = [p for p in pids_of("tfB")]
    if not inits:
        inits = [p for p in pgrep("cloonixsbininit") if " tfB" in
                 cmdline(p)]
    if inits:
        mark = ti.syslog_mark()
        kill9(inits[0], "the init of tfB")
        state = settle("tfB", lambda: answers("tfB", timeout=3), timeout=90)
        kerr_since(mark, "the init of tfB killed", timeout=30,
                   words=("tfB: its process",))
        print("      cnt init killed: cnt is %s" % state)
        if state == "gone":
            no_process_left("tfB", "cnt init killed")
        server_answers("after the cnt init kill")
        ssh("tfA", "echo alive", quiet=True)
        if state == "back":
            must(cli("del", "tfB"), "del cnt")
            wait_topo("tfB", False)
    else:
        must(cli("del", "tfB"), "del cnt")
        wait_topo("tfB", False)
        print("      (no pid filed for tfB, its init was not killed)")
    add_cnt("tfB", "s")
    must(cli("plug", "tfB", "eth0", "tflan", ack=5), "plug")
    wait_answer("tfB")
    address("tfB", 0, "10.11.11.2/24")
    ping("tfA", "10.11.11.2", 3)


def t_aborted():
    tmp = tempfile.mkdtemp(prefix="testfailures_")
    try:
        src = os.path.join(tmp, "big.bin")
        big_file(src, 200)
        want = md5_host(src)
        before = fds_table()
        must(cli("scp", src, "tfA:/tmp/full.bin"), "scp up")
        for label, cmd in (
                ("scp up", ["cli", NET, "scp", src, "tfA:/tmp/cut.bin"]),
                ("scp down", ["cli", NET, "scp", "tfA:/tmp/full.bin",
                              os.path.join(tmp, "cut.bin")]),
                ("ssh stream", ["cli", NET, "ssh", "tfA",
                                "cat /dev/zero | head -c 800M"]),
                ("ssh sleep", ["cli", NET, "ssh", "tfA", "sleep 1000"]),
                ("sniff", ["cli", NET, "sniff", "tfA", "eth0", "--bytes"])):
            show("cloonix %s   (killed after 1.5s)" % " ".join(cmd))
            p = subprocess.Popen(ti.CLOONIX + cmd, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL,
                                 stdin=subprocess.DEVNULL)
            time.sleep(1.5)
            p.kill()
            p.wait()
            fds_back(before, "after an aborted %s" % label)
            server_answers("after an aborted %s" % label)
        time.sleep(3)
        # The exact aborted commands ("sleep 1000", "head -c 800M"), not the bare
        # words: guests run their own sleeps.
        left = ssh("tfA",
                   "pgrep -af 'sleep 1000|head -c 800M' | grep -v pgrep; true",
                   check=False).strip()
        if left:
            raise Fail("the aborted ssh left its command running in the "
                       "guest:\n%s" % left)
        back = os.path.join(tmp, "back.bin")
        must(cli("scp", "tfA:/tmp/full.bin", back), "scp down after the aborts")
        if md5_host(back) != want:
            raise Fail("the scp after the aborts is not intact")
        ssh("tfA", "rm -f /tmp/full.bin /tmp/cut.bin", quiet=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def t_ports():
    ip = cfg_value(NET, "cloonix_ip") or "127.0.0.1"
    port = int(cfg_value(NET, "cloonix_port") or 45211)
    web = cfg_value(NET, "cloonix_web")
    before = fds_table()
    show("100 connections to %s:%d held open for 15s" % (ip, port))
    socks = []
    for i in range(100):
        try:
            socks.append(socket.create_connection((ip, port), timeout=5))
        except OSError as err:
            raise Fail("connection %d to the doors port refused: %s" % (i, err))
    time.sleep(15)
    server_answers("with 100 connections held open")
    for s in socks:
        s.close()
    fds_back(before, "after 100 held connections", timeout=60)
    if web:
        ctx = ssl.create_default_context()
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        # each with the words of its KERR; no credentials is a 401 said by
        # nobody, the start of every login
        rnd = random.Random(3)
        noise = bytes(rnd.randrange(256) for _ in range(3000)).replace(
            b"\n", b"")
        reqs = [(b"GET / HTTP/1.1\r\nHost: x\r\n" + b"X-A: " + b"a" * 100000
                 + b"\r\n\r\n", "no end in its first"),
                (b"GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n"
                 b"Connection: Upgrade\r\nSec-WebSocket-Key: !!!!\r\n\r\n"
                 + os.urandom(2000), None),
                (noise, "header with no end"),
                (b"\r\n" * 5000, "cannot parse the request line")]
        for blob, said in reqs:
            show("tls -> web port %s: %d bytes" % (web, len(blob)))
            mark = ti.syslog_mark()
            try:
                raw = socket.create_connection((ip, int(web)), timeout=5)
                s = ctx.wrap_socket(raw)
                s.sendall(blob)
                s.settimeout(3)
                try:
                    s.recv(4096)
                except OSError:
                    pass
                s.close()
            except OSError:
                pass
            if said:
                kerr_since(mark, "%d bytes to the web port" % len(blob),
                           words=(said,))
        show("100 tls connections to the web port held 10s")
        socks = []
        for i in range(100):
            try:
                socks.append(socket.create_connection((ip, int(web)), timeout=5))
            except OSError as err:
                raise Fail("connection %d to the web port refused: %s" % (i, err))
        time.sleep(10)
        for s in socks:
            s.close()
        code = ti.web_status(web, NET, "wrong", ip)
        if code != "401":
            raise Fail("the web port after garbage answers %s to a wrong "
                       "password, not 401" % code)
        fds_back(before, "after the web port garbage", timeout=60)
    server_answers("after the ports")


def t_guests():
    # the agent killed inside the cnt
    ssh("tfA", "pkill -9 cloonix-agent; pkill -9 cloonix-cxp-srv", check=False)
    t = time.time()
    ti.wait_answer("tfA", timeout=120)
    print("      agent killed in the cnt: back after %.0fs" % (time.time() - t))
    if no_kvm("the agent killed, an interface flapped, a reboot, in a kvm"):
        return
    must(cli("add", "kvm", "tfK", "ram=1024", "cpu=1", "eth=1", KVM_ROOTFS),
         "add kvm")
    must(cli("plug", "tfK", "eth0", "tflan", ack=5), "plug")
    wait_answer("tfK", timeout=180)
    # the agent killed inside the kvm
    ssh("tfK", "pkill -9 cloonix-agent; pkill -9 cloonix-cxp-srv", check=False)
    t = time.time()
    ti.wait_agent_gone("tfK", timeout=40)
    ti.wait_answer("tfK", timeout=180)
    print("      agent killed in the kvm: back after %.0fs" % (time.time() - t))
    # its port to the host held 40 s by another program: the launch of the
    # agent fails, and is made again
    mark = ti.syslog_mark()
    ssh("tfK", "setsid sh -c 'pkill -9 cloonix-agent; for i in $(seq 50); do "
        "(exec 3<>/dev/virtio-ports/net.cloon.0; sleep 40) && break; "
        "sleep 0.1; done' >/dev/null 2>&1 &", check=False)
    t = time.time()
    ti.wait_agent_gone("tfK", timeout=40)
    kerr_since(mark, "the agent of tfK launched, its port held", timeout=60,
               words=("launcher exited 2",))
    ti.wait_answer("tfK", timeout=180)
    print("      its port held 40 s by another: back after %.0fs"
          % (time.time() - t))
    # an interface flapped
    ssh("tfK", "ip addr add 10.11.11.5/24 dev eth0; ip link set eth0 up")
    ping("tfA", "10.11.11.5", 3)
    ssh("tfK", "ip link set eth0 down; sleep 2; ip link set eth0 up")
    time.sleep(2)
    ping("tfA", "10.11.11.5", 3)
    # a reboot from inside
    ssh("tfK", "reboot", check=False, timeout=30)
    t = time.time()
    time.sleep(5)
    wait_answer("tfK", timeout=240)
    print("      reboot from inside the kvm: back after %.0fs" % (time.time() - t))
    ssh("tfK", "ip addr add 10.11.11.5/24 dev eth0; ip link set eth0 up",
        check=False)
    ping("tfA", "10.11.11.5", 3)
    # the rebooted kvm keeps its ssh while its cable moves
    out = tempfile.TemporaryFile("w+")
    show("cloonix cli %s ssh tfK \"for i in $(seq 20); do echo $i; "
         "sleep 0.5; done\"" % NET)
    p = subprocess.Popen(ti.CLOONIX + ["cli", NET, "ssh", "tfK",
                         "for i in $(seq 20); do echo $i; sleep 0.5; done"],
                         stdout=out, stderr=subprocess.STDOUT,
                         stdin=subprocess.DEVNULL)
    time.sleep(1)
    must(cli("cnf", "tfK", "eth0", "link=down"), "link=down")
    must(cli("cnf", "tfK", "eth0", "link=up"), "link=up")
    rc = p.wait(timeout=60)
    out.seek(0)
    lines = out.read().split()
    if rc or lines != [str(i) for i in range(1, 21)]:
        raise Fail("an ssh to a kvm cut by its link=down: rc %d, %d lines of "
                   "20, %s" % (rc, len(lines), " ".join(lines[-6:])))
    must(cli("del", "tfK"), "del kvm")
    wait_topo("tfK", False, timeout=60)


def t_image_owner():
    ti.need_bulk()
    if not ti.sudo_ok():
        print("      (no passwordless sudo: the owner of the image is not changed)")
        return
    src = os.path.join(BULK, CNT_ROOTFS)
    if not os.path.isdir(src):
        # the extracted tree of the tar.gz image
        add_cnt("tfO", "s")
        wait_answer("tfO", timeout=240)
        must(cli("del", "tfO"), "del")
        wait_topo("tfO", False)
        src = src + "_targz"
    if not os.path.isdir(src):
        print("      (%s is not a directory here: not changed)" % src)
        return
    # A copy owned by root, what another user's net would find. The image
    # itself is never chowned: a chown clears the setuid bits of its files.
    path = os.path.join(BULK, "tforoot")
    ti.sudo("rm", "-rf", path)
    must(ti.sudo("cp", "-a", src, path), "copy the image")
    try:
        must(ti.sudo("chown", "-R", "root:root", path), "chown the copy to root")
        ti.add_cnt("tfO", "s", rootfs="tforoot")
        wait_answer("tfO")
        must(cli("del", "tfO"), "del")
        wait_topo("tfO", False)
        st = os.stat(path)
        print("      %s chowned to root: add cnt worked (the tree is "
              "idmapped from its owner, uid %d)" % (path, st.st_uid))
    finally:
        ti.sudo("rm", "-rf", path)


def web_after_start(t0):
    """A page left open on the net, as it gets the net back: when the web
    port accepts, serves the page, gives the first frame of /topo."""
    if not cfg_value(NET, "cloonix_web"):
        print("      (no cloonix_web for %s: the page not timed)" % NET)
        return
    w, got = Web(), {}
    show("https://%s/ and its /topo every 0.1 s after the start" % w.host)
    while "page" not in got and time.time() < t0 + 30:
        try:
            socket.create_connection(("127.0.0.1", int(w.port)),
                                     timeout=1).close()
            got.setdefault("accepts", time.time() - t0)
            if w.request("GET", "/", quiet=True)[0] == 200:
                got["page"] = time.time() - t0
        except (OSError, Fail):
            pass
        if "page" not in got:
            time.sleep(0.1)
    if "page" not in got:
        raise Fail("the web port after the start: %s, no page in 30 s"
                   % ("it accepts at %.1f s" % got["accepts"]
                      if "accepts" in got else "nothing accepted"))
    ws = w.ws("/topo", quiet=True)
    try:
        if not ws.frames(10, first=True):
            raise Fail("the web port after the start: /topo gives no frame "
                       "in 10 s")
    finally:
        ws.close()
    print("      the web port after the start: accepts at %.1f s, the page "
          "at %.1f s, the first frame of /topo at %.1f s"
          % (got["accepts"], got["page"], time.time() - t0))


def net_gone(what):
    """Nothing left of the net: its processes, namespaces and mounts."""
    end = time.time() + 90
    while time.time() < end:
        # in a toy, proxymous and its box go with the server
        left = [p for p in pgrep("cloonix-") if " %s" % NET in
                cmdline(p)
                and "testfailures" not in cmdline(p)]
        if not left:
            break
        time.sleep(0.2)
    if left:
        raise Fail("90s after %s, processes of the net remain:\n" % what
                   + "\n".join("  %d %s" % (p, cmdline(p)[:120])
                               for p in left))
    ns = [l for l in ti.netns_list() if l.startswith("cloonix_%s" % NET)]
    if ns:
        raise Fail("%s: network namespaces of the net remain: %s"
                   % (what, " ".join(ns)))
    mounts = [l for l in open("/proc/self/mountinfo")
              if "/var/lib/cloonix/%s/" % NET in l]
    if mounts:
        raise Fail("%s: %d mount(s) of the net remain:\n%s"
                   % (what, len(mounts), "\n".join(l.strip()[:160] for l in mounts[:5])))


def net_again():
    """Started again, it makes a container."""
    must(ti.net_restart(NET), "net start")
    web_after_start(time.time())
    end = time.time() + 30
    while time.time() < end and cli("dump", "commands", quiet=True).returncode:
        time.sleep(0.2)
    server_answers("after the restart")
    add_cnt("tfR", "s")
    wait_answer("tfR")
    must(cli("del", "tfR"), "del")
    wait_topo("tfR", False)


def t_net_kill():
    if KVM_ROOTFS:
        must(cli("add", "kvm", "tfK", "ram=1024", "cpu=1", "eth=1",
                 KVM_ROOTFS), "add kvm")
    else:
        print("      tfK is a cnt: %s" % NO_KVM)
        add_cnt("tfK", "v")
    must(cli("plug", "tfK", "eth0", "tflan", ack=5), "plug")
    must(cli("add", "nat", "tfnat"), "add nat")
    must(cli("add", "a2b", "tfa2b"), "add a2b")
    must(cli("add", "tap", "tftap"), "add tap")
    # captures still running when the net goes
    for name, itf in (("tfnat", []), ("tfa2b", ["A"]), ("tftap", [])):
        must(cli("cnf", name, *itf, "sniff=on", ack=60),
             "cnf %s sniff=on" % " ".join([name] + itf))
    s = Sniff("tfA", 0, "").start()
    wait_answer("tfK", timeout=180)
    mark = ti.syslog_mark()
    # asked twice at once: one stop, both callers answered alike
    show("cloonix stop %s  (twice at once)" % NET)
    stops = [subprocess.Popen(ti.CLOONIX + ["stop", NET],
                              stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT,
                              stdin=subprocess.DEVNULL) for _ in range(2)]
    outs = [p.communicate(timeout=300)[0].decode(errors="replace")
            for p in stops]
    s.stop()
    if stops[0].returncode != stops[1].returncode:
        raise Fail("two stops at once answered differently: exit %d and %d"
                   "\n%s\n%s" % (stops[0].returncode, stops[1].returncode,
                                 outs[0].strip(), outs[1].strip()))
    net_gone("cloonix stop")
    stamp = "KERR: %s " % NET
    lines = [l for l in ti.syslog_after(mark).decode("utf-8", "replace")
             .splitlines() if stamp in l]
    stopped = [l for l in lines if "INFO stopped, all its processes ended"
               in l]
    again = [l for l in lines if "stop asked again while the net stops" in l]
    errors = [l for l in lines if " ERROR " in l]
    if len(stopped) != 1:
        raise Fail("two stops at once: %d INFO stopped line(s), one wanted"
                   % len(stopped))
    if len(again) != 1:
        raise Fail("two stops at once: %d line(s) saying the second waits "
                   "for the first, one wanted" % len(again))
    if errors:
        raise Fail("the stop of %s, its captures running: %d ERROR line(s):"
                   "\n  %s" % (NET, len(errors), "\n  ".join(errors[:5])))
    print("      two stops at once, captures running: one stop, both "
          "answered alike, no ERROR")
    net_again()
    erase(PEER)


def t_lan_lost():
    """cloonix-lan killed: no lan works without it, the net says so and
    stops whole, where it stayed there refusing everything."""
    if not ti.TOY and not ti.sudo_ok():
        raise ti.Skip("cloonix-lan runs as root and there is no passwordless "
                      "sudo to kill it")
    add_cnt("tfR", "v")
    must(cli("plug", "tfR", "eth0", "tflan"), "plug")
    for kind, name in (("nat", "tfnat"), ("tap", "tftap")):
        must(cli("add", kind, name), "add " + kind)
        must(cli("plug", name, "tflan"), "plug " + name)
    mark = ti.syslog_mark()
    pids = [p for p in pgrep("cloonix-lan")
            if cmdline(p).split()[1:2] == [NET]]
    if len(pids) != 1:
        raise Fail("%d cloonix-lan of the net, one wanted" % len(pids))
    kill9(pids[0], "cloonix-lan")
    net_gone("the kill of cloonix-lan")
    if os.path.exists("/sys/class/net/tftap"):
        raise Fail("the tap tftap is still on the host")
    said = ti.syslog_after(mark).decode("utf-8", "replace")
    if "cloonix-lan is lost" not in said:
        raise Fail("no KERR says that cloonix-lan is lost")
    print("      cloonix-lan killed: said, the net stopped whole")
    net_again()


BROKEN = []


def on_clean_net(fn):
    """The scenario after one that failed starts from the net of the setup:
    what the failure left would make it fail too."""
    def played():
        if BROKEN:
            print("      the net made again after the failure of %s"
                  % BROKEN.pop())
            t_setup()
        try:
            fn()
        except ti.Skip:
            raise
        except Exception:
            BROKEN.append(fn.__name__)
            raise
    return played


SCENARIOS = (
    ("setup", t_setup),
    ("bad input", on_clean_net(t_bad_input)),
    ("killed helpers", on_clean_net(t_killed)),
    ("aborted clients", on_clean_net(t_aborted)),
    ("garbage and floods on the ports", on_clean_net(t_ports)),
    ("guests that misbehave", on_clean_net(t_guests)),
    ("image owner", on_clean_net(t_image_owner)),
    ("net kill and restart", on_clean_net(t_net_kill)),
    ("cloonix-lan lost", on_clean_net(t_lan_lost)),
)


def main():
    ti.run_checks(SCENARIOS, "testfailures: things going wrong on %s, peer %s"
                  % (NET, PEER), "EVERY FAULT WAS HANDLED")


if __name__ == "__main__":
    main()
