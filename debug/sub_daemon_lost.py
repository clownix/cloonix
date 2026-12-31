#!/usr/bin/env python3
"""sub_daemon_lost - a daemon of the net killed, as an accident would: what is
said, what goes on, what is left. On a third net of this machine, as
sub_net_stop; skipped in a toy and without sudo.

  suid_power  the maker of the containers killed: started again, it knows
              those that run; a del, an add and a cap asked behind the kill,
              the directory of a persistent container untouched by the stop
  unmade      its child that unmakes a container killed: nothing is left of it
  maker       its child that makes a container killed, as a stop does, while it
              holds a user namespace: the net stops whole and starts again
  often       it cannot live: the net stops by itself, a container that no
              one unmounts keeps what it writes; the next start cleans
  doorways    the door of the clients killed: open again, the guests with it
  gui         the server of the canvas killed: the page is back
  no_process  the machine has no process left for the server, a limit of its
              own: said, the net goes on, the canvas is back once there is room
  air         the process that holds the radios killed: another one, an add
  items       a nat, an a2b, a capture killed: said, the item leaves the net,
              its name taken again; the capture starts again by itself
  frozen      a capture and the server of the canvas stopped by a SIGSTOP:
              each is replaced after its 20 s
  silent      cloonix-main-server stopped 23 s by a SIGSTOP: waited for by all,
              nothing of the net is lost
  lan, proxymous  one of these two killed: the net cannot live without it and
              ends by itself, whole
  server      cloonix-main-server killed: every process, mount and namespace
              goes with it
  all         every program of the net killed at once: the containers they
              leave are gone once the net has started again

The daemons of that net log in a socket of the test: in the syslog these lines
are those of a true loss.
"""
import resource
import signal
import tempfile
from sublib import *
from sub_net_stop import cloonix, free_net

A, B, P = "tisubLa", "tisubLb", "tisubLp"
DIR = "tisub_lost_cnt"
X = None
SAID = []


def log_here(where):
    """the log of the net started from now on, kept in SAID"""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    sock.bind(os.path.join(where, "log"))
    os.environ["CLOONIX_LOG_SOCKET"] = os.path.join(where, "log")

    def reader():
        while True:
            SAID.append(sock.recv(65536).decode(errors="replace").strip())
    threading.Thread(target=reader, daemon=True).start()


def programs(what="", net=None):
    """the pids of the programs of the net, but its containers"""
    net = net or X
    return [p for p in pgrep("cloonix-%s.* %s( |$)|cloonix-%s.*/%s[/ ]" % (
        what, net, what, net)) if "python3" not in cmdline(p)]


def killed(what):
    pids = programs(what)
    if not pids:
        raise Fail("no program %s of %s runs" % (what, X))
    show("sudo kill -9 %s   (%s)" % (" ".join(map(str, pids)), what or "all"))
    sudo("kill", "-9", *map(str, pids), quiet=True)


def left():
    """what is on this machine of the net"""
    return ["process %d %s" % (p, cmdline(p)[:100]) for p in programs()] + \
        ["namespace " + n for n in ti.netns_list()
         if n.startswith("cloonix_%s_" % X) or n == "cloonix_" + X] + \
        ["mount " + line.split()[4] for line in open("/proc/self/mountinfo")
         if "/var/lib/cloonix/%s/" % X in line] + \
        ["cgroup " + g for g in glob.glob("/sys/fs/cgroup/cloonix_%s/*/"
                                          % X)]


def nothing_left(when, secs=15):
    end = time.time() + secs
    while left():
        if time.time() > end:
            raise Fail("%s, %d s later:\n  %s" % (when, secs,
                                                  "\n  ".join(left()[:12])))
        time.sleep(0.2)


def started():
    rc, said = cloonix("start", X)
    if rc:
        raise Fail("cloonix start %s: %s" % (X, said[-400:]))


def stopped():
    cloonix("stop", X)
    nothing_left("after cloonix stop %s" % X)


def soon(what, ok, secs=15):
    end = time.time() + secs
    while not ok():
        if time.time() > end:
            raise Fail("%s: not in %d s" % (what, secs))
        time.sleep(0.2)


