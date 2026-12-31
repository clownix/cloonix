#!/usr/bin/env python3
r"""testitall - every item of cloonix, one short check each, stop at the first
that does not hold.

    ./testitall.py [net] [peer]          defaults: nemo mito

Run by top_testitall.sh between the start of the two nets and the doc checks;
runs alone too, on two nets already up. Both nets are erased first.

The checks, in the order they run. A sniff is a "cloonix cli sniff" with a
filter, counted while the traffic runs, so every item is checked twice: the
guest says it worked, and the switch shows the packets.

  net        both nets answer cloonix list
  kvm boot   two kvm are created first, not cabled, and boot while the
             container checks run
  cnt+lan    two cnt on one lan, a ping; sniff icmp counts it, sniff arp
             counts the resolution, a filter that matches nothing counts 0;
             why gives the box pid and an agent that answers
  eth kinds  a sniff on a not sniffed eth arms it and works; sniff=off
             takes it out of dump commands, sniff=on puts it back
  unplug     unplug: the ping fails, the lan is gone from dump topo;
             plug again: the ping is back; a plug onto its own lan is done
             already, onto another lan it moves; an unplug finds the lan
  cable      cnf eth0 link=down: the guest has no carrier, no ping
             crosses, dump json and dump commands say it, twice is done
             already; a sniff=on, an unplug and a plug leave it cut;
             link=up brings the carrier and the ping back; dump reach
             says ok both ways, ipv4 and ipv6, one address short for an
             ipv6 of a prefix the other has not, -- once cut; an eth it has not
             and a lan are refused
  del    the container is gone from the topology and from ssh
  scp        a file there and back, a directory with scp -r
  vmount     vmount= shows a host file in the guest, startup_env= reaches
             the environment of pid 1
  cnf caps   cpu=25 ram=100 is read back from the cgroup, 0 lifts it
  stp        cnf <lan> stp=on|off, and rstp=on, are read back in the lan itself
  dump       config topo json drawing commands pid images namespaces
             lans all answer, json is json, commands holds the adds,
             topo in 0.6 s at most; pid its cpu% of the half second
             after it and its avg%, 0.5 s later at least; three dump images
             at once see a file put in bulk just before, none once it is
             gone
  position   cnf x= y= and cnf eth0 angle= are acknowledged
  tap        the host end exists; with sudo, 172.26.198.1/24 on it
             (TESTITALL_TAP_NET changes the /24, the only address the host
             carries) and a ping from the guest, sniffed on the guest; then
             a nat on its lan: both ports protected, and with sudo and an
             ipv6 default route on the host, an RS sent out of the tap gets
             no RA and the host takes no address nor route
  nat cnt    static 10.117.0.10, a server on the loopback of the host
             reached at 10.117.0.1, sniffed on the guest; dump ip gives
             10.117.0.10
  a2b        a clean cable, delay=100 raises the rtt, loss=5000 halves the
             ping, the two sniffs show fewer packets past the cable than
             before it, 0 restores
  c2c        a c2c to the peer net, tcp and udp both peered, a lan on each
             side, a ping across, arp and icmp sniffed on the far side,
             the c2c gone from both nets after del
  flow lan   iperf3 between two perf_trixie containers on one lan
  flow sniff the same run under an unfiltered sniff that is read (packets
             counted, throughput kept), then under one whose client never
             reads its stdout: the lan keeps its rate, the server still
             answers, and a fresh sniff works after the stalled one is killed
  flow scp   48 MB through the agent, md5 both ways, alone and then while
             an iperf3 and a sniff of it run on the same doors connection
  flow a2b   rate=1000 kB/s on A2B: iperf3 reads 8 Mbit/s that way and
             stays fast the other way; 0 restores
  flow c2c   iperf3 tcp and udp 20 Mbit/s to a perf_trixie on the peer net
  flow nat   with iperf3 on the host: cnt to 10.117.0.1 through the nat,
             host to the cnt through publish=
  kvm        the two kvm answer, why says its pid, the agent and its
             startup done; kvm-kvm ping and kvm-cnt ping, sniff on a
             kvm interface, a not sniffed one armed by the sniff, scp to a kvm
  kvm cable  the cable of a kvm eth cut: no carrier, no ping;
             mended: both back
  nat kvm    dhclient gets 10.117.0.10 (dhcp sniffed), dump ip gives it,
             publish= reaches a server in the kvm from the host, on
             127.0.0.1 only when given that address, publish=none stops
             it, the internet when the host has it
  flow kvm   32 MB by scp over the virtio serial, md5 both ways
  save       save writes a qcow2
  web        https refuses a wrong password, accepts the right one
  del all    both nets empty

A phy takes the interface TESTITALL_PHY names, or a veth made through sudo
(tisubphy0, its peer in the netns tisubphy0ns). Not covered here: files and
ssh on a terminal (sub_guest_shell), webshark (the sub_webshark_*), the
consoles and the desktop of the web (sub_web_consoles). mac_mangle of a
c2c is sub_c2c_mac_mangle.

The flows need the image perf_trixie (vm_create/cnt_kvm_demo/
cnt_perf_trixie.sh: iperf3, socat, curl, python3); TESTITALL_PERF names
another. A toy run (TESTITALL_TOY) takes no image of bulk: every container
on self_rootfs, the root of the toy, whose cloonfs holds what the tests run
in a container, and no kvm: a check of a kvm is a SKIP, said and listed in
/tmp/test_skips.txt. A check that fails is told whole, with the topology of
the net then, and the next check goes on: one run gives every failure, all
listed at the end, exit 1; a failure of list ends the run.
Standard library only.
"""
import atexit
import base64
import json
import http.server
import os
import random
import re
import shutil
import signal
import socket
import ssl
import stat
import subprocess
import syslog
import sys
import tempfile
import threading
import time
import traceback

import points

# The sbin directories in the PATH of every command run: a login of user
# has none on some distros (alpine), and ip lives there.
os.environ["PATH"] = ":".join(
    [d for d in os.environ.get("PATH", "").split(":") if d]
    + [d for d in ("/usr/local/sbin", "/usr/sbin", "/sbin")
       if d not in os.environ.get("PATH", "").split(":")])
# Started by nohup and an &, a run has its ctrl-c ignored, its children too:
# the sniffs are ended by one.
if signal.getsignal(signal.SIGINT) == signal.SIG_IGN:
    signal.signal(signal.SIGINT, signal.default_int_handler)

CLOONIX = ([sys.executable, os.environ["CLOONIX_CLIENT"]]
           if os.environ.get("CLOONIX_CLIENT") else ["cloonix"])
# TESTITALL_TOY: directory holding one toy per net, restarted with <dir>/<net>/<net>cmd.
# A toy has its own netns: a tap of the net is not a host interface.
TOY = os.environ.get("TESTITALL_TOY", "")
BULK = os.environ.get("TESTITALL_BULK", "/var/lib/cloonix/bulk")
NET = sys.argv[1] if len(sys.argv) > 1 else "nemo"
PEER = sys.argv[2] if len(sys.argv) > 2 else "mito"
if TOY:
    CNT_ROOTFS = PERF_ROOTFS = FLOW_ROOTFS = "self_rootfs"
    KVM_ROOTFS = ""
else:
    CNT_ROOTFS = os.environ.get("TESTITALL_CNT", "trixie")
    PERF_ROOTFS = os.environ.get("TESTITALL_PERF", "perf_trixie")
    FLOW_ROOTFS = os.environ.get("TESTBIGFLOWS_IMAGE", "flow_trixie")
    KVM_ROOTFS = os.environ.get("TESTITALL_KVM", "trixie.qcow2")
NO_BULK = "a toy run takes no image of bulk"
NO_KVM = "a toy run makes no kvm, it takes no image of bulk"
SKIPS_FILE = "/tmp/test_skips.txt"
# The one address the host itself carries, on the tap: every other address
# of this file lives inside a cloonix namespace and reaches no host route.
TAP_NET = os.environ.get("TESTITALL_TAP_NET", "172.26.198")

sys.stdout.reconfigure(line_buffering=True)

T0 = time.time()
LAST = []          # the last commands given, printed on a failure
SHOW_LOCK = threading.Lock()


class Fail(Exception):
    pass


class Skip(Exception):
    """What this run cannot check: said, and the next check goes on."""


def proxy_dir(net):
    """the directory in memory of the sockets of net, PROXYSHARE_IN_<net>,
    the same path on the host for a bundle and a toy"""
    return "/dev/shm/cloonix_%s" % net


def skipped(what, why):
    print("      SKIP %s: %s" % (what, why))
    try:
        with open(SKIPS_FILE, "a") as f:
            f.write("%s %s: %s\n" % (os.path.basename(sys.argv[0]), what, why))
    except OSError:
        pass


def need_kvm():
    """A check of a kvm ends here in a run that makes none."""
    if not KVM_ROOTFS:
        raise Skip(NO_KVM)


def need_bulk():
    """A check on an image of bulk ends here in a toy run."""
    if TOY:
        raise Skip(NO_BULK)


def no_kvm(what):
    """True, the part said skipped, in a run that makes no kvm."""
    if KVM_ROOTFS:
        return False
    skipped(what, NO_KVM)
    return True


def show(line):
    """a command given, whole on its line even from two threads at once; one
    given again until its answer changes, a single line"""
    with SHOW_LOCK:
        if LAST[-1:] == [line]:
            return
        LAST.append(line)
        del LAST[:-12]
        sys.stdout.write(line + "\n")


def fail_report(name, err, net, more=()):
    """A check failed by err in name: the lines of more, the last commands
    given and the topology of the net then, each command at the start of
    its line to be cut and pasted; the run goes on after it."""
    print()
    print("FAILED: %s" % name)
    print("  %s" % str(err).replace("\n", "\n  "))
    for line in more:
        print("  %s" % line)
    print("the trace recorders of %d cloonix process(es) asked: their lines "
          "are in the syslog, KERR ... TRACE" % recorders_ask())
    print("the last commands given:")
    for line in LAST:
        print(line)
    print("the topology of %s then, the run going on after it:" % net)
    print("cloonix cli %s dump topo" % net)
    try:
        r = subprocess.run(CLOONIX + ["cli", net, "dump", "topo"],
                           capture_output=True, text=True, timeout=20,
                           stdin=subprocess.DEVNULL)
        out = (r.stdout or r.stderr).strip().splitlines()
    except subprocess.TimeoutExpired:
        out = ["no answer in 20 s"]
    for line in out[:40]:
        print("  %s" % line)
    if len(out) > 40:
        print("  ... %d lines more" % (len(out) - 40))


def failures_said(failed, total, what):
    """The failures of a run that went on after each, one line each."""
    print()
    print("%d %s of %d failed, the run going on after each; the first is "
          "the one to read first, a later one may come from it:"
          % (len(failed), what, total))
    for name, err in failed:
        line = (str(err).strip().splitlines() or ["no reason given"])[0]
        print("    %s: %s" % (name, line[:200]))


def lib_cloonix(net):
    """/var/lib/cloonix/<net> of the bundle, or of the toy, whose /var is
    its cloonfs/var."""
    if TOY:
        return "%s/%s/rootfs/cloonix/cloonfs/var/lib/cloonix/%s" % (TOY, net,
                                                                   net)
    return "/var/lib/cloonix/%s" % net


def lans_made(net=None):
    """The lans the kernel holds: {lan: stp on}."""
    out = must(cli("dump", "lans", net=net, quiet=True), "dump lans")
    return dict((l.split()[0], l.split()[-1] == "on")
                for l in out.splitlines() if l[:1].strip())


def lan_ports(lan, net=None):
    """The ports of a lan as the kernel holds them: [(item, isolated)], None
    for a lan that is not there."""
    r = cli("dump", "lans", lan, net=net, quiet=True)
    if r.returncode:
        return None
    got = re.findall(r"(?m)^  (.+?) +(\S+) +sent \d+ received", r.stdout)
    return [(who, "isolated" in state) for who, state in got]


# MEM_DIRS of glob_common.h: links of the work dir into proxy_dir(net)
MEM_DIRS = ("sock", "dtach", "c2c", "nat_m", "a2b", "log")


def mem_socks(net, cnt):
    """What is wrong with the sockets of net: each MEM_DIRS a link to its
    namesake in memory, sock/ holding those of the server, of cloonix-lan and
    of the agent of cnt, no socket left on the disk in the work dir, a kvm's
    or the mount dir of the agent of cnt."""
    root, mem, bad = lib_cloonix(net), proxy_dir(net), []
    for d in MEM_DIRS:
        p, want = os.path.join(root, d), os.path.join(mem, d)
        if not os.path.islink(p) or os.readlink(p) != want:
            bad.append("%s is not a link to %s" % (p, want))
    for s in ("cloonix_switch", "doors_ctrl_sock", "lan", "cnt_%s/sock" % cnt):
        p = os.path.join(mem, "sock", s)
        if not (os.path.lexists(p) and stat.S_ISSOCK(os.lstat(p).st_mode)):
            bad.append("%s is not a socket" % p)
    vm, cd = os.path.join(root, "vm"), os.path.join(root, "cnt", cnt)
    dirs = [root] + ([os.path.join(vm, v) for v in os.listdir(vm)]
                     if os.path.isdir(vm) else [])
    dirs += [os.path.join(cd, m, "mountbear") for m in os.listdir(cd)
             if m.startswith("mnt")]
    for d in dirs:
        for f in os.listdir(d):
            if stat.S_ISSOCK(os.lstat(os.path.join(d, f)).st_mode):
                bad.append("%s/%s is a socket on the disk" % (d, f))
    return bad


