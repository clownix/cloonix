#!/usr/bin/env python3
"""sub_neighbour - the nets of one machine never touch each other. The net and
its peer are quiet, each with containers, an a2b, a nat that publishes a port,
a tap and a macvlan on an interface of the host, all of the same names, a sat
and an lte on the one, a bt on the other. A third net of this machine is loud:
it makes and deletes items of these same names, asks for the same tap and the
same port, is stopped, started, its programs killed by kill -9.

  near      a net whose name is the start of that of the quiet one is started
            beside it, and stopped
  names     the items all asked at once, plugged, deleted one by one, then by a
            del all; the tap and the port of the quiet ones refused
  tap_gone  the tap of a net deleted by ip link, its name taken by another net:
            the del of the first one leaves that of the other
  lock      the lock of /run/netns held by another program: an add waits for it
            and says so
  killed    the program of a nat, suid_power, then every program killed; the
            net started again over what they left
  stop      the net stopped with its items, started, stopped again
  swap      the third net is quiet, those of the first one come and go

After each step, for each quiet net: no program ended nor renewed, no interface
made again nor out of its bridge, the namespaces, the cgroups, the sockets and
the port the same, dump commands the same, no KERR; its pings went on, by one
ssh each held from the start to the end. Skipped in a toy and without sudo. The
log of the third net is a socket of the test, as in sub_daemon_lost.
"""
import fcntl
import stat
import tempfile
from sublib import *
import sub_daemon_lost as lost
from sub_net_stop import cloonix, free_net

A, B, N, L, S, E, T = ("tisubN" + x for x in ("a", "b", "n", "l", "s", "e",
                                             "t"))
PHY, FAR = "tisubNp", "10.47.0.9"
L1, L2, L3, L4 = ("tisubNl%d" % i for i in range(4))
NATGW = "10.117.0.1"
PORTS = {}
# pings lost in a row, 0.2 s each
GAP = 10


def text(path):
    try:
        with open(path) as fd:
            return fd.read()
    except OSError:
        return ""


def many(net, lines, may_fail=()):
    """these lines, all at once"""
    procs = []
    for words in lines:
        show("cloonix cli %s %s &" % (net, " ".join(words)))
        procs.append((words, subprocess.Popen(
            CLOONIX + ["cli", net] + list(words), stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)))
    for words, p in procs:
        out = p.communicate(timeout=120)[0]
        if p.returncode and words[1] not in may_fail:
            raise Fail("%s %s: %s" % (net, " ".join(words), out.strip()))


def tap_of(net):
    return T + str((NET, PEER, lost.X).index(net))


def adds(net):
    kinds = [("add", "cnt", A, "eth=3", CNT_ROOTFS),
             ("add", "cnt", B, "eth=1", CNT_ROOTFS),
             ("add", "a2b", L), ("add", "tap", tap_of(net))]
    kinds.append(("add", "nat", N, "publish=127.0.0.1:%d:22" % PORTS[net]))
    if net != PEER:
        kinds += [("add", "sat", S), ("add", "lte", E)]
    if net != NET:
        kinds.append(("add", "bt", S + "b"))
    return kinds


def plugs(net):
    lines = [("plug", A, "eth0", L1), ("plug", L, "A", L1),
             ("plug", L, "B", L2), ("plug", B, "eth0", L2),
             ("plug", A, "eth1", L3), ("plug", N, L3),
             ("plug", A, "eth2", L4), ("plug", PHY + "_1", L4),
             ("plug", tap_of(net), L1)]
    return lines


def make(net):
    many(net, adds(net))
    must(cli("add", "phy", PHY, "--macvlan", net=net), "add phy")
    many(net, plugs(net))