def mine():
    """the file written in the persistent container, in bulk"""
    try:
        with open(os.path.join(BULK, DIR, "root/mine")) as f:
            return f.read().strip()
    except OSError as err:
        return str(err)


def image_of_its_own():
    """a copy of the image, its device nodes apart: only root copies them"""
    src, dst = os.path.join(BULK, CNT_ROOTFS), os.path.join(BULK, DIR)
    if not os.path.isdir(src):
        cnt_image_copy(dst)
        return
    show("cp -a %s %s" % (src, dst))
    shutil.rmtree(dst, ignore_errors=True)
    os.mkdir(dst)
    for d in os.listdir(src):
        if d in ("dev", "proc", "sys"):
            os.mkdir(os.path.join(dst, d))
        else:
            subprocess.run(["cp", "-a", os.path.join(src, d), dst])


def persistent():
    if not in_topo(P, X):
        must(cli("add", "cnt", P, "eth=1", "--persistent", DIR, net=X),
             "add a persistent container")
    must(cli("wait", P, net=X), "wait " + P)
    ssh(P, "echo mine > /root/mine", net=X)


# as a systemd does at its birth: to a cgroup of its own, in that of its cnt
MOVED = "cd /sys/fs/cgroup && mkdir init.scope && echo 1 > init.scope/cgroup.procs"


def t_suid_power():
    for n in (A, B):
        add_cnt(n, "v", net=X)
        must(cli("plug", n, "eth0", "tisubLl", net=X), "plug " + n)
    ssh(B, MOVED, net=X)
    persistent()
    wait_answer(A, X)
    wait_answer(B, X)
    killed("suid-power")
    must(cli("del", A, net=X), "del behind the kill")
    if in_topo(A, X):
        raise Fail("%s deleted is still in the topology" % A)
    soon("an add", lambda: cli("add", "cnt", A, "eth=1", CNT_ROOTFS,
                               net=X).returncode == 0)
    must(cli("plug", A, "eth0", "tisubLl", net=X), "plug " + A)
    wait_answer(A, X)
    for i, n in enumerate((A, B)):
        address(n, 0, "10.3.3.%d/24" % (i + 1), net=X)
    ping(A, "10.3.3.2", net=X)
    if not any("suid_power is lost, started again" in x for x in SAID):
        raise Fail("no KERR says that suid_power is lost")
    for n in (B, P):
        must(cli("del", n, net=X), "del %s, made before the kill" % n)
    if "tisubLb" in " ".join(left()):
        raise Fail("left of %s deleted: %s" % (B, left()))
    persistent()
    stopped()
    if mine() != "mine":
        raise Fail("the file of the persistent container is lost: " + mine())


# the first child that a program makes from now on, killed; as root
FIRST_CHILD = """
import os, sys, time
path = "/proc/%s/task/%s/children" % (sys.argv[1], sys.argv[1])
was, end = open(path).read().split(), time.time() + 20
print("ready", flush=True)
while time.time() < end:
    new = [p for p in open(path).read().split() if p not in was]
    if new:
        os.kill(int(new[0]), 9)
        print("killed", flush=True)
        break
"""


def t_unmade():
    started()
    add_cnt(B, "v", net=X)
    wait_answer(B, X)
    pid = [p for p in programs("suid-power") if "-air" not in cmdline(p)][0]
    if not os.path.exists("/proc/%d/task/%d/children" % (pid, pid)):
        raise Skip("this kernel does not tell the children of a process")
    show("the first child of suid_power, %d, killed by kill -9" % pid)
    p = subprocess.Popen(["sudo", "-n", sys.executable, "-c", FIRST_CHILD,
                          str(pid)], stdout=subprocess.PIPE, text=True)
    p.stdout.readline()
    must(cli("del", B, net=X), "del " + B)
    if p.communicate()[0].strip() != "killed":
        raise Skip("no child of suid_power seen")
    if not said("its child ended on signal 9"):
        raise Fail("no KERR says that the child was killed")
    if B in " ".join(left()):
        raise Fail("left of %s deleted: %s" % (B, [x for x in left()
                                                   if B in x]))