def cli(*args, net=None, ack=None, quiet=False, timeout=None):
    net = net or NET
    a = [str(x) for x in args]
    cmd = list(CLOONIX)
    wait = ack if ack is not None else timeout
    if wait is not None:
        cmd += ["--wait", str(wait)]
    cmd += ["cli", net] + a
    if not quiet:
        show("cloonix cli %s %s"
             % (net, " ".join('"%s"' % x if " " in x else x for x in a)))
    t = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True,
                       stdin=subprocess.DEVNULL)
    if not r.returncode:
        points.felt(net, a, t)
    return r


def must(r, what):
    if r.returncode:
        raise Fail("%s: %s" % (what, (r.stderr + r.stdout).strip()
                               or "no output"))
    return r.stdout


def ssh(node, cmd, net=None, check=True, quiet=False, timeout=300):
    net = net or NET
    if not quiet:
        show('cloonix cli %s ssh %s "%s"' % (net, node, cmd))
    try:
        r = subprocess.run(CLOONIX + ["cli", net, "ssh", node, cmd],
                           capture_output=True, text=True, timeout=timeout,
                           stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired as err:
        # A Fail, not a traceback: the run reports it with its context and
        # what was gathered so far.
        got = (err.stdout or b"")[-400:]
        raise Fail("%s: %s\n  -> no answer in %ds%s%s"
                   % (node, cmd, timeout, "\n  " if got else "",
                      got.decode("utf-8", "replace") if got else ""))
    if check and r.returncode:
        raise Fail("%s: %s\n  -> %s" % (node, cmd,
                                        (r.stderr + r.stdout).strip()))
    return r.stdout


def answers(node, net=None, timeout=3):
    """timeout None: the whole wait of the client."""
    wait = ["--wait", str(timeout)] if timeout else []
    t = time.time()
    r = subprocess.run(CLOONIX + wait + ["cli", net or NET,
                                         "ssh", node, "echo yes"],
                       capture_output=True, text=True,
                       stdin=subprocess.DEVNULL)
    if "yes" in r.stdout:
        points.felt(net or NET, ["ssh_echo"], t)
    return "yes" in r.stdout


def ping_ok(node, net=None):
    """The agent's liveness as the server holds it: ftopo's ping_ok of the
    cnt or kvm, what makes it blue on the canvas."""
    for kind in ("cnt", "kvm"):
        for obj in ftopo(net).get(kind, []) or []:
            if obj.get("name") == node:
                return bool(obj.get("ping_ok"))
    return False


def wait_agent_gone(node, net=None, timeout=30):
    """After the agent of a guest was killed or stopped: the server's ping
    to it seen unanswered, which takes doorways some 15 s; till then the old
    ping_ok still says yes."""
    end = time.time() + timeout
    while time.time() < end:
        if not ping_ok(node, net):
            return
        time.sleep(0.2)
    raise Fail("the agent of %s silenced, and the server still pings it ok "
               "after %ds" % (node, timeout))


def wait_answer(node, net=None, timeout=90):
    """The server's ping answered AND an ssh through: no byte pipe left to a
    booting agent, and after an agent died the exec server alone can answer
    an ssh while a kvm's watchdog has yet to relaunch the agent (30 s or
    more), a command sent then lands on that relaunch and is cut."""
    start = time.time()
    while time.time() < start + timeout:
        if ping_ok(node, net) and answers(node, net, timeout=None):
            if time.time() - start > SLOW_BOOT:
                slow_boot(node, time.time() - start, net)
            return
        time.sleep(0.2)
    raise Fail("%s never answered in %ds" % (node, timeout))


# a kvm boots in 15 s in the autotest, a few in 40 to 100 s
SLOW_BOOT = 30


def boot_steps(node, secs, net=None):
    """The steps of a boot that answered after secs: firmware and grub until
    the kernel starts, then what systemd counts, when the guest has it."""
    out = ssh(node, "cat /proc/uptime; systemd-analyze 2>/dev/null",
              net=net, check=False, quiet=True)
    m = re.match(r"\s*(\d+\.\d+)", out)
    if not m:
        return "its steps are not readable"
    steps = "%.1f s before its kernel" % max(0, secs - float(m.group(1)))
    m = re.search(r"Startup finished in (.*?) = ", out)
    return steps + (", then %s" % m.group(1) if m else "")


def slow_boot(node, secs, net=None):
    """What a kvm slow to answer waited for: its steps, and the two longest
    silences of its kernel log."""
    if node not in [k.get("name") for k in ftopo(net).get("kvm", []) or []]:
        return
    log = [(float(m.group(1)), m.group(2)) for m in re.finditer(
        r"(?m)^\[ *(\d+\.\d+)\] (.*)$",
        ssh(node, "dmesg", net=net, check=False, quiet=True))]
    gaps = sorted(((b[0] - a[0], a, b) for a, b in zip(log, log[1:])),
                  reverse=True)
    print("      SLOW BOOT of %s, %.0f s: %s"
          % (node, secs, boot_steps(node, secs, net)))
    for gap, a, b in gaps[:2]:
        print("        %.1f s between [%.1f] %.90s and %.90s"
              % (gap, a[0], a[1], b[1]))


def topo(net=None):
    return must(cli("dump", "topo", net=net, quiet=True), "dump topo")


def ftopo(net=None):
    return json.loads(must(cli("dump", "json", net=net, quiet=True),
                           "dump json"))


# Object arrays of ftopo, each [{"name":..}]. Presence is asked here, never
# grepped in "dump topo" text, where a stale lan endpoint still names the object.
_TOPO_KINDS = ("cnt", "kvm", "c2c", "tap", "nat", "a2b", "sat", "lte", "bt",
               "phy")


def topo_names(net=None):
    t = ftopo(net)
    return {obj.get("name") for kind in _TOPO_KINDS
            for obj in t.get(kind, []) or []}


def in_topo(name, net=None):
    return name in topo_names(net)


def wait_topo(name, present, net=None, timeout=30):
    end = time.time() + timeout
    while time.time() < end:
        if in_topo(name, net) == present:
            return
        time.sleep(0.2)
    raise Fail("%s is %s the topology of %s after %ds"
               % (name, "still in" if present is False else "not in",
                  net or NET, timeout))


def erase(net):
    if "(no objects)" in topo(net):
        return
    cli("del", "all", net=net)
    end = time.time() + 60
    while time.time() < end:
        if "(no objects)" in topo(net):
            return
        time.sleep(0.2)
    raise Fail("del all left objects on %s" % net)


def snf_on(name, eth, net=None):
    """eth=<n> gives eths not sniffable: sniff=on for each s of eth."""
    for i, ch in enumerate(eth):
        if ch == "s":
            must(cli("cnf", name, "eth%d" % i, "sniff=on", net=net),
                 "cnf %s eth%d sniff=on" % (name, i))


def add_cnt(name, eth="s", extra=(), net=None, rootfs=None):
    """eth: one letter an eth, s sniffed, v not."""
    last = ""
    for _ in range(6):
        r = cli("add", "cnt", name, "eth=%d" % len(eth), rootfs or CNT_ROOTFS,
                *extra, net=net)
        if r.returncode == 0:
            snf_on(name, eth, net)
            return
        last = (r.stdout + r.stderr).strip()
        time.sleep(2)
    raise Fail("add cnt %s refused: %s" % (name, last))


def address(node, num, addr, net=None):
    ssh(node, "ip addr add %s dev eth%d" % (addr, num), net=net)
    ssh(node, "ip link set dev eth%d up" % num, net=net)


def ping(node, target, count=3, net=None, check=True):
    out = ssh(node, "ping -c %d -i 0.3 -W 2 %s" % (count, target), net=net,
              check=False)
    ok = "0% packet loss" in out and " 0 received" not in out
    if check and not ok:
        raise Fail("%s does not ping %s:\n%s" % (node, target, out))
    return ok


def ping_back(node, target, count=3, net=None):
    """A cable mended: a ping of count all answered within 10 s. The peer may
    still end the resolution of the address begun while cut, some 3 s of
    probes, its packets queued then told unreachable; ping -w is no help,
    it stops at the first error."""
    end = time.time() + 10
    while not ping(node, target, count, net=net, check=False):
        if time.time() > end:
            ping(node, target, count, net=net)
            return
        time.sleep(0.2)


def ping_stats(node, target, count, net=None):
    """(loss percent, rtt avg ms or None)."""
    out = ssh(node, "ping -c %d -i 0.05 -W 2 %s" % (count, target), net=net,
              check=False)
    loss, avg = None, None
    for line in out.splitlines():
        if "packet loss" in line:
            loss = int(round(float(line.split("%")[0].split()[-1])))
        if "rtt min/avg/max" in line:
            avg = float(line.split("=")[1].split("/")[1])
    if loss is None:
        raise Fail("ping %s -> %s printed no statistics:\n%s"
                   % (node, target, out))
    return loss, avg


class Sniff:
    """One cloonix cli sniff, counting the packets that match its filter. num:
    the number of an eth, or the word of an interface, "" for an item of one
    interface."""

    def __init__(self, node, num, filt, net=None):
        self.net = net or NET
        self.node, self.num, self.filt = node, num, filt
        self.itf = ("eth%d" % num) if isinstance(num, int) else num
        self.live = False
        self.err = ""
        self.packets = []
        self.keep = 200
        self.count = 0
        self.gaps = 0          # packets the switch numbered and the client never got
        self.last_nb = None
        self.evt = threading.Event()
        show("cloonix cli %s sniff %s --bytes %s"
             % (self.net, " ".join([node] + ([self.itf] if self.itf else [])),
                filt))
        cmd = CLOONIX + ["cli", self.net, "sniff", node]
        cmd += ([self.itf] if self.itf else []) + ["--bytes"]
        cmd += filt.split()
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, text=True,
                                     bufsize=1)
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        for line in self.proc.stdout:
            if line.startswith("# waiting"):
                self.live = True
                self.evt.set()
            elif line.startswith("pkt "):
                self.count += 1
                f = line.split()
                try:
                    nb = int(f[1])
                    if self.last_nb is not None and nb > self.last_nb + 1:
                        self.gaps += nb - self.last_nb - 1
                    self.last_nb = nb
                except (ValueError, IndexError):
                    pass
                # the bytes of the first ones only: a flow is counted, not kept
                if len(self.packets) < self.keep:
                    try:
                        self.packets.append(bytes(int(x, 16) for x in f[4:]))
                    except ValueError:
                        pass
        self.evt.set()

    def ready(self, timeout=15):
        self.evt.wait(timeout)
        if not self.live:
            self.err = (self.proc.stderr.read() or "").strip() or "no answer"
        return self.live

    def start(self):
        if not self.ready():
            raise Fail("sniff %s %s '%s' on %s: %s"
                       % (self.node, self.itf, self.filt, self.net, self.err))
        time.sleep(1)
        del self.packets[:]
        self.count = 0
        self.gaps = 0
        self.last_nb = None
        return self

    def stop(self):
        time.sleep(1.5)
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        return self.count

    def refused(self, timeout=8):
        """True when the server said no; a live subscription is not that."""
        self.evt.wait(timeout)
        if self.live:
            self.stop()
            return False
        self.err = (self.proc.stderr.read() or "").strip()
        return "refused" in self.err


def pgrep(pattern):
    r = subprocess.run(["pgrep", "-f", pattern], capture_output=True, text=True)
    return [int(x) for x in r.stdout.split()]


def pids_of(binary, word=None):
    """the pids of that binary for this net: those whose command line holds
    word, " <net>" by default"""
    word = word or " %s" % NET
    return [line.split()[0] for line in subprocess.run(
        ["pgrep", "-af", binary], capture_output=True,
        text=True).stdout.splitlines() if word in line]


def fds_of(binary, word=None):
    """open fds of every process of that binary for this net, summed"""
    total = 0
    for pid in pids_of(binary, word):
        try:
            total += len(os.listdir("/proc/%s/fd" % pid))
        except OSError:
            try:
                total += len(sudo("ls", "/proc/%s/fd" % pid,
                                  quiet=True).stdout.split())
            except Exception:
                pass
    return total


TCP_STATES = {"01": "established", "06": "time wait", "08": "close wait",
              "09": "last ack", "0A": "listen"}


def tcp_rows():
    """(local port, remote end, state, inode) of each tcp socket of the
    host, ipv4 and ipv6"""
    for path in ("/proc/net/tcp", "/proc/net/tcp6"):
        try:
            rows = open(path).read().splitlines()[1:]
        except OSError:
            continue
        for row in rows:
            w = row.split()
            yield int(w[1].rsplit(":", 1)[1], 16), w[2], w[3], w[9]