class Quiet:
    """a net that nobody touches, and what it was"""
    def __init__(self, net):
        self.net, self.pings = net, []
        make(net)
        wait_answer(A, net)
        wait_answer(B, net)
        ip = "10.47.0.%d/24" % ((NET, PEER, lost.X).index(net) + 1)
        for node, num, addr in ((A, 0, "10.46.1.1/24"), (B, 0, "10.46.1.2/24"),
                                (A, 1, "10.117.0.10/24"), (A, 2, ip)):
            address(node, num, addr, net=net)
        for ip in ("10.46.1.2", NATGW, FAR):
            out = tempfile.TemporaryFile("w+")
            cmd = "ping -i 0.2 " + ip
            show('cloonix cli %s ssh %s "%s" &' % (net, A, cmd))
            self.pings.append((ip, out, subprocess.Popen(
                CLOONIX + ["cli", net, "ssh", A, cmd], stdout=out,
                stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)))
        for ip, out, _ in self.pings:
            if not until(lambda: len(self.seqs(out)) > 3, 30):
                raise Fail("%s of %s does not ping %s: %s"
                           % (A, net, ip, self.said(out)[-300:]))
        self.mark = (ti.syslog_mark(), len(lost.SAID))
        self.was = self.look()

    @staticmethod
    def said(out):
        out.seek(0)
        return out.read()

    def seqs(self, out):
        return [int(x) for x in re.findall(r"bytes from .*?icmp_seq=(\d+)",
                                           self.said(out))]

    def look(self):
        """{what: what tells it from another one of its name}"""
        got, base = {}, "/dev/shm/cloonix_%s" % self.net
        for pid in filter(str.isdigit, os.listdir("/proc")):
            line = text("/proc/%s/cmdline" % pid).replace("\0", " ")
            # those of the agent of a container come and go
            if line.startswith("sleep "):
                continue
            if "/cloonix_%s/" % self.net in text("/proc/%s/cgroup" % pid) or \
                    line.split(" ")[0].rsplit("/", 1)[-1].startswith(
                        "cloonix-") and carries(line, self.net):
                birth = text("/proc/%s/stat" % pid).rsplit(")", 1)[-1].split()
                got["program %s %s" % (pid, line[:90])] = birth[19:20]
        for n in ti.netns_list():
            if n == "cloonix_" + self.net or \
                    n.startswith("cloonix_%s_" % self.net):
                got["namespace " + n] = os.stat("/run/netns/" + n).st_ino
        for top, dirs, names in os.walk("/sys/fs/cgroup/cloonix_" + self.net):
            got["cgroup " + top] = os.stat(top).st_ino
        for top, dirs, names in os.walk(base):
            for n in names:
                st = os.lstat(os.path.join(top, n))
                if stat.S_ISSOCK(st.st_mode):
                    got["socket %s/%s" % (top, n)] = st.st_ino
        links = sudo("ip", "-n", "cloonix_" + self.net, "-o", "link",
                     quiet=True).stdout + "\n".join(
                         l for l in subprocess.run(
                             ["ip", "-o", "link"], capture_output=True,
                             text=True).stdout.splitlines()
                         if tap_of(self.net) in l)
        for l in links.splitlines():
            m = re.match(r"(\d+): ([^:@]+)", l)
            got["interface " + m.group(2)] = (
                m.group(1), re.findall(r"master \S+|link/ether \S+", l),
                "UP" in l.split(">")[0].strip("<").split(","))
        for l in text("/proc/net/tcp").splitlines()[1:]:
            w = l.split()
            if w[1].endswith(":%04X" % PORTS[self.net]) and w[3] == "0A":
                got["port %d" % PORTS[self.net]] = w[9]
        got["dump commands"] = must(cli("dump", "commands", net=self.net,
                                        quiet=True), "dump commands")
        return got

    def same(self, when):
        """nothing of it is gone or another"""
        now, wrong = self.look(), []
        for k, v in self.was.items():
            if k not in now:
                wrong.append("%s: gone" % k)
            elif now[k] != v:
                wrong.append("%s: %s, it was %s" % (k, now[k], v))
        for ip, out, p in self.pings:
            seqs = self.seqs(out)
            if p.poll() is not None or not until(
                    lambda: len(self.seqs(out)) > len(seqs) + 1, 20):
                wrong.append("the ping of %s ended: %s"
                             % (ip, self.said(out)[-300:]))
            gaps = [b - a - 1 for a, b in zip(seqs, seqs[1:]) if b - a > GAP]
            if gaps:
                wrong.append("the ping of %s lost %s in a row" % (ip, gaps))
        words = ("KERR: %s " % self.net, "KERR KILL %s " % self.net)
        log = ti.syslog_after(self.mark[0]).splitlines() + [
            x.encode() for x in lost.SAID[self.mark[1]:]]
        kerr = not_the_host(l for l in log if b" TRACE " not in l and any(
            w.encode() in l for w in words))
        self.mark = (ti.syslog_mark(), len(lost.SAID))
        if wrong or kerr:
            raise Fail("%s, a quiet net, %s:\n  %s" % (
                self.net, when, "\n  ".join(wrong[:20] + kerr[:10])))

    def ends(self):
        for _, out, p in self.pings:
            p.kill()
            p.wait()
            out.close()