# the first child that has itself a child of the same program, killed
MAKER = """
import os, sys, time
path, end = "/proc/%s/task/%s/children", time.time() + 20
def under(pid):
    try:
        return open(path % (pid, pid)).read().split()
    except OSError:
        return []
was = under(sys.argv[1])
print("ready", flush=True)
while time.time() < end:
    for p in under(sys.argv[1]):
        for c in under(p) if p not in was else ():
            try:
                line = open("/proc/%s/cmdline" % c).read()
            except OSError:
                continue
            if line.split(chr(0))[0].endswith("cloonix-suid-power"):
                os.kill(int(p), 9)
                print("killed", flush=True)
                sys.exit()
"""


def t_maker():
    if not programs("main-server"):
        started()
    pid = [p for p in programs("suid-power") if "-air" not in cmdline(p)][0]
    p = subprocess.Popen(["sudo", "-n", sys.executable, "-c", MAKER,
                          str(pid)], stdout=subprocess.PIPE, text=True)
    p.stdout.readline()
    cli("add", "cnt", B, "eth=1", CNT_ROOTFS, net=X)
    if p.communicate()[0].strip() != "killed":
        raise Skip("no child that holds a user namespace seen")
    stopped()
    started()


def t_often():
    started()
    persistent()
    end = time.time() + 60
    while programs("main-server"):
        if time.time() > end:
            raise Fail("the net that cannot make a container goes on, its "
                       "suid_power killed for 60 s")
        if programs("suid-power"):
            killed("suid-power")
        time.sleep(0.3)
    if mine() != "mine":
        raise Fail("the file of the persistent container is lost: " + mine())
    started()
    if any(P in x for x in left()):
        raise Fail("still there once started again: %s" % left())
    stopped()


def t_doorways():
    started()
    add_cnt(A, "v", net=X)
    wait_answer(A, X)
    killed("doorways")
    soon("an ssh", lambda: ti.answers(A, X))
    must(cli("add", "nat", "tisubLn", net=X), "add nat")


def t_gui():
    port = cfg_value(X, "cloonix_web")
    killed("gui-server")
    soon("the page of the canvas", lambda: ti.web_status(
        port, X, cfg_value(X, "cloonix_passwd")) == "200")


def said(word):
    return any(word in x for x in SAID)


def t_no_process():
    pid = min(programs("main-server"))
    soft, hard = resource.prlimit(pid, resource.RLIMIT_NPROC)
    show("prlimit --pid %d --nproc=1:" % pid)
    resource.prlimit(pid, resource.RLIMIT_NPROC, (1, hard))
    killed("gui-server")
    soon("a KERR that no process is left",
         lambda: said("no process for gui_server"))
    must(cli("add", "tap", "tisubLt", net=X), "add tap")
    must(cli("del", "tisubLt", net=X), "del tap")
    show("prlimit --pid %d --nproc=%d:" % (pid, soft))
    resource.prlimit(pid, resource.RLIMIT_NPROC, (soft, hard))
    port = cfg_value(X, "cloonix_web")
    soon("the page of the canvas", lambda: ti.web_status(
        port, X, cfg_value(X, "cloonix_passwd")) == "200")


def t_air():
    before = programs("suid-power-air")
    killed("suid-power-air")
    soon("another process of the radios", lambda: programs(
        "suid-power-air") and programs("suid-power-air") != before)
    if not said("the process of the medium ended"):
        raise Fail("no KERR says that the process of the radios ended")
    must(cli("del", A, net=X), "del %s, made before the kill" % A)
    add_cnt(A, "s", net=X)
    wait_answer(A, X)


def new_snf(before):
    return [p for p in programs("snf") if p not in before]