def fds_kinds(binary, word=None):
    """what the fds of that binary for this net are, by kind, for a
    failure: tcp by local port and state, the other sockets, the rest"""
    tcp = dict((ino, "tcp %d %s" % (port, TCP_STATES.get(st, st)))
               for port, _, st, ino in tcp_rows())
    kinds = {}
    for pid in pids_of(binary, word):
        d = "/proc/%s/fd" % pid
        try:
            links = [os.readlink(os.path.join(d, fd)) for fd in os.listdir(d)]
        except OSError:
            r = subprocess.run(["sudo", "-n", "ls", "-l", d],
                               capture_output=True, text=True)
            links = [line.split(" -> ", 1)[1] for line in
                     r.stdout.splitlines() if " -> " in line]
        for to in links:
            m = re.match(r"socket:\[(\d+)\]", to)
            k = (tcp.get(m.group(1), "socket") if m else
                 to if to.startswith("anon_inode") else
                 "pipe" if to.startswith("pipe") else "file")
            kinds[k] = kinds.get(k, 0) + 1
    return ", ".join("%d %s" % (n, k) for k, n in sorted(kinds.items()))


def web_conns(state="01"):
    """the remote ends of the tcp connections to the web port of the net in
    state: 01 established, a browser tab on the canvas holds some; 08 close
    wait, closed by their client and kept by the server, a leak once
    settled"""
    port = int(cfg_value(NET, "cloonix_web") or 0)
    return set(end for p, end, st, _ in tcp_rows()
               if st == state and p == port)


def web_aside(seen):
    """the descriptors a binary of the web may hold for the connections
    come to its port since seen, from a client other than the test: 2
    each, the socket and its relay. A connection the test closed and the
    server kept is in CLOSE_WAIT, not established: never set aside"""
    return 2 * len(web_conns() - seen)


def cmdline(pid):
    try:
        return open("/proc/%d/cmdline" % pid).read().replace("\0", " ")
    except OSError:
        return ""


def carries(cl, word):
    """The word as an argument of its own or as a path element."""
    return re.search(r"[ /]%s(?=[ /]|$)" % re.escape(word), cl) is not None


def expect_count(sniff, low, high=None, what=""):
    n = sniff.stop()
    if n < low or (high is not None and n > high):
        raise Fail("sniff %s %s '%s' counted %d packets, wanted %s%s"
                   % (sniff.node, sniff.itf, sniff.filt, n,
                      "%d..%d" % (low, high) if high is not None
                      else ">= %d" % low, " (%s)" % what if what else ""))
    return n


# The syslog of the net: a toy keeps its own, TESTITALL_SYSLOG names it;
# the toy's proxymous, on the host, writes there too.
SYSLOG = os.environ.get("TESTITALL_SYSLOG", "/var/log/syslog")


def syslog_path(net):
    """the syslog of net: in a toy, each net has its toy and its syslog"""
    if TOY and net != NET:
        return os.path.join(TOY, net, "rootfs/cloonix/cloonfs/var/log/syslog")
    return SYSLOG


def syslog_mark(path=None):
    path = path or SYSLOG
    try:
        return os.path.getsize(path)
    except OSError as err:
        raise Fail("the syslog %s cannot be read: %s (set "
                   "TESTITALL_SYSLOG)" % (path, err))


# The lines of the recorder of a process, told before its KERR or when the
# tests ask at a failure: context for whoever reads the syslog, never what a
# test looks for.
RECORDER_LINE = re.compile(rb"KERR: [^\n]*? line:\d+ TRACE ")


_repeat = {"held": None, "told": 0.0}


def let_go_of_repeats():
    """The rsyslog of ubuntu holds back a line equal to the last one until
    another comes: that other line, one in a second at most."""
    if _repeat["held"] is None:
        try:
            with open("/etc/rsyslog.conf") as f:
                _repeat["held"] = bool(re.search(
                    r"^\s*\$RepeatedMsgReduction\s+on", f.read(), re.M))
        except OSError:
            _repeat["held"] = False
    now = time.time()
    if _repeat["held"] and now - _repeat["told"] > 1:
        _repeat["told"] = now
        syslog.syslog("cloonix test: the lines held back, please, at %.3f"
                      % now)
        time.sleep(0.05)


def syslog_after(mark, path=None, recorders=False):
    """The syslog from mark on, all of it when it was rotated since, through
    sudo -n when this user cannot read it; the lines of the recorders out
    unless asked for."""
    path = path or SYSLOG
    let_go_of_repeats()
    if os.path.getsize(path) < mark:
        mark = 0
    try:
        with open(path, "rb") as f:
            f.seek(mark)
            raw = f.read()
    except PermissionError:
        r = subprocess.run(["sudo", "-n", "tail", "-c", "+%d" % (mark + 1),
                            path], capture_output=True)
        if r.returncode:
            raise Fail("the syslog %s cannot be read, not even with sudo -n: "
                       "%s" % (path, r.stderr.decode().strip()))
        raw = r.stdout
    if recorders:
        return raw
    return b"\n".join(line for line in raw.split(b"\n")
                      if not RECORDER_LINE.search(line))


def urg_caught(pid):
    """The process catches SIGURG: a recorder, told at a failure."""
    try:
        with open("/proc/%s/status" % pid) as f:
            m = re.search(r"^SigCgt:\s*([0-9a-fA-F]+)", f.read(), re.M)
    except OSError:
        return False
    return bool(m) and bool((int(m.group(1), 16) >> (signal.SIGURG - 1)) & 1)


def recorders_ask():
    """Every cloonix process that catches SIGURG, a recorder, is sent one:
    it tells the trace lines it has not told yet into the syslog of its net.
    A process of another user through sudo -n. The number asked."""
    mine, others = [], []
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open("/proc/%s/cmdline" % d, "rb") as f:
                cl = f.read()
        except OSError:
            continue
        if b"cloonix" not in cl or not urg_caught(d):
            continue
        try:
            os.kill(int(d), signal.SIGURG)
            mine.append(d)
        except PermissionError:
            others.append(d)
        except ProcessLookupError:
            pass
    if others and sudo_ok():
        subprocess.run(["sudo", "-n", sudo_path("kill"), "-s", "URG"] + others,
                       capture_output=True)
        mine += others
    if mine:
        time.sleep(2)
    return len(mine)


def sudo_ok():
    """Passwordless sudo here; a host without sudo has none, not an error."""
    return bool(shutil.which("sudo")) and subprocess.run(
        ["sudo", "-n", "true"], capture_output=True).returncode == 0


def sudo_path(cmd):
    """The command by its full path: sudo then needs nothing of its own
    secure_path, which has no sbin on some distros (tumbleweed)."""
    return cmd if "/" in cmd else (shutil.which(cmd) or cmd)


def netns_list():
    """The names of the network namespaces of the host, those ip netns
    lists, read where they are: the ip of busybox has no netns."""
    try:
        return sorted(os.listdir("/run/netns"))
    except OSError:
        return []


def sudo(*args, quiet=False):
    if not quiet:
        show("sudo " + " ".join(args))
    return subprocess.run(["sudo", "-n", sudo_path(args[0])] + list(args[1:]),
                          capture_output=True, text=True)


# With no spare named, a phy test makes a veth pair through sudo: <if>
# stays on the host for the phy, its peer <if>p goes to the netns <if>ns
# with the address the test pings through the phy.
VETH_IF = {"TESTITALL_PHY": ("tisubphy0", "10.46.0.2"),
           "TESTITALL_PHY_ABSORB": ("tisubphy1", "10.46.0.3")}
VETH_MADE = {}


def phy_name(env):
    """The interface a phy test uses: the spare env names, or its veth."""
    return os.environ.get(env, "") or VETH_IF[env][0]


def phy_far(name):
    """The address at the far end of a veth made here, None for a spare."""
    return VETH_MADE.get(name)


def spare_if(env, what):
    """The interface env names, a spare of the host, not eth0; with none
    named, a veth made for the test, gone with spare_done() or at the exit;
    "" with the reason said."""
    name = os.environ.get(env, "")
    if TOY:
        print("      (a toy reaches no interface of the host: %s skipped)"
              % what)
        return ""
    if not name:
        return veth_port(VETH_IF[env], what)
    if (name == "eth0") or subprocess.run(
            ["ip", "link", "show", name], capture_output=True).returncode:
        print("      (%s=%s is no spare interface of the host, %s skipped)"
              % (env, name, what))
        return ""
    return name


def veth_port(spec, what):
    """The veth name of spec, its peer in a netns of its own at spec's
    address."""
    name, far = spec
    ns, peer = name + "ns", name + "p"
    if not sudo_ok():
        print("      (no spare interface named, no passwordless sudo for a "
              "veth: %s skipped)" % what)
        return ""
    # left by a run cut short
    sudo("ip", "netns", "del", ns)
    sudo("ip", "link", "del", name)
    steps = (("netns", "add", ns),
             ("link", "add", name, "type", "veth", "peer", "name", peer,
              "netns", ns),
             ("-n", ns, "addr", "add", far + "/24", "dev", peer),
             ("-n", ns, "link", "set", peer, "up"),
             ("link", "set", name, "up"))
    for step in steps:
        r = sudo("ip", *step)
        if r.returncode:
            print("      (the veth %s not made, ip %s: %s; %s skipped)"
                  % (name, " ".join(step), r.stderr.strip(), what))
            sudo("ip", "netns", "del", ns)
            return ""
    VETH_MADE[name] = far
    print("      (%s: %s, a veth made for it, %s at its far end)"
          % (what, name, far))
    return name


def spare_done(name):
    """The veth of spare_if gone, absorbed or not: its netns takes its peer
    and the pair with it."""
    if VETH_MADE.pop(name, None):
        sudo("ip", "netns", "del", name + "ns")


atexit.register(lambda: [spare_done(n) for n in list(VETH_MADE)])


def host_v6():
    """An ipv6 default route on the host: the nats have ipv6 and send RAs."""
    r = subprocess.run(["ip", "-6", "route", "show", "default"],
                       capture_output=True, text=True)
    return bool(r.stdout.strip())


def host_port_free():
    """A port free in tcp and in udp on every address of the host, as a
    publish= takes both: under the range of ephemeral ports, where no
    socket of a flow (a nat, an iperf) takes it after this check."""
    try:
        with open("/proc/sys/net/ipv4/ip_local_port_range") as f:
            low = int(f.read().split()[0])
    except (OSError, ValueError, IndexError):
        low = 32768
    rnd = random.Random()
    for _ in range(200):
        port = rnd.randint(10000, low - 1)
        free = True
        for kind in (socket.SOCK_STREAM, socket.SOCK_DGRAM):
            s = socket.socket(socket.AF_INET, kind)
            try:
                s.bind(("", port))
            except OSError:
                free = False
            finally:
                s.close()
        if free:
            return port
    raise Fail("no port free in tcp and udp under %d" % low)


def host_connect(port, timeout=3, addr="127.0.0.1"):
    try:
        s = socket.create_connection((addr, port), timeout=timeout)
        s.close()
        return True
    except OSError:
        return False