QUIET = []


def all_same(when):
    each("quiet nets", QUIET, lambda q: q.same(when))


def fresh():
    """the loud net runs, empty"""
    if not lost.programs("main-server"):
        lost.started()
    must(cli("del", "all", net=lost.X), "del all")


def t_near():
    """nem beside nemo"""
    near, bin_dir = NET[:-1], os.path.dirname(WEBSHARK[1]).rsplit("/", 1)[0]
    if not near or os.path.exists("/dev/shm/cloonix_" + near):
        raise Skip("no net to start whose name is the start of " + NET)
    free = []
    for _ in range(3):
        s = socket.socket()
        s.bind(("", 0))
        free.append(s)
    door, web, low = (s.getsockname()[1] for s in free)
    for s in free:
        s.close()
    with tempfile.NamedTemporaryFile("w", suffix=".cfg") as cfg:
        cfg.write("CLOONIX_VERSION=%s\n\nCLOONIX_NET: %s {\n"
                  "  cloonix_ip       127.0.0.1\n  cloonix_port     %d\n"
                  "  cloonix_passwd   %sclown\n  cloonix_web      %d\n"
                  "  c2c_udp_ip       127.0.0.1\n  c2c_udp_port_low %d\n}\n"
                  % (version(), near, door, near, web, low))
        cfg.flush()
        show("cloonix-main-server %s %s" % (cfg.name, near))
        try:
            r = subprocess.run([bin_dir + "/cloonix-main-server", cfg.name,
                                near], capture_output=True, text=True,
                               stdin=subprocess.DEVNULL, timeout=90)
            if r.returncode or "NOW RUNNING" not in r.stdout:
                raise Fail("%s does not start while %s runs: exit %d: %s" % (
                    near, NET, r.returncode,
                    " ".join((r.stdout + r.stderr).split())[-300:]))
            all_same("%s started beside" % near)
        finally:
            mine, lost.X = lost.X, near
            if lost.programs():
                subprocess.run(CLOONIX + ["--cfg", cfg.name, "stop", near],
                               capture_output=True, stdin=subprocess.DEVNULL,
                               timeout=90)
            try:
                lost.nothing_left("%s stopped" % near)
            finally:
                lost.X = mine
    all_same("%s stopped" % near)


def version():
    return re.search(r"CLOONIX_VERSION=(\d+)", text(
        "/usr/libexec/cloonix/cloonfs/etc/cloonix.cfg")).group(1)


def refused(*words):
    if cli(*words, net=lost.X).returncode == 0:
        raise Fail("%s took what another net has: %s" % (lost.X,
                                                         " ".join(words)))


def t_names():
    fresh()
    make(lost.X)
    refused("add", "tap", tap_of(NET))
    refused("add", "tap", tap_of(PEER))
    refused("add", "nat", N + "2", "publish=127.0.0.1:%d:22" % PORTS[NET])
    all_same("the same names on " + lost.X)
    many(lost.X, [("del", w[2]) for w in adds(lost.X)] +
         [("del", PHY + "_1")])
    make(lost.X)
    must(cli("del", "all", net=lost.X), "del all")
    all_same("the same names deleted on " + lost.X)