def t_items():
    must(cli("add", "a2b", "tisubLx", net=X), "add a2b")
    must(cli("cnf", A, "eth0", "sniff=on", net=X), "sniff " + A)
    snf = programs("snf")
    for what, name, kind in (("nat", "tisubLn", "nat"),
                             ("a2b", "tisubLx", "a2b")):
        soon("the process of " + name, lambda: programs(what))
        killed(what)
        soon("%s, its process killed, out of the net" % name,
             lambda: not in_topo(name, X))
        if not said("%s %s: its channel closed" % (kind, name)):
            raise Fail("no KERR says that the process of %s ended" % name)
        soon("%s added again" % name, lambda: cli("add", kind, name, net=X)
             .returncode == 0)
    killed("snf")
    soon("another capture of %s eth0" % A, lambda: new_snf(snf))
    if not said("the snf of %s 0 on" % A):
        raise Fail("no KERR says that the capture of %s ended" % A)


def t_frozen():
    port = cfg_value(X, "cloonix_web")
    snf, gui = programs("snf"), programs("gui-server")
    show("sudo kill -STOP %s" % " ".join(map(str, snf + gui)))
    sudo("kill", "-STOP", *map(str, snf + gui), quiet=True)
    soon("another capture, the one before says nothing",
         lambda: new_snf(snf), 60)
    soon("the page of the canvas, its server says nothing",
         lambda: ti.web_status(port, X, cfg_value(X, "cloonix_passwd"))
         == "200", 60)
    must(cli("cnf", A, "eth0", "sniff=off", net=X), "sniff off " + A)
    soon("no capture", lambda: not programs("snf"))


def t_lan():
    ends_with("lan")


def t_proxymous():
    ends_with("proxymous")


def ends_with(what):
    started()
    persistent()
    killed(what)
    nothing_left("cloonix-%s killed" % what, 45)
    if mine() != "mine":
        raise Fail("the file of the persistent container is lost: " + mine())


def t_silent():
    # beside a clone of it at work
    pid = min(programs("main-server"))
    show("kill -STOP %d; sleep 23; kill -CONT %d" % (pid, pid))
    os.kill(pid, signal.SIGSTOP)
    time.sleep(23)
    os.kill(pid, signal.SIGCONT)
    must(cli("plug", "tisubLn", "tisubLm", net=X), "plug nat")
    for n in (A, "tisubLn"):
        if not in_topo(n, X):
            raise Fail("%s is gone with the silence of the server" % n)
    wait_answer(A, X)
    # what would stop for the silence does so within a second
    time.sleep(2)
    must(cli("unplug", "tisubLn", net=X), "unplug nat")


def t_server():
    add_cnt(B, "v", net=X)
    must(cli("add", "tap", "tisubLt", net=X), "add tap")
    killed("main-server")
    nothing_left("cloonix-main-server killed", 30)
    if os.path.exists("/sys/class/net/tisubLt"):
        raise Fail("the tap tisubLt is still on the host")


def t_all():
    started()
    persistent()
    add_cnt(B, "v", net=X)
    killed("")
    started()
    if any(n in x for x in left() for n in (B, P)):
        raise Fail("still there once started again: %s" % left())
    add_cnt(B, "v", net=X)
    wait_answer(B, X)
    stopped()
    if mine() != "mine":
        raise Fail("the file of the persistent container is lost: " + mine())


def daemon_lost():
    global X
    need_bulk()
    if TOY:
        raise Skip("a toy is one net, started by its own command")
    if not sudo_ok():
        raise Skip("no passwordless sudo to kill what runs as root")
    X = free_net()
    image_of_its_own()
    with tempfile.TemporaryDirectory() as where:
        log_here(where)
        try:
            started()
            steps(t_suid_power, t_unmade, t_maker, t_often, t_doorways, t_gui,
                  t_no_process, t_air, t_items, t_frozen, t_silent, t_server,
                  t_lan, t_proxymous, t_all)
        except Fail:
            print("      the last lines of the log of %s:" % X)
            for line in [x for x in SAID if " TRACE " not in x][-30:]:
                print("        " + line[:300])
            raise
        finally:
            if programs():
                cloonix("stop", X)
            del os.environ["CLOONIX_LOG_SOCKET"]
            shutil.rmtree(os.path.join(BULK, DIR), ignore_errors=True)


if __name__ == "__main__":
    run("a daemon lost", daemon_lost)