def host_global_v4():
    """An ipv4 address of the host other than its loopback, or None."""
    out = subprocess.run(["ip", "-4", "-o", "addr", "show", "scope",
                          "global"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        words = line.split()
        if "inet" in words:
            return words[words.index("inet") + 1].split("/")[0]
    return None


def shared_file(name):
    """(host path, the same file as the server names it) for a file the
    test and the server both touch: a save target, a vmount source. On a
    bundle the two are one path in /tmp; a toy sees nothing of the host but
    its bulk, as /root/bulk_host, so the file goes there."""
    if TOY:
        return os.path.join(BULK, name), "/root/bulk_host/" + name
    return "/tmp/" + name, "/tmp/" + name


def net_restart(net):
    """The net started again after a cloonix stop: cloonix start for a
    bundle, the toy's own cmd for a toy, which clears what the stop left.
    Returns the CompletedProcess of the start."""
    if TOY:
        cmd = os.path.join(TOY, net, net + "cmd")
        show("%s start" % cmd)
        return subprocess.run([cmd, "start"], capture_output=True, text=True)
    show("cloonix start %s" % net)
    return subprocess.run(CLOONIX + ["start", net], capture_output=True,
                          text=True)


def cfg_value(net, key):
    for path in (os.environ.get("TESTITALL_CFG", ""),
                 "/usr/libexec/cloonix/cloonfs/etc/cloonix.cfg",
                 "/cloonix/cloonfs/etc/cloonix.cfg"):
        if not path or not os.path.exists(path):
            continue
        inside = False
        for line in open(path):
            w = line.split()
            if w[:1] == ["CLOONIX_NET:"]:
                inside = w[1:2] == [net]
            elif inside and w[:1] == [key]:
                return w[1]
    return None


def in_bulk(name, images):
    """True when dump images lists the image under any form add takes:
    the directory, the delivered tar.gz, or the tree extracted from it;
    self_rootfs, the root of a toy, is always there."""
    if name == "self_rootfs":
        return True
    words = images.split() if isinstance(images, str) else images
    if name.endswith(".qcow2"):
        return name in words
    return (name in words or name + ".tar.gz" in words
            or name + "_targz" in words)


# ---------------------------------------------------------------- the checks

def t_net():
    for net in (NET, PEER):
        must(cli("dump", "commands", net=net), "dump commands on %s" % net)
    show("cloonix list")
    r = subprocess.run(CLOONIX + ["list"], capture_output=True, text=True)
    must(r, "cloonix list")
    for net in (NET, PEER):
        erase(net)
    images = must(cli("dump", "images"), "dump images")
    for name in {CNT_ROOTFS, KVM_ROOTFS, PERF_ROOTFS} - {""}:
        if not in_bulk(name, images):
            raise Fail("%s is not in bulk (dump images); build it first: "
                       "vm_create/cnt_kvm for trixie, "
                       "vm_create/cnt_kvm_demo/cnt_perf_trixie.sh for "
                       "perf_trixie" % name)


def parent_of(pid):
    try:
        with open("/proc/%s/stat" % pid) as f:
            return f.read().rsplit(")", 1)[1].split()[1]
    except (OSError, IndexError):
        return ""


def urg_send(pid):
    """A SIGURG to pid, through sudo -n when it is another user's."""
    try:
        os.kill(int(pid), signal.SIGURG)
    except PermissionError:
        subprocess.run(["sudo", "-n", sudo_path("kill"), "-s", "URG",
                        str(pid)], capture_output=True)
    except ProcessLookupError:
        pass


def t_recorders():
    """The main server of each net catches SIGURG after its daemon(), as
    every daemon of cloonix: at a failure its recorder tells what led
    there. Its clones have its command line, the main server is the one
    whose parent is none of them. Then one sent: its recorder notes the ask
    and tells it, a TRACE line in the syslog of the net within 10 s."""
    for net in (NET, PEER):
        pids = []
        for p in pids_of("cloonix-main-server", " %s" % net):
            cl = cmdline(int(p)).split()
            if cl and cl[0].endswith("cloonix-main-server") and cl[-1] == net:
                pids.append(p)
        main = [p for p in pids if parent_of(p) not in pids]
        if len(main) != 1:
            raise Fail("the main server of %s: %d found among the pids %s"
                       % (net, len(main), " ".join(pids) or "none"))
        if not urg_caught(main[0]):
            raise Fail("the main server of %s, pid %s, does not catch "
                       "SIGURG: its recorder is not told at a failure"
                       % (net, main[0]))
        path = syslog_path(net)
        mark = syslog_mark(path)
        urg_send(main[0])
        told = re.compile(rb"cloonix-main-server\[\d+\]: KERR: %s \S+ "
                          rb"line:\d+ TRACE asked by a SIGURG"
                          % re.escape(net.encode()))
        end = time.time() + 10
        while not told.search(syslog_after(mark, path, recorders=True)):
            if time.time() > end:
                raise Fail("the main server of %s, pid %s, sent a SIGURG: "
                           "no TRACE line of its recorder in %s within "
                           "10 s" % (net, main[0], path))
            time.sleep(0.2)


def why_says(name, words, timeout=15):
    """cli why <name> until its answer holds every one of words"""
    end = time.time() + timeout
    while True:
        said = must(cli("why", name), "why %s" % name)
        miss = [w for w in words if w not in said]
        if not miss:
            return said
        if time.time() > end:
            raise Fail("why %s lacks %s:\n%s" % (name, miss, said))
        time.sleep(0.2)


def t_kvm_boot():
    need_kvm()
    for name in ("tikvm1", "tikvm2"):
        must(cli("add", "kvm", name, "ram=1024", "cpu=2", "eth=2",
                 KVM_ROOTFS), "add kvm %s" % name)
        snf_on(name, "sv")


def t_cnt_lan():
    add_cnt("ticnt1", "sv")
    add_cnt("ticnt2", "s")
    must(cli("plug", "ticnt1", "eth0", "tilan1", ack=5), "plug")
    must(cli("plug", "ticnt2", "eth0", "tilan1", ack=5), "plug")
    wait_answer("ticnt1")
    wait_answer("ticnt2")
    why_says("ticnt1", ("cnt ticnt1: box pid", "answers its pings"))
    address("ticnt1", 0, "10.1.1.1/24")
    address("ticnt2", 0, "10.1.1.2/24")
    s_arp = Sniff("ticnt1", 0, "arp").start()
    s_icmp = Sniff("ticnt1", 0, "icmp").start()
    s_none = Sniff("ticnt1", 0, "udp port 9999").start()
    ping("ticnt1", "10.1.1.2", 4)
    expect_count(s_arp, 2, what="request and reply")
    expect_count(s_icmp, 8, what="4 requests and 4 replies")
    expect_count(s_none, 0, 0, what="a filter matching nothing")
    lines = topo()
    if "tilan1" not in lines or "ticnt1 eth0 (eth-s)" not in lines:
        raise Fail("dump topo does not show tilan1 with ticnt1 eth0:\n%s" % lines)
    bad = mem_socks(NET, "ticnt1")
    if bad:
        raise Fail("the sockets of %s are not all in memory:\n%s"
                   % (NET, "\n".join(bad)))


def t_eth_kinds():
    line = "cnf ticnt1 eth1 sniff=on"
    s = Sniff("ticnt1", 1, "")
    if not s.ready():
        raise Fail("a sniff on a not sniffed eth did not arm it: %s" % s.err)
    s.stop()
    if line not in must(cli("dump", "commands"), "dump commands"):
        raise Fail("dump commands lacks \"%s\" after the sniff" % line)
    must(cli("cnf", "ticnt1", "eth1", "sniff=off"), "cnf ticnt1 eth1 sniff=off")
    if line in must(cli("dump", "commands"), "dump commands"):
        raise Fail("dump commands still has \"%s\" after sniff=off" % line)
    must(cli("cnf", "ticnt1", "eth1", "sniff=on"), line)
    s = Sniff("ticnt1", 1, "")
    if not s.ready():
        raise Fail("sniff after %s: %s" % (line, s.err))
    s.stop()


def t_del_lan():
    must(cli("unplug", "ticnt2", "eth0", "tilan1"), "unplug")
    time.sleep(1)
    if ping("ticnt1", "10.1.1.2", 2, check=False):
        raise Fail("ticnt2 unplugged from tilan1 still answers the ping")
    if "ticnt2 eth0" in topo():
        raise Fail("dump topo still lists ticnt2 eth0 on a lan")
    must(cli("plug", "ticnt2", "eth0", "tilan1"), "plug")
    time.sleep(1)
    ping("ticnt1", "10.1.1.2", 3)
    # onto the lan it is on: done already
    r = cli("plug", "ticnt2", "eth0", "tilan1")
    if r.returncode or "already" not in r.stderr:
        raise Fail("a plug onto the lan it is on: rc %d %s"
                   % (r.returncode, (r.stderr + r.stdout).strip()))
    # onto another lan: moved, the ping gone
    must(cli("plug", "ticnt2", "eth0", "tilanM"), "plug elsewhere")
    time.sleep(1)
    if ping("ticnt1", "10.1.1.2", 2, check=False):
        raise Fail("ticnt2 moved to tilanM still answers on tilan1")
    must(cli("plug", "ticnt2", "eth0", "tilan1"), "plug back")
    time.sleep(1)
    ping("ticnt1", "10.1.1.2", 3)
    # the lan found by the unplug
    must(cli("unplug", "ticnt1", "eth0"), "unplug")
    must(cli("unplug", "ticnt2", "eth0", "tilan1"), "unplug")
    time.sleep(1)
    if "tilan1" in topo():
        raise Fail("tilan1 is still there with no cable")


def no_carrier(node, num, net=None):
    """True when the guest's kernel says eth<num> has no carrier."""
    out = ssh(node, "ip -o link show dev eth%d" % num, net=net, quiet=True)
    return "NO-CARRIER" in out


def wait_carrier(node, num, lost, what, net=None):
    """Up to 10 s for the carrier of eth<num> to be lost, or back."""
    end = time.time() + 10
    while no_carrier(node, num, net=net) != lost:
        if time.time() > end:
            raise Fail("%s: %s eth%d %s its carrier" % (what, node, num,
                       "keeps" if lost else "has not got back"))
        time.sleep(0.2)


def link_down_of(node, num):
    """The link_down of eth<num> in dump json."""
    t = ftopo()
    for kind in ("cnt", "kvm"):
        for o in t.get(kind, []) or []:
            if o.get("name") == node:
                return o["eth_table"][num].get("link_down")
    raise Fail("dump json has no %s" % node)


def link_cycle(node, num, peer, peer_ip, ping_net=None):
    """Cut eth<num> of node: no carrier, no ping from peer, link_down in
    dump json and its line in dump commands; asked twice, done already;
    mended: the carrier and the ping are back, the line gone."""
    line = "cnf %s eth%d link=down" % (node, num)
    must(cli("cnf", node, "eth%d" % num, "link=down"), line)
    wait_carrier(node, num, True, "link=down")
    if ping(peer, peer_ip, 2, net=ping_net, check=False):
        raise Fail("%s: a ping crosses the cut cable" % line)
    if link_down_of(node, num) != 1:
        raise Fail("%s: dump json says link_down %r"
                   % (line, link_down_of(node, num)))
    if line not in must(cli("dump", "commands"), "dump commands"):
        raise Fail("dump commands lacks \"%s\"" % line)
    r = cli("cnf", node, "eth%d" % num, "link=down")
    if r.returncode or "already" not in r.stderr:
        raise Fail("%s twice: an ok saying already wanted, rc %d %r"
                   % (line, r.returncode, (r.stderr + r.stdout).strip()))
    must(cli("cnf", node, "eth%d" % num, "link=up"),
         "cnf %s eth%d link=up" % (node, num))
    wait_carrier(node, num, False, "link=up")
    if link_down_of(node, num) != 0:
        raise Fail("link=up: dump json says link_down %r"
                   % link_down_of(node, num))
    ping_back(peer, peer_ip, 3, net=ping_net)
    if line in must(cli("dump", "commands"), "dump commands"):
        raise Fail("dump commands still has \"%s\" after link=up" % line)


def reach_cell(out, src, dst):
    """The cell of dump reach for a ping from src to every address of dst."""
    lines = [l for l in out.splitlines() if l.strip()]
    head = lines[1].split()
    for l in lines[2:]:
        w = l.split()
        if w and w[0] == src and dst in head:
            return w[1 + head.index(dst)]
    raise Fail("dump reach has no cell %s -> %s:\n%s" % (src, dst, out))


def reach_both(want, what):
    out = must(cli("dump", "reach"), "dump reach")
    for s, d in (("ticnt1", "ticnt2"), ("ticnt2", "ticnt1")):
        got = reach_cell(out, s, d)
        if got != want:
            raise Fail("dump reach %s: %s -> %s says %r, %r wanted:\n%s"
                       % (what, s, d, got, want, out))


def t_link():
    must(cli("plug", "ticnt1", "eth0", "tilan1", ack=5), "plug")
    must(cli("plug", "ticnt2", "eth0", "tilan1", ack=5), "plug")
    time.sleep(1)
    ping("ticnt2", "10.1.1.1", 3)
    link_cycle("ticnt1", 0, "ticnt2", "10.1.1.1")
    # a plug and a sniff set an interface up in its lan: a cut one stays cut
    must(cli("cnf", "ticnt1", "eth0", "link=down"), "link=down")
    wait_carrier("ticnt1", 0, True, "link=down")
    must(cli("cnf", "ticnt1", "eth0", "sniff=off"), "sniff=off")
    must(cli("cnf", "ticnt1", "eth0", "sniff=on"), "sniff=on")
    must(cli("unplug", "ticnt1", "eth0"), "unplug")
    must(cli("plug", "ticnt1", "eth0", "tilan1", ack=5), "plug")
    time.sleep(1)
    if not no_carrier("ticnt1", 0):
        raise Fail("a sniff=on, an unplug and a plug mended the cut cable")
    if ping("ticnt2", "10.1.1.1", 2, check=False):
        raise Fail("replugged, the cut cable lets a ping through")
    must(cli("cnf", "ticnt1", "eth0", "link=up"), "link=up")
    wait_carrier("ticnt1", 0, False, "link=up")
    ping_back("ticnt2", "10.1.1.1", 3)
    # dump reach: the table says it both ways, ipv4 and ipv6, cable whole
    # and cut; fd09::1, of a prefix ticnt2 has not, answers ticnt1 only
    ssh("ticnt1", "ip -6 addr add fd01::1/64 dev eth0 nodad")
    ssh("ticnt1", "ip -6 addr add fd09::1/64 dev eth0 nodad")
    ssh("ticnt2", "ip -6 addr add fd01::2/64 dev eth0 nodad")
    out = must(cli("dump", "reach"), "dump reach")
    there = reach_cell(out, "ticnt1", "ticnt2")
    back = re.match(r"(\d+)/(\d+)$", reach_cell(out, "ticnt2", "ticnt1"))
    if there != "ok" or not back or \
            int(back.group(2)) - int(back.group(1)) != 1:
        raise Fail("dump reach, fd09::1 on ticnt1: ok one way and one "
                   "address unanswered the other wanted:\n%s" % out)
    if "ticnt2 -> ticnt1 fd09::1 (eth0)" not in out:
        raise Fail("dump reach does not name fd09::1 unanswered:\n%s" % out)
    ssh("ticnt1", "ip -6 addr del fd09::1/64 dev eth0")
    reach_both("ok", "with the cable whole")
    must(cli("cnf", "ticnt1", "eth0", "link=down"), "link=down")
    wait_carrier("ticnt1", 0, True, "link=down")
    reach_both("--", "with the cable cut")
    must(cli("cnf", "ticnt1", "eth0", "link=up"), "link=up")
    wait_carrier("ticnt1", 0, False, "link=up")
    ssh("ticnt1", "ip -6 addr del fd01::1/64 dev eth0")
    ssh("ticnt2", "ip -6 addr del fd01::2/64 dev eth0")
    # refused: an eth it has not, a lan
    for args, said in ((("ticnt1", "eth9", "link=down"), "no eth9"),
                       (("tilan1", "eth0", "link=down"), "cnt or kvm")):
        r = cli("cnf", *args)
        if r.returncode == 0 or said not in r.stdout + r.stderr:
            raise Fail("cnf %s: refused with \"%s\" wanted, got rc %d %s"
                       % (" ".join(args), said, r.returncode,
                          (r.stdout + r.stderr).strip()[-200:]))
    must(cli("unplug", "ticnt1", "eth0"), "unplug")
    must(cli("unplug", "ticnt2", "eth0"), "unplug")


def t_link_kvm():
    need_kvm()
    link_cycle("tikvm1", 0, "tikvm2", "10.4.4.1")


def t_del_item():
    must(cli("del", "ticnt2"), "del")
    wait_topo("ticnt2", False)
    if answers("ticnt2", timeout=2):
        raise Fail("ticnt2 deleted and still answering ssh")


def t_long_name():
    # name_room of cfg_store.c: <net>_<name>, the id of a container, and
    # <name>_<eth>, the files of a sniff, in 62; its zeros make one kind
    room = min(61 - len(NET), 59)
    name = "tilong" + "0" * (room - 6)
    r = cli("add", "cnt", name + "0", "eth=1", CNT_ROOTFS)
    if r.returncode == 0 or "at most in this net" not in r.stdout + r.stderr:
        raise Fail("a cnt name of %d chars, %d at most in %s, not refused: "
                   "rc %d %s" % (room + 1, room, NET, r.returncode,
                                 (r.stdout + r.stderr).strip()))
    add_cnt(name, "s")
    wait_answer(name)
    s = Sniff(name, 0, "")
    if not s.ready():
        raise Fail("a sniff on the eth0 of a cnt named with %d chars: %s"
                   % (room, s.err))
    s.stop()
    must(cli("del", name), "del")
    wait_topo(name, False)
    # the dir of its agent socket goes with its teardown
    mem = os.path.join(proxy_dir(NET), "sock", "cnt_" + name)
    end = time.time() + 10
    while os.path.exists(mem) and time.time() < end:
        time.sleep(0.2)
    if os.path.exists(mem):
        raise Fail("%s stays 10 s after the del of %s" % (mem, name))


def t_scp():
    tmp = tempfile.mkdtemp(prefix="testitall_")
    try:
        src = os.path.join(tmp, "put.txt")
        open(src, "w").write("testitall %d\n" % os.getpid())
        must(cli("scp", src, "ticnt1:/tmp/"), "scp up")
        back = os.path.join(tmp, "back.txt")
        must(cli("scp", "ticnt1:/tmp/put.txt", back), "scp down")
        if open(src).read() != open(back).read():
            raise Fail("the file did not survive the scp round trip")
        d = os.path.join(tmp, "tidir")
        os.mkdir(d)
        open(os.path.join(d, "a"), "w").write("a\n")
        open(os.path.join(d, "b"), "w").write("bb\n")
        must(cli("scp", "-r", d, "ticnt1:/tmp/"), "scp -r up")
        out = ssh("ticnt1", "cat /tmp/tidir/a /tmp/tidir/b")
        if out != "a\nbb\n":
            raise Fail("scp -r: the directory arrived as %r" % out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def t_vmount():
    # The source is a path the server sees. A toy sees nothing of the host
    # but its bulk, as /root/bulk_host, so the directory is made there.
    host = tempfile.mkdtemp(prefix="testitall_mnt_", dir=BULK if TOY else None)
    seen = shared_file(os.path.basename(host))[1]
    try:
        open(os.path.join(host, "marker"), "w").write("from the host\n")
        add_cnt("ticnt3", "s", ("startup_env=TI_VAR=hello",
                                "vmount=%s:/shared" % seen))
        wait_answer("ticnt3")
        if ssh("ticnt3", "cat /shared/marker") != "from the host\n":
            raise Fail("vmount=: /shared/marker is not the host file")
        ssh("ticnt3", "echo back > /shared/written")
        if open(os.path.join(host, "written")).read() != "back\n":
            raise Fail("vmount=: a file written in the guest is not on the host")
        env = ssh("ticnt3", "tr '\\0' '\\n' < /proc/1/environ")
        if "TI_VAR=hello" not in env.split():
            raise Fail("startup_env=: TI_VAR is not in the environment of pid 1")
    finally:
        shutil.rmtree(host, ignore_errors=True)


def t_cnf_cnt():
    if TOY:
        # a container of the toy has no cgroup of its own: the cap is
        # refused, and that refusal is what is checked
        r = cli("cnf", "ticnt3", "cpu=25", "ram=100")
        if r.returncode == 0 or "no cgroup" not in r.stdout + r.stderr:
            raise Fail("toy: cnf cpu= ram= should be refused, a container "
                       "of a toy has no cgroup, got rc %d: %s"
                       % (r.returncode, (r.stdout + r.stderr).strip()[-200:]))
        print("      (toy: the cap is refused, no cgroup in a toy, as it "
              "must)")
        must(cli("del", "ticnt3"), "del")
        wait_topo("ticnt3", False)
        return
    must(cli("cnf", "ticnt3", "cpu=25", "ram=100"), "cnf cap")
    got = ssh("ticnt3", "echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) "
                        "memory.max=$(cat /sys/fs/cgroup/memory.max)")
    if "cpu.max=25000 100000" not in got or "memory.max=104857600" not in got:
        raise Fail("the cap is not in the cgroup: %s" % got.strip())
    # a cap not named keeps its value
    must(cli("cnf", "ticnt3", "cpu=0"), "cnf lift cpu")
    got = ssh("ticnt3", "echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) "
                        "memory.max=$(cat /sys/fs/cgroup/memory.max)")
    if "cpu.max=max 100000" not in got or "memory.max=104857600" not in got:
        raise Fail("cpu=0 alone: cpu lifted and ram kept wanted: %s"
                   % got.strip())
    must(cli("cnf", "ticnt3", "ram=0"), "cnf lift ram")
    got = ssh("ticnt3", "echo cpu.max=$(cat /sys/fs/cgroup/cpu.max) "
                        "memory.max=$(cat /sys/fs/cgroup/memory.max)")
    if "cpu.max=max 100000" not in got or "memory.max=max" not in got:
        raise Fail("the cap was not lifted: %s" % got.strip())
    must(cli("del", "ticnt3"), "del")
    wait_topo("ticnt3", False)


def t_stp():
    must(cli("plug", "ticnt1", "eth0", "tilan1"), "plug")
    # rstp= is the key of before
    for word in ("stp=on", "stp=off", "rstp=on", "stp=off"):
        must(cli("cnf", "tilan1", word), "cnf tilan1 " + word)
        got = lans_made().get("tilan1")
        if got != word.endswith("on"):
            raise Fail("%s answered ok, the lan says %s" % (word, got))


def t_dump():
    for what in ("config", "topo", "drawing", "commands", "pid", "images",
                 "namespaces"):
        t0 = time.time()
        must(cli("dump", what), "dump %s" % what)
        # a topology subscription is answered at once, not after a timer
        if what == "topo" and time.time() - t0 > 0.6:
            raise Fail("dump topo took %.2f s, 0.6 at most"
                       % (time.time() - t0))
    t = ftopo()
    if t.get("network") != NET:
        raise Fail("dump json: network is %r" % t.get("network"))
    lst = must(cli("dump", "commands"), "dump commands")
    if "add cnt ticnt1" not in lst:
        raise Fail("dump commands does not hold 'add cnt ticnt1':\n%s" % lst)
    if not lan_ports("tilan1"):
        raise Fail("tilan1 has no port")
    t0 = time.time()
    pid = must(cli("dump", "pid"), "dump pid")
    if "ticnt1" not in pid:
        raise Fail("dump pid does not name ticnt1")
    head = pid.splitlines()[0].split() if pid.strip() else []
    if head[:5] != ["name", "pid", "cpu%", "avg%", "rss"] or \
       time.time() - t0 < 0.5:
        raise Fail("dump pid: the cpu of the half second after it and the "
                   "average wanted, answered 0.5 s later at least:\n%s"
                   % pid)
    t_dump_images_fresh()


def t_dump_images_fresh():
    """dump images is answered by a read of bulk begun after it: three at
    once all see a file put there just before, none sees it once gone."""
    name = "testitall_dump_%d.qcow2" % os.getpid()
    path = os.path.join(BULK, name)
    outs = [None] * 3
    open(path, "w").close()
    try:
        def one(i):
            outs[i] = cli("dump", "images", quiet=True)
        th = [threading.Thread(target=one, args=(i,)) for i in range(3)]
        show("cloonix cli %s dump images, three at once, %s in bulk"
             % (NET, name))
        for t in th:
            t.start()
        for t in th:
            t.join()
        for r in outs:
            if name not in must(r, "dump images"):
                raise Fail("dump images does not list %s, put in bulk "
                           "before it:\n%s" % (name, r.stdout))
    finally:
        os.unlink(path)
    if name in must(cli("dump", "images"), "dump images"):
        raise Fail("dump images lists %s, removed from bulk before it" % name)


def t_position():
    must(cli("cnf", "ticnt1", "x=-100", "y=50", ack=2), "cnf x= y=")
    must(cli("cnf", "ticnt1", "eth0", "angle=90", ack=2), "cnf angle=")


# Run as root: an RS out of the tap each second for 5 s; exit 0 with the
# source of the first RA that comes back on it, 1 with none, 2 on an error.
RS_PROBE = r"""
import socket, struct, sys, time
tap = sys.argv[1]
try:
    idx = socket.if_nametoindex(tap)
    s = socket.socket(socket.AF_INET6, socket.SOCK_RAW, socket.IPPROTO_ICMPV6)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, tap.encode())
    s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_HOPS, 255)
    s.settimeout(1)
    for _ in range(5):
        s.sendto(struct.pack("!BBHI", 133, 0, 0, 0), ("ff02::2", 0, 0, idx))
        end = time.time() + 1
        while time.time() < end:
            try:
                data, src = s.recvfrom(4096)
            except socket.timeout:
                break
            if data[:1] == b"\x86":
                print(src[0])
                sys.exit(0)
except OSError as err:
    print(err, file=sys.stderr)
    sys.exit(2)
sys.exit(1)
"""


def cat_one(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return ""


def tap_meets_no_nat(tap):
    """A tap and a nat are isolated ports of the bridge of their lan: no
    frame between them, so the host never takes the RA of the nat."""
    must(cli("add", "nat", "titapnat"), "add nat")
    wait_topo("titapnat", True)
    must(cli("plug", "titapnat", "titapra"), "plug nat")
    must(cli("plug", tap, "titapra"), "plug tap")
    ports = lan_ports("titapra")
    if not ports or len(ports) != 2 or not all(iso for _, iso in ports):
        raise Fail("ports of titapra: %s, the tap and the nat wanted, both "
                   "isolated" % ports)
    if TOY:
        print("      (toy: no RS sent out of the tap from the host)")
    elif not sudo_ok():
        print("      (no passwordless sudo: no RS sent out of the tap)")
    elif not host_v6():
        print("      (the host has no ipv6 default route: the nat sends no RA, "
              "no RS sent)")
    elif cat_one("/proc/sys/net/ipv6/conf/%s/disable_ipv6" % tap) != "0":
        print("      (ipv6 is off on %s: no RS sent out of it)" % tap)
    else:
        show("sudo python3 -c RS_PROBE %s" % tap)
        r = subprocess.run(["sudo", "-n", sys.executable, "-I", "-c", RS_PROBE,
                            tap], capture_output=True, text=True)
        if r.returncode == 0:
            raise Fail("an RS sent out of %s was answered by the RA of %s, "
                       "the nat on its lan" % (tap, r.stdout.strip()))
        if r.returncode != 1:
            raise Fail("the RS probe failed: %s" % r.stderr.strip())
        got = []
        for cmd in (["ip", "-6", "-o", "addr", "show", "dev", tap,
                     "scope", "global"],
                    ["ip", "-6", "route", "show", "dev", tap]):
            show(" ".join(cmd))
            out = subprocess.run(cmd, capture_output=True, text=True).stdout
            got += [l.strip() for l in out.splitlines()
                    if l.strip() and not l.startswith("fe80::/64 ")]
        if got:
            raise Fail("the host took through %s:\n  %s"
                       % (tap, "\n  ".join(got)))
    must(cli("del", "titapnat"), "del nat")
    wait_topo("titapnat", False)


def t_tap():
    must(cli("add", "tap", "titap1"), "add tap")
    wait_topo("titap1", True)
    must(cli("plug", "titap1", "tilan1"), "plug tap")
    if TOY:
        print("      (toy: the tap is in the toy's network namespace, "
              "not addressed from the host)")
        tap_meets_no_nat("titap1")
        must(cli("del", "titap1"), "del tap")
        wait_topo("titap1", False)
        return
    show("ip link show titap1")
    r = subprocess.run(["ip", "link", "show", "titap1"], capture_output=True,
                       text=True)
    if r.returncode:
        raise Fail("titap1 is not an interface of the host")
    if sudo_ok():
        must(sudo("ip", "addr", "add", TAP_NET + ".1/24", "dev", "titap1"),
             "address on the tap")
        must(sudo("ip", "link", "set", "titap1", "up"), "tap up")
        ssh("ticnt1", "ip addr flush dev eth0")
        address("ticnt1", 0, TAP_NET + ".2/24")
        s = Sniff("ticnt1", 0, "icmp and host " + TAP_NET + ".1").start()
        ping("ticnt1", TAP_NET + ".1", 3)
        expect_count(s, 6, what="3 requests and 3 replies through the tap")
    else:
        print("      (no passwordless sudo: the tap is not addressed)")
    tap_meets_no_nat("titap1")
    must(cli("del", "titap1"), "del tap")
    wait_topo("titap1", False)
    r = subprocess.run(["ip", "link", "show", "titap1"], capture_output=True)
    if r.returncode == 0:
        raise Fail("titap1 is still an interface of the host after del")
    phy = spare_if("TESTITALL_PHY", "the phy macvlan")
    if phy:
        try:
            must(cli("add", "phy", phy, "--macvlan"), "add phy macvlan")
            wait_topo(phy + "_1", True)
            must(cli("del", phy + "_1"), "del phy")
            wait_topo(phy + "_1", False)
        finally:
            spare_done(phy)


def dump_ip(nat, guest, want):
    """dump ip: the address the nat learned of a guest, a kvm or a cnt"""
    end = time.time() + 15
    while True:
        r = cli("dump", "ip", nat, guest)
        out = (r.stdout + r.stderr).strip()
        if r.returncode == 0 and want in out:
            return
        if time.time() > end:
            raise Fail("dump ip %s %s: %s wanted, exit %d: %s"
                       % (nat, guest, want, r.returncode, out))
        time.sleep(0.2)


class QuietHttp(http.server.SimpleHTTPRequestHandler):
    """an http server of the test: /tmp listed, nothing logged"""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory="/tmp", **kwargs)

    def log_message(self, *args):
        pass


def t_nat_cnt():
    # served from this process, listening before any request: a server of
    # its own could still be starting when the guest asks
    port = host_port_free()
    srv = http.server.HTTPServer(("127.0.0.1", port), QuietHttp)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    show("python3 -m http.server %d --bind 127.0.0.1" % port)
    s = None
    try:
        must(cli("add", "nat", "tinat1"), "add nat")
        wait_topo("tinat1", True)
        must(cli("plug", "tinat1", "tinatlan"), "plug nat")
        must(cli("unplug", "ticnt1", "eth0", "tilan1"), "unplug")
        must(cli("plug", "ticnt1", "eth0", "tinatlan"), "plug")
        ssh("ticnt1", "ip addr flush dev eth0")
        address("ticnt1", 0, "10.117.0.10/24")
        ssh("ticnt1", "ip route replace default via 10.117.0.1")
        s = Sniff("ticnt1", 0, "tcp port %d" % port).start()
        # its stderr too: refused, or no answer
        got = ssh("ticnt1", "{ exec 3<>/dev/tcp/10.117.0.1/%d; "
                            "printf 'GET / HTTP/1.0\\r\\n\\r\\n' >&3; "
                            "head -c 12 <&3; } 2>&1" % port, check=False)
        if not got.startswith("HTTP/1.0"):
            n, s = s.stop(), None
            raise Fail("the host server on 127.0.0.1:%d is not reached at "
                       "10.117.0.1 through the nat: %r, %d tcp packet(s) of "
                       "it on ticnt1 eth0" % (port, got.strip(), n))
        expect_count(s, 3, what="the tcp exchange through the nat")
        s = None
        dump_ip("tinat1", "ticnt1", "10.117.0.10")
        must(cli("del", "tinat1"), "del nat")
        wait_topo("tinat1", False)
        must(cli("unplug", "ticnt1", "eth0", "tinatlan"), "unplug")
    finally:
        # a sniff left on would end with ticnt1, a warning of the server
        if s:
            s.stop()
        srv.shutdown()
        srv.server_close()


def t_a2b():
    add_cnt("ticntB", "s")
    must(cli("add", "a2b", "tia2b"), "add a2b")
    wait_topo("tia2b", True)
    for item, num, lan in (("ticnt1", "eth0", "tilanA"), ("tia2b", "A", "tilanA"),
                           ("tia2b", "B", "tilanB"), ("ticntB", "eth0", "tilanB")):
        must(cli("plug", item, num, lan, ack=5), "plug")
    wait_answer("ticntB")
    ssh("ticnt1", "ip addr flush dev eth0")
    address("ticnt1", 0, "10.2.2.1/24")
    address("ticntB", 0, "10.2.2.2/24")
    time.sleep(1)
    loss, base = ping_stats("ticnt1", "10.2.2.2", 20)
    if loss != 0 or base is None or base > 50:
        raise Fail("clean a2b: loss %s%%, rtt %s ms" % (loss, base))
    must(cli("cnf", "tia2b", "A2B delay=100"),
         "cnf delay")
    time.sleep(1)
    loss, rtt = ping_stats("ticnt1", "10.2.2.2", 10)
    if rtt is None or rtt < 80:
        raise Fail("delay=100 one way: rtt is %s ms" % rtt)
    must(cli("cnf", "tia2b", "A2B delay=0"),
         "cnf delay 0")
    must(cli("cnf", "tia2b", "A2B loss=5000"),
         "cnf loss")
    time.sleep(1)
    sa = Sniff("ticnt1", 0, "icmp").start()
    sb = Sniff("ticntB", 0, "icmp").start()
    loss, _ = ping_stats("ticnt1", "10.2.2.2", 100)
    na, nb = sa.stop(), sb.stop()
    if not 20 <= loss <= 80:
        raise Fail("loss=5000 (50%%): ping reports %d%% lost" % loss)
    if nb >= na or nb < 20:
        raise Fail("loss A2B: %d icmp before the cable, %d after"
                   % (na, nb))
    must(cli("cnf", "tia2b", "A2B loss=0"),
         "cnf loss 0")
    time.sleep(1)
    loss, rtt = ping_stats("ticnt1", "10.2.2.2", 20)
    if loss != 0 or rtt is None or rtt > 50:
        raise Fail("a2b restored: loss %s%%, rtt %s ms" % (loss, rtt))
    must(cli("del", "tia2b"), "del a2b")
    wait_topo("tia2b", False)
    must(cli("del", "ticntB"), "del")
    wait_topo("ticntB", False)
    must(cli("unplug", "ticnt1", "eth0", "tilanA"), "unplug")
    must(cli("plug", "ticnt1", "eth0", "tilan1"), "plug")


def c2c_evidence(name):
    """What a c2c that does not carry frames looks like, for the report."""
    out = []
    for net in (NET, PEER):
        got = [c for c in ftopo(net).get("c2c", []) or []
               if c.get("name") == name]
        for c in got:
            out.append("%s: master=%s tcp=%s udp=%s loc_udp_port=%s "
                       "dist_udp_port=%s"
                       % (net, c.get("local_is_master"),
                          c.get("tcp_connection"), c.get("udp_connection"),
                          c.get("loc_udp_port"), c.get("dist_udp_port")))
        if not got:
            out.append("%s: no c2c of that name in the topology: %s"
                       % (net, name))
    for net in (NET, PEER):
        d = proxy_dir(net)
        socks = sorted(f for f in os.listdir(d) if f.startswith("dgram_c2c")) \
            if os.path.isdir(d) else []
        out.append("%s: %s" % (d, " ".join(socks) or "no dgram_c2c socket"))
    r = subprocess.run(["pgrep", "-af", "cloonix-c2c"], capture_output=True,
                       text=True)
    out.append("cloonix-c2c processes:\n    "
               + (r.stdout.strip().replace("\n", "\n    ") or "none"))
    out.append("the syslog between the two 'add c2c' of this run says the "
               "rest: grep -E 'c2c|udp proxy' /var/log/syslog")
    return "\n".join(out)


def c2c_peered(name, net):
    for c in ftopo(net).get("c2c", []) or []:
        if c.get("name") == name:
            return c.get("tcp_connection") == 1 and c.get("udp_connection") == 1
    return False


def add_c2c(name, lan, peer_lan):
    """A c2c to PEER, peered on tcp and udp, its two ends plugged."""
    must(cli("add", "c2c", name, PEER), "add c2c")
    end = time.time() + 60
    while not (in_topo(name) and in_topo(name, PEER) and
               c2c_peered(name, NET)):
        if time.time() > end:
            raise Fail("the c2c %s is not peered on tcp and udp in 60 s\n%s"
                       % (name, c2c_evidence(name)))
        time.sleep(0.2)
    must(cli("plug", name, lan), "plug c2c")
    must(cli("plug", name, peer_lan, net=PEER), "plug c2c peer")


def t_c2c():
    name = "%s2%s" % (NET, PEER)
    add_cnt("tipeer", "s", net=PEER)
    add_c2c(name, "tilan1", "tilanp")
    must(cli("plug", "tipeer", "eth0", "tilanp", net=PEER), "plug peer")
    wait_answer("tipeer", PEER)
    ssh("ticnt1", "ip addr flush dev eth0")
    address("ticnt1", 0, "10.3.3.1/24")
    address("tipeer", 0, "10.3.3.2/24", net=PEER)
    s_arp = Sniff("tipeer", 0, "arp", net=PEER).start()
    s_icmp = Sniff("tipeer", 0, "icmp", net=PEER).start()
    ping("ticnt1", "10.3.3.2", 4)
    expect_count(s_arp, 1, what="an arp crossed the c2c")
    expect_count(s_icmp, 8, what="4 requests and 4 replies over the c2c")
    ping("tipeer", "10.3.3.1", 3, net=PEER)
    must(cli("del", name), "del c2c")
    wait_topo(name, False)
    wait_topo(name, False, net=PEER)
    must(cli("del", "tipeer", net=PEER), "del peer")
    wait_topo("tipeer", False, net=PEER)


def t_kvm():
    need_kvm()
    wait_answer("tikvm1", timeout=180)
    wait_answer("tikvm2", timeout=180)
    why_says("tikvm1", ("kvm tikvm1: pid", "answers its pings",
                        "its startup dialog: done", "its stderr ends"))
    must(cli("plug", "tikvm1", "eth0", "tilanK", ack=5), "plug")
    must(cli("plug", "tikvm2", "eth0", "tilanK", ack=5), "plug")
    must(cli("plug", "tikvm1", "eth1", "tilan1", ack=5), "plug")
    time.sleep(2)
    address("tikvm1", 0, "10.4.4.1/24")
    address("tikvm2", 0, "10.4.4.2/24")
    address("tikvm1", 1, "10.3.3.5/24")
    s = Sniff("tikvm1", 0, "icmp").start()
    ping("tikvm1", "10.4.4.2", 4)
    expect_count(s, 8, what="4 requests and 4 replies kvm to kvm")
    # the not sniffed eth of a kvm, armed by the sniff itself
    s = Sniff("tikvm1", 1, "icmp").start()
    ping("ticnt1", "10.3.3.5", 4)
    expect_count(s, 8, what="4 requests and 4 replies cnt to kvm")
    tmp = tempfile.mkdtemp(prefix="testitall_")
    try:
        src = os.path.join(tmp, "kput.txt")
        open(src, "w").write("kvm %d\n" % os.getpid())
        must(cli("scp", src, "tikvm1:/tmp/"), "scp to a kvm")
        if ssh("tikvm1", "cat /tmp/kput.txt") != open(src).read():
            raise Fail("the file did not arrive in the kvm as sent")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def t_nat_kvm():
    need_kvm()
    must(cli("unplug", "tikvm2", "eth0", "tilanK"), "unplug")
    must(cli("add", "nat", "tinatk"), "add nat")
    wait_topo("tinatk", True)
    must(cli("plug", "tinatk", "tinatK"), "plug nat")
    must(cli("plug", "tikvm2", "eth0", "tinatK"), "plug")
    ssh("tikvm2", "ip addr flush dev eth0")
    s = Sniff("tikvm2", 0, "udp port 67 or udp port 68").start()
    ssh("tikvm2", "timeout 30 dhclient -1 eth0")
    expect_count(s, 2, what="the dhcp exchange with the nat")
    got = ssh("tikvm2", "ip -4 -o addr show dev eth0")
    if "10.117.0.10/" not in got:
        raise Fail("dhclient did not get 10.117.0.10: %s" % got.strip())
    dump_ip("tinatk", "tikvm2", "10.117.0.10")
    ssh("tikvm2", "iperf3 -s -D")
    hport = host_port_free()
    must(cli("cnf", "tinatk", "publish=%d:5201" % hport),
         "cnf publish")
    end = time.time() + 15
    while time.time() < end and not host_connect(hport):
        time.sleep(0.2)
    if not host_connect(hport):
        raise Fail("127.0.0.1:%d published to the kvm's 5201 refuses the "
                   "connection" % hport)
    # bound on one address of the host: there only, said by dump commands
    must(cli("cnf", "tinatk", "publish=127.0.0.1:%d:5201" % hport),
         "cnf publish on 127.0.0.1")
    end = time.time() + 15
    while time.time() < end and not host_connect(hport):
        time.sleep(0.2)
    if not host_connect(hport):
        raise Fail("127.0.0.1:%d published on 127.0.0.1 refuses the "
                   "connection" % hport)
    other = host_global_v4()
    if other and host_connect(hport, addr=other):
        raise Fail("%s:%d answers, the port published on 127.0.0.1 only"
                   % (other, hport))
    line = "publish=127.0.0.1:%d:5201" % hport
    if line not in must(cli("dump", "commands"), "dump commands"):
        raise Fail("dump commands lacks %s" % line)
    print("      publish= on 127.0.0.1: answers there%s, in dump commands"
          % (", not on %s" % other if other else ""))
    must(cli("cnf", "tinatk", "publish=none"), "cnf none")
    end = time.time() + 15
    while time.time() < end and host_connect(hport):
        time.sleep(0.2)
    if host_connect(hport):
        raise Fail("127.0.0.1:%d still answers after publish=none" % hport)
    show("ping -c 1 -W 2 1.1.1.1")
    host_out = subprocess.run(["ping", "-c", "1", "-W", "2", "1.1.1.1"],
                              capture_output=True).returncode == 0
    if host_out:
        # The internet loses an echo now and then: reached is one answer of 5,
        # and the sniff sees each request leave and each answer come back.
        s = Sniff("tikvm2", 0, "icmp and host 1.1.1.1").start()
        out = ssh("tikvm2", "ping -c 5 -i 0.3 -W 2 1.1.1.1", check=False)
        got = [l for l in out.splitlines() if " received" in l]
        got = int(got[0].split(" received")[0].split()[-1]) if got else 0
        if got == 0:
            raise Fail("tikvm2 does not reach 1.1.1.1 through the nat:\n%s"
                       % out)
        print("      1.1.1.1 answered %d of 5 echo requests through the nat"
              % got)
        expect_count(s, 5 + got, what="the internet through the nat")
    else:
        print("      (the host does not reach 1.1.1.1: the internet through "
              "the nat is not checked)")
    must(cli("del", "tinatk"), "del nat")
    wait_topo("tinatk", False)


def t_save():
    need_kvm()
    path, seen = shared_file("testitall_%s_tikvm1.qcow2" % NET)
    if os.path.exists(path):
        os.unlink(path)
    try:
        must(cli("save", "tikvm1", seen, ack=300), "save")
        end = time.time() + 30
        while time.time() < end and not os.path.exists(path):
            time.sleep(0.2)
        if not os.path.exists(path):
            raise Fail("save answered ok and %s does not exist" % path)
        if open(path, "rb").read(4) != b"QFI\xfb":
            raise Fail("%s is not a qcow2" % path)
    finally:
        if os.path.exists(path):
            os.unlink(path)


def web_status(port, user, pw, ip="127.0.0.1"):
    """The http status of GET / on the web port with user:pw, as curl -sk -u
    gives it, in python: the machines of the tests have no curl."""
    show("curl -sk -o /dev/null -w %%{http_code} -u %s:... https://%s:%s/"
         % (user, ip, port))
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    auth = base64.b64encode(("%s:%s" % (user, pw)).encode()).decode()
    got = b""
    try:
        with socket.create_connection((ip, int(port)), timeout=15) as raw:
            with ctx.wrap_socket(raw) as s:
                s.sendall(("GET / HTTP/1.1\r\nHost: %s:%s\r\nAuthorization: "
                           "Basic %s\r\nConnection: close\r\n\r\n"
                           % (ip, port, auth)).encode())
                # the whole answer, as curl reads it: a client gone before
                # the end of the page is a cut the server says in a KERR
                while True:
                    chunk = s.recv(4096)
                    if not chunk:
                        break
                    got += chunk
    except OSError as err:
        # a close with no close_notify of tls, after the answer, is its end
        if b"\r\n" not in got:
            return "no answer (%s)" % err
    m = re.match(rb"HTTP/1\.[01] (\d{3})", got)
    return m.group(1).decode() if m else "no status in %r" % got[:60]


def t_web():
    port = cfg_value(NET, "cloonix_web")
    passwd = cfg_value(NET, "cloonix_passwd")
    if not port or not passwd:
        raise Fail("no cloonix_web or cloonix_passwd for %s in cloonix.cfg"
                   % NET)
    def code(pw):
        return web_status(port, NET, pw)
    got = code("not_the_password")
    if got != "401":
        raise Fail("https with a wrong password: expected 401, got %s" % got)
    got = code(passwd)
    if got != "200":
        raise Fail("https with the right password: expected 200, got %s" % got)


def t_rmall():
    for net in (NET, PEER):
        erase(net)


# the flows: every byte path under load: iperf3 cnt to cnt, sniff to a reading
# and to a non reading client, scp through the agent, c2c, a2b rate, nat.

IPERF_PORT = 5201
FA, FB = "tiflowA", "tiflowB"


def iperf_server(node, net=None, port=IPERF_PORT, idle=None):
    """iperf3 -D forks before it listens, so the process being there is not
    the port being open: a client that connects in between is reset, and
    through a nat the reset reaches the host as the answer of the guest.
    The listening socket is what is waited for. idle: the seconds with no
    data after which it leaves a client that is gone, 120 without it, and
    says busy to the others until then."""
    more = " --rcv-timeout %d" % (1000 * idle) if idle else ""
    ssh(node, "pkill -f '[i]perf3 -s' 2>/dev/null; true", net=net, check=False)
    # its own account in /tmp/iperf3_s.log of the guest, for a failure
    ssh(node, "rm -f /tmp/iperf3_s.log; iperf3 -s -p %d%s -D "
              "--logfile /tmp/iperf3_s.log >/dev/null 2>&1" % (port, more),
        net=net)
    for _ in range(40):
        if ssh(node, "ss -Hltn | grep -q ':%d ' && echo up" % port, net=net,
               check=False).strip():
            return
        time.sleep(0.5)
    raise Fail("iperf3 -s does not listen on %d in %s" % (port, node))


def iperf_parse(out):
    """(sender Mbit/s, receiver Mbit/s, udp loss percent or None)."""
    snd = rcv = loss = None
    for line in out.splitlines():
        m = None
        for tag in ("sender", "receiver"):
            if tag in line:
                m = tag
        if not m:
            continue
        w = line.split()
        try:
            i = w.index("Mbits/sec")
        except ValueError:
            continue
        val = float(w[i - 1])
        if m == "sender":
            snd = val
        else:
            rcv = val
            if "%" in line:
                loss = float(line.split("(")[1].split("%")[0])
    return snd, rcv, loss


def iperf_run(node, target, secs=4, extra="", net=None, port=IPERF_PORT):
    for _ in range(4):
        out = ssh(node, "iperf3 -c %s -p %d -t %d -f m %s 2>&1"
                        % (target, port, secs, extra), net=net, check=False,
                  timeout=secs + 60)
        # its server still closes the run before
        if "server is busy" not in out:
            break
        time.sleep(1)
    snd, rcv, loss = iperf_parse(out)
    if snd is None and rcv is None:
        raise Fail("iperf3 %s -> %s gave no result:\n%s"
                   % (node, target, out.strip()[-600:]))
    return snd, rcv, loss


def iperf_bg(node, target, secs, extra="", net=None, port=IPERF_PORT):
    """The same run left in the background; returns the Popen."""
    cmd = "iperf3 -c %s -p %d -t %d -f m %s 2>&1" % (target, port, secs, extra)
    show('cloonix cli %s ssh %s "%s" &' % (net or NET, node, cmd))
    return subprocess.Popen(CLOONIX + ["cli", net or NET, "ssh", node, cmd],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, stdin=subprocess.DEVNULL)


def mbits(label, snd, rcv=None, loss=None):
    extra = ""
    if rcv is not None:
        extra += "  receiver %.1f" % rcv
    if loss is not None:
        extra += "  loss %.1f%%" % loss
    print("      %-32s %8.1f Mbit/s%s" % (label, snd if snd is not None
                                           else rcv, extra))


def big_file(path, mega):
    show("dd if=/dev/urandom of=%s bs=1M count=%d" % (path, mega))
    with open(path, "wb") as f:
        for _ in range(mega):
            f.write(os.urandom(1 << 20))


def md5_host(path):
    import hashlib
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def md5_guest(node, path, net=None):
    return ssh(node, "md5sum %s" % path, net=net).split()[0]


def t_flow_lan():
    add_cnt(FA, "s", rootfs=PERF_ROOTFS)
    add_cnt(FB, "s", rootfs=PERF_ROOTFS)
    must(cli("plug", FA, "eth0", "tilanF", ack=5), "plug")
    must(cli("plug", FB, "eth0", "tilanF", ack=5), "plug")
    wait_answer(FA)
    wait_answer(FB)
    address(FA, 0, "10.6.6.1/24")
    address(FB, 0, "10.6.6.2/24")
    iperf_server(FB)
    snd, rcv, _ = iperf_run(FA, "10.6.6.2")
    mbits("cnt to cnt on one lan", snd, rcv)
    if snd < 50:
        raise Fail("a lan between two containers carries %.1f Mbit/s" % snd)


def t_flow_sniff():
    """The sniff stream to a client that reads it, then to one that does not."""
    s = Sniff(FB, 0, "").start()
    snd, rcv, _ = iperf_run(FA, "10.6.6.2")
    n = s.stop()
    mbits("iperf under an unfiltered sniff", snd, rcv)
    print("      the sniff client received %d packets" % n)
    if n < 1000:
        raise Fail("the unfiltered sniff of an iperf run delivered %d "
                   "packets" % n)
    if snd < 20:
        raise Fail("iperf fell to %.1f Mbit/s under a sniff that is read" % snd)
    must(cli("dump", "commands", quiet=True), "dump commands after the sniff")

    # A client that does not read: nothing on the lan or from the server may
    # depend on it.
    show("cloonix cli %s sniff %s eth0 --bytes   (stdout never read)"
         % (NET, FB))
    stuck = subprocess.Popen(CLOONIX + ["cli", NET, "sniff", FB, "eth0",
                                        "--bytes"],
                             stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL)
    try:
        time.sleep(2)
        snd, rcv, _ = iperf_run(FA, "10.6.6.2", secs=6)
        mbits("iperf under a sniff nobody reads", snd, rcv)
        if snd < 20:
            raise Fail("iperf fell to %.1f Mbit/s under a stalled sniff "
                       "client" % snd)
        r = cli("dump", "commands", timeout=10)
        must(r, "dump commands while a sniff client is stalled")
        ssh(FA, "echo alive", timeout=30)
    finally:
        stuck.kill()
        stuck.wait()
    time.sleep(2)
    s = Sniff(FB, 0, "icmp").start()
    ping(FA, "10.6.6.2", 3)
    expect_count(s, 6, what="a new sniff after the stalled one")


def t_flow_scp():
    """scp through the agent, alone, then while iperf and a sniff both run."""
    tmp = tempfile.mkdtemp(prefix="testitall_flow_")
    try:
        src = os.path.join(tmp, "big.bin")
        big_file(src, 48)
        want = md5_host(src)
        t = time.time()
        must(cli("scp", src, FA + ":/tmp/big.bin"), "scp up")
        up = time.time() - t
        if md5_guest(FA, "/tmp/big.bin") != want:
            raise Fail("48 MB to a cnt: the md5 differs")
        back = os.path.join(tmp, "back.bin")
        t = time.time()
        must(cli("scp", FA + ":/tmp/big.bin", back), "scp down")
        down = time.time() - t
        if md5_host(back) != want:
            raise Fail("48 MB back from a cnt: the md5 differs")
        print("      48 MB through the agent: up %.1f MB/s, down %.1f MB/s"
              % (48 / up, 48 / down))

        s = Sniff(FB, 0, "").start()
        bg = iperf_bg(FA, "10.6.6.2", 20)
        try:
            t = time.time()
            must(cli("scp", src, FB + ":/tmp/big.bin"), "scp up under load")
            up = time.time() - t
            if md5_guest(FB, "/tmp/big.bin") != want:
                raise Fail("48 MB into the iperf receiver, under a sniff: "
                           "the md5 differs")
            os.unlink(back)
            t = time.time()
            must(cli("scp", FB + ":/tmp/big.bin", back), "scp down under load")
            down = time.time() - t
            if md5_host(back) != want:
                raise Fail("48 MB back under load: the md5 differs")
            print("      48 MB while iperf and a sniff run: up %.1f MB/s, "
                  "down %.1f MB/s" % (48 / up, 48 / down))
        finally:
            n = s.stop()
            bg.kill()
            bg.wait()
            ssh(FA, "pkill -f '[i]perf3 -c' 2>/dev/null; true", check=False)
        print("      the sniff beside the scp received %d packets" % n)
        if n < 1000:
            raise Fail("the sniff beside the scp received %d packets" % n)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def t_flow_a2b():
    must(cli("add", "a2b", "tiflowab"), "add a2b")
    wait_topo("tiflowab", True)
    must(cli("unplug", FB, "eth0", "tilanF"), "unplug")
    must(cli("plug", "tiflowab", "A", "tilanF", ack=5), "plug")
    must(cli("plug", "tiflowab", "B", "tilanG", ack=5), "plug")
    must(cli("plug", FB, "eth0", "tilanG", ack=5), "plug")
    time.sleep(1)
    ping(FA, "10.6.6.2", 3)
    must(cli("cnf", "tiflowab", "A2B rate=1000"),
         "cnf rate")
    time.sleep(1)
    snd, rcv, _ = iperf_run(FA, "10.6.6.2")
    mbits("a2b rate 1000 kB/s, A to B", snd, rcv)
    if rcv is None or not 2 <= rcv <= 12:
        raise Fail("rate=1000 kB/s (8 Mbit/s) one way: the receiver got "
                   "%s Mbit/s" % rcv)
    snd, rcv, _ = iperf_run(FA, "10.6.6.2", extra="-R")
    mbits("the other direction, not limited", snd, rcv)
    if rcv is None or rcv < 30:
        raise Fail("rate on A2B slowed B2A too: %s Mbit/s" % rcv)
    must(cli("cnf", "tiflowab", "A2B rate=0"),
         "cnf rate 0")
    time.sleep(1)
    snd, rcv, _ = iperf_run(FA, "10.6.6.2")
    mbits("rate removed", snd, rcv)
    if snd < 50:
        raise Fail("rate 0 did not restore the cable: %.1f Mbit/s" % snd)
    must(cli("del", "tiflowab"), "del a2b")
    wait_topo("tiflowab", False)
    must(cli("unplug", FB, "eth0", "tilanG"), "unplug")
    must(cli("plug", FB, "eth0", "tilanF", ack=5), "plug")


def t_flow_c2c():
    name = "%s2%s" % (NET, PEER)
    add_cnt("tiflowP", "s", net=PEER, rootfs=PERF_ROOTFS)
    add_c2c(name, "tilanF", "tilanP")
    must(cli("plug", "tiflowP", "eth0", "tilanP", net=PEER), "plug peer")
    wait_answer("tiflowP", PEER)
    address("tiflowP", 0, "10.6.6.3/24", net=PEER)
    # The cable is asked for on both nets; how long after the two ok the
    # frames cross is measured rather than assumed.
    t = time.time()
    end = t + 30
    while not ping(FA, "10.6.6.3", 1, check=False):
        if time.time() > end:
            raise Fail("nothing crosses the c2c 30s after both ends are "
                       "cabled\n" + c2c_evidence(name))
        time.sleep(0.2)
    print("      the c2c carried a ping %.0fs after the cabling"
          % (time.time() - t))
    iperf_server("tiflowP", net=PEER)
    snd, rcv, _ = iperf_run(FA, "10.6.6.3", secs=5)
    mbits("tcp across the c2c", snd, rcv)
    if rcv is None or rcv < 5:
        raise Fail("tcp across the c2c: the receiver got %s Mbit/s" % rcv)
    snd, rcv, loss = iperf_run(FA, "10.6.6.3", secs=4, extra="-u -b 20M")
    mbits("udp 20 Mbit/s across the c2c", snd, rcv, loss)
    if loss is None or loss > 50:
        raise Fail("udp 20 Mbit/s across the c2c: %s%% lost" % loss)
    must(cli("del", name), "del c2c")
    wait_topo(name, False)
    wait_topo(name, False, net=PEER)
    must(cli("del", "tiflowP", net=PEER), "del peer")
    wait_topo("tiflowP", False, net=PEER)


def publish_evidence(hport):
    """What a failed publish leaves behind: who holds the host port, what the
    guest server saw, and the nat lines of the syslog."""
    out = []
    r = subprocess.run(["ss", "-ltnp"], capture_output=True, text=True)
    out.append("  host port %d: %s" % (hport, " | ".join(
        l.strip() for l in r.stdout.splitlines() if ":%d " % hport in l)
        or "nobody listens"))
    out.append("  guest iperf3 -s log:\n    %s"
               % ssh(FB, "cat /tmp/iperf3_s.log", check=False).strip()
                 .replace("\n", "\n    "))
    r = subprocess.run("grep -ih 'nat' %s | tail -25" % SYSLOG,
                       shell=True, capture_output=True, text=True)
    out.append("  syslog nat lines:\n    %s"
               % (r.stdout.strip().replace("\n", "\n    ") or "(none)"))
    return "\n".join(out)


def tcp_lines(packets, limit=12):
    """The first tcp frames of a sniff, one line each: who, to whom, flags."""
    out = []
    for p in packets[:limit]:
        if len(p) < 54 or p[12:14] != b"\x08\x00" or p[23] != 6:
            out.append("    %d bytes, not tcp over ipv4" % len(p))
            continue
        ihl = (p[14] & 15) * 4
        t = p[14 + ihl:]
        flags = "".join(c for c, b in zip("FSRPAU", (1, 2, 4, 8, 16, 32))
                        if t[13] & b)
        out.append("    %s:%d > %s:%d [%s] from mac %s"
                   % (".".join(map(str, p[26:30])), (t[0] << 8) | t[1],
                      ".".join(map(str, p[30:34])), (t[2] << 8) | t[3],
                      flags, ":".join("%02x" % x for x in p[6:12])))
    return "\n".join(out) or "    (no frame)"


def t_flow_nat():
    if not shutil.which("iperf3"):
        print("      (no iperf3 on the host: the nat flow is not measured)")
        return
    port = host_port_free()
    show("iperf3 -s -1 -p %d -B 127.0.0.1" % port)
    srv = subprocess.Popen(["iperf3", "-s", "-1", "-p", str(port), "-B",
                            "127.0.0.1"], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL)
    try:
        must(cli("add", "nat", "tiflownat"), "add nat")
        wait_topo("tiflownat", True)
        must(cli("plug", "tiflownat", "tilanN"), "plug nat")
        must(cli("unplug", FB, "eth0", "tilanF"), "unplug")
        must(cli("plug", FB, "eth0", "tilanN"), "plug")
        ssh(FB, "ip addr flush dev eth0")
        address(FB, 0, "10.117.0.10/24")
        ssh(FB, "ip route replace default via 10.117.0.1")
        time.sleep(1)
        snd, rcv, _ = iperf_run(FB, "10.117.0.1", secs=4, port=port)
        mbits("cnt to the host through the nat", snd, rcv)
        if rcv is None or rcv < 5:
            raise Fail("iperf through the nat to the host: %s Mbit/s" % rcv)
        srv.wait(timeout=10)
        hport = host_port_free()
        must(cli("cnf", "tiflownat", "publish=%d:%d"
                 % (hport, IPERF_PORT)), "cnf publish")
        iperf_server(FB)
        # No probing connect (iperf3 -s takes it as a test, then resets): the ok of
        # the publish is under test. A reset (guest silent to the syn) is
        # retried once 3 s later, sniffed on the guest: an answer then is a race
        # fault, none a broken publish.
        first = None
        seen = ""
        for attempt in (1, 2):
            sn = None
            if attempt == 2:
                sn = Sniff(FB, 0, "tcp port %d" % IPERF_PORT).start()
            show("iperf3 -c 127.0.0.1 -p %d -t 4 -f m" % hport)
            t0 = time.time()
            r = subprocess.run(["iperf3", "-c", "127.0.0.1", "-p", str(hport),
                                "-t", "4", "-f", "m"], capture_output=True,
                               text=True, timeout=60)
            took = time.time() - t0
            snd, rcv, _ = iperf_parse(r.stdout)
            if sn:
                sn.stop()
                seen = ("  second try, ended after %.1f s, %d frame(s) of port "
                        "%d seen on %s eth0:\n%s\n  in %s:\n    %s"
                        % (took, sn.count, IPERF_PORT, FB,
                           tcp_lines(sn.packets), FB,
                           ssh(FB, "ip -4 addr show eth0 | grep inet; "
                                   "ip neigh; ss -Htan | grep ':%d '; "
                                   "pgrep -a iperf3" % IPERF_PORT,
                               check=False).strip().replace("\n", "\n    ")))
            if snd is not None or rcv is not None:
                break
            if first is None:
                first = ("first try, ended after %.1f s: %s"
                         % (took, (r.stdout + r.stderr).strip()[-400:]))
                time.sleep(3)
        if snd is None and rcv is None:
            raise Fail("iperf3 from the host into the published port, twice "
                       "3 s apart:\n%s\n%s\n%s"
                       % (first, seen, publish_evidence(hport)))
        if first is not None:
            raise Fail("the published port answered only on the second try, "
                       "3 s after the ok of cnf publish=: the nat was not "
                       "ready for the guest when the ok was given\n%s\n%s\n%s"
                       % (first, seen, publish_evidence(hport)))
        mbits("host to cnt through publish=", snd, rcv)
        if rcv is None or rcv < 5:
            raise Fail("iperf from the host through publish=: %s Mbit/s" % rcv)
        must(cli("del", "tiflownat"), "del nat")
        wait_topo("tiflownat", False)
        must(cli("unplug", FB, "eth0", "tilanN"), "unplug")
    except Fail as e:
        # Every failure of the phase, a hang included, comes with the
        # evidence, once.
        if "syslog nat lines" in str(e):
            raise
        raise Fail("%s\n%s" % (e, publish_evidence(port)))
    finally:
        srv.kill()


def t_flow_end():
    for name in (FA, FB):
        must(cli("del", name), "del")
        wait_topo(name, False)


def t_flow_scp_kvm():
    need_kvm()
    tmp = tempfile.mkdtemp(prefix="testitall_flow_")
    try:
        src = os.path.join(tmp, "big.bin")
        big_file(src, 32)
        want = md5_host(src)
        t = time.time()
        must(cli("scp", src, "tikvm1:/tmp/big.bin"), "scp up to a kvm")
        up = time.time() - t
        if md5_guest("tikvm1", "/tmp/big.bin") != want:
            raise Fail("32 MB to a kvm over the virtio serial: the md5 differs")
        back = os.path.join(tmp, "back.bin")
        t = time.time()
        must(cli("scp", "tikvm1:/tmp/big.bin", back), "scp down from a kvm")
        down = time.time() - t
        if md5_host(back) != want:
            raise Fail("32 MB back from a kvm: the md5 differs")
        print("      32 MB over the virtio serial: up %.1f MB/s, down %.1f MB/s"
              % (32 / up, 32 / down))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


CHECKS = (
    ("list", t_net),
    ("recorders", t_recorders),
    ("kvm boot", t_kvm_boot),
    ("cnt+lan, sniff", t_cnt_lan),
    ("eth kinds", t_eth_kinds),
    ("unplug", t_del_lan),
    ("cable", t_link),
    ("del", t_del_item),
    ("long name", t_long_name),
    ("scp", t_scp),
    ("vmount, startup_env", t_vmount),
    ("cnf caps", t_cnf_cnt),
    ("stp", t_stp),
    ("dump", t_dump),
    ("position", t_position),
    ("tap", t_tap),
    ("nat cnt", t_nat_cnt),
    ("a2b", t_a2b),
    ("c2c", t_c2c),
    ("flow lan", t_flow_lan),
    ("flow sniff, read and unread", t_flow_sniff),
    ("flow scp through the agent", t_flow_scp),
    ("flow a2b rate", t_flow_a2b),
    ("flow c2c", t_flow_c2c),
    ("flow nat", t_flow_nat),
    ("flow end", t_flow_end),
    ("kvm", t_kvm),
    ("kvm cable", t_link_kvm),
    ("flow scp to a kvm", t_flow_scp_kvm),
    ("nat kvm", t_nat_kvm),
    ("save", t_save),
    ("web", t_web),
    ("del all", t_rmall),
)


def phase(name):
    """A marker in the syslog so every KERR after it belongs to a named step.

    Tagged KERR-MARK: a grep KERR keeps it, kerr_triage.py takes it as a
    marker and not as a KERR.
    """
    try:
        syslog.openlog("KERR-MARK")
        syslog.syslog("CLOONIX-PHASE %s" % name)
    except Exception:
        pass


def server_gone(name, failed):
    """After the failed check name: the server of the net answers dump
    commands within 30 s, or it is gone, a failure of its own added, and
    the checks after it, each of which stands on it, would only repeat
    that."""
    for _ in range(3):
        if cli("dump", "commands", timeout=10, quiet=True).returncode == 0:
            return False
        time.sleep(5)
    failed.append(("after " + name, Fail(
        "the server of %s no longer answers: the checks after %s not "
        "played" % (NET, name))))
    print("the server of %s no longer answers after %s: the run ends"
          % (NET, name))
    return True


def checks_played(checks, tag="", more=lambda: ()):
    """The loop of testitall.py, testfailures.py, testbigflows.py,
    teststorm.py and every sub_*.py: a check that fails is told whole,
    with the lines of more(), and the next one goes on, so that one run
    gives every failure; setup or list ends it, the checks after it having
    nothing to stand on; so does a failure after which the server of the net
    no longer answers. The failures returned, (name, err) each."""
    failed = []
    for name, fn in checks:
        t = time.time()
        phase(tag + name)
        if len(checks) > 1:
            points.check(name, NET, PEER)
        print("[%6.1fs] %s" % (t - T0, name))
        try:
            fn()
        except Fail as err:
            fail_report(name, err, NET, more())
            failed.append((name, err))
            if name in ("list", "setup"):
                print("%s is needed by the checks after it: the run ends"
                      % name)
                break
            if server_gone(name, failed):
                break
            continue
        except Skip as why:
            skipped("%s, from here" % name, why)
            continue
        except Exception as err:
            err = Fail("a python error of the test, %s: %s\n%s"
                       % (type(err).__name__, err,
                          traceback.format_exc().rstrip()))
            fail_report(name, err, NET, more())
            failed.append((name, err))
            if server_gone(name, failed):
                break
            continue
        print("      ok in %.1fs" % (time.time() - t))
    return failed


def run_checks(checks, title, done):
    print(title)
    failed = checks_played(checks)
    if failed:
        if len(checks) > 1:
            failures_said(failed, len(checks), "check(s)")
        sys.exit(1)
    print()
    print("%s in %.0fs" % (done, time.time() - T0))


def main():
    run_checks(CHECKS, "testitall: every item on %s, peer %s" % (NET, PEER),
               "EVERY ITEM OK")


if __name__ == "__main__":
    main()