def index(name):
    return text("/sys/class/net/%s/ifindex" % name).strip()


def t_tap_gone():
    name = T + "w"
    must(cli("add", "tap", name, net=lost.X), "add tap")
    sudo("ip", "link", "del", name)
    try:
        must(cli("add", "tap", name, net=PEER), "add tap, its name free")
        was = index(name)
        cli("del", name, net=lost.X)
        if not was or index(name) != was:
            raise Fail("the tap %s of %s went with the del of %s, that had one "
                       "of this name" % (name, PEER, lost.X))
    finally:
        cli("del", name, net=PEER)
    all_same("a tap taken back")


def t_lock():
    """the lock of /run/netns, that of ip netns too, held by a program"""
    fresh()
    show("flock /run/netns, held 11 s")
    mark, fd = len(lost.SAID), os.open("/run/netns", os.O_RDONLY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        p = subprocess.Popen(CLOONIX + ["cli", lost.X, "add", "cnt", A,
                                        CNT_ROOTFS], text=True,
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT)
        told = until(lambda: any("locked for 10 s by another program" in x
                                 for x in lost.SAID[mark:]), 60)
    finally:
        os.close(fd)
    out = p.communicate(timeout=120)[0]
    if p.returncode or not told:
        raise Fail("an add while the lock of /run/netns is held: %s%s" % (
            out.strip(), "" if told else "no KERR says that it waits"))
    all_same("the lock of /run/netns held")


def t_killed():
    fresh()
    make(lost.X)
    lost.killed("nat")
    lost.killed("suid-power")
    lost.soon("an add", lambda: cli("add", "cnt", A + "2", "eth=1", CNT_ROOTFS,
                                    net=lost.X).returncode == 0)
    all_same("programs of %s killed" % lost.X)
    lost.killed("")
    all_same("every program of %s killed" % lost.X)
    lost.started()
    all_same("%s started again" % lost.X)


def t_stop():
    fresh()
    make(lost.X)
    lost.stopped()
    all_same("%s stopped" % lost.X)
    lost.started()
    make(lost.X)
    all_same("%s started, the same names" % lost.X)


def t_swap():
    """what the net had is that of the third one now"""
    fresh()
    first = QUIET.pop(0)
    first.ends()
    erase(NET)
    QUIET.append(Quiet(lost.X))
    for _ in range(2):
        make(NET)
        must(cli("del", "all", net=NET), "del all")
    all_same("the same names come and go on " + NET)


def neighbour():
    need_bulk()
    if TOY:
        raise Skip("a toy is one net, started by its own command")
    if not sudo_ok():
        raise Skip("no passwordless sudo to look at the namespaces")
    lost.X = free_net()
    for net in (NET, PEER, lost.X):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        PORTS[net] = s.getsockname()[1]
        s.close()
    if not ti.veth_port((PHY, FAR), "neighbour"):
        raise Fail("no veth for the phy")
    erase(NET)
    erase(PEER)
    with tempfile.TemporaryDirectory() as where:
        lost.log_here(where)
        try:
            lost.started()
            QUIET.extend((Quiet(NET), Quiet(PEER)))
            steps(t_near, t_names, t_tap_gone, t_lock, t_killed, t_stop,
                  t_swap)
        except Fail:
            print("      the last lines of the log of %s:" % lost.X)
            for line in [x for x in lost.SAID if " TRACE " not in x][-30:]:
                print("        " + line[:300])
            raise
        finally:
            for q in QUIET:
                q.ends()
            if lost.programs():
                cloonix("stop", lost.X)
            del os.environ["CLOONIX_LOG_SOCKET"]
            erase(NET)
            erase(PEER)
            spare_done(PHY)


if __name__ == "__main__":
    run("three nets side by side", neighbour)
