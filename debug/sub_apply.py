#!/usr/bin/env python3
"""sub_apply - a lab as a file, cloonix_apply.py, on a net that runs: two
offices joined by two routers and a slow line, in lab.yml, a directory beside
it for the files of r1.

  apply    the net is the file: its tests pass, the ping has the delay of the
           line, the files are in the machine before its run
  twice    the second time nothing is done and nothing restarts
  dry      a changed file: the lines are said, the net is as before
  change   the delay gone, a machine more, the files of r1 changed: r1 alone
           is made again
  hand     a cable moved, one cut, an address replaced, a setting added by
           hand: each put back, no machine made again
  only     an item the file has not is left and told, then deleted
  dump     dump lab, the files of r1 with it: all deleted, made again from
           what was written, the same tests pass
  by_hand  what was typed under /etc of the machines goes with it, its users
           and what is too big left there, said; no machine made again by it
  leaving  a machine deleted while dump lab reads the net: the lab all the
           same, as the Undo of the canvas wants it
  packed   the same in one file, dump lab x.tar.gz then apply x.tar.gz --test,
           and from a dump to an apply by a pipe
  refused  a mistake in the file: exit 2, its line, the net as before; a run
           that fails: exit 1, and the same line goes on once it is right
  tests    a test that does not hold: exit 1
  clab     a file of containerlab, its eth1, its exec
  kvm      a machine of qcow2 between two cnt
"""
import os
import subprocess
import tarfile
import tempfile
import threading
from sublib import *

PC, R1, R2, SRV, MORE = ("tisubApP", "tisubApR", "tisubApS", "tisubApV",
                         "tisubApM")
WAN, NAT, TAP, L1, L2 = ("tisubApw", "tisubApn", "tisubApt", "tisubAp1",
                         "tisubAp2")
ALL = (PC, R1, R2, SRV, MORE, WAN, NAT, TAP)
HERE = tempfile.mkdtemp(prefix="tisub_apply_")
LAB = os.path.join(HERE, "lab.yml")
TEXT = """\
name: two offices
defaults:
    image: %(image)s
nodes:
    %(PC)s:
    %(R1)s:
        run: [sysctl -qw net.ipv4.ip_forward=1, sh /etc/lab_routes]
    %(R2)s:
        run:
        - sysctl -qw net.ipv4.ip_forward=1
        - ip route add 10.41.1.0/24 via 10.41.0.1
    %(SRV)s:
links:
    %(L1)s: [%(PC)s 10.41.1.10/24 gw 10.41.1.1, %(R1)s 10.41.1.1/24]
    %(WAN)s: [%(R1)s 10.41.0.1/30, %(R2)s 10.41.0.2/30, delay=30]
    %(L2)s: [%(R2)s 10.41.2.1/24, %(SRV)s 10.41.2.10/24 gw 10.41.2.1, %(NAT)s]
items:
    %(NAT)s: nat
tests:
    - %(PC)s ping -c 1 -W 1 10.41.2.10 within 20
    - %(R1)s cat /etc/lab_routes says "via 10.41.0.2"
""" % dict(globals(), image=CNT_ROOTFS)
ROUTES = "# the file of r1\nip route add 10.41.2.0/24 via 10.41.0.2\n"


def write(text=TEXT, routes=ROUTES):
    os.makedirs(os.path.join(HERE, R1, "etc"), exist_ok=True)
    with open(os.path.join(HERE, R1, "etc", "lab_routes"), "w") as f:
        f.write(routes)
    with open(LAB, "w") as f:
        f.write(text)


def said(r):
    return " ".join((r.stdout + r.stderr).split())


def apply(*flags, path=LAB, rc=0, has=(), hasnt=()):
    """The lines of one apply, its exit and words of what it says."""
    r = cli("apply", path, *flags, ack=300)
    got = said(r)
    miss = [w for w in has if w not in got]
    more = [w for w in hasnt if w in got]
    if r.returncode != rc or miss or more:
        raise Fail("apply %s: exit %d, %d wanted; not said: %s; said and not "
                   "wanted: %s\n%s" % (" ".join(flags), r.returncode, rc,
                                       miss, more, r.stdout + r.stderr))
    return r.stdout


def tests(path=LAB, rc=0):
    r = cli("test", path)
    if r.returncode != rc:
        raise Fail("test %s: exit %d, %d wanted\n%s"
                   % (path, r.returncode, rc, r.stdout + r.stderr))


def ages(*names):
    """What a container made again has not kept: the start of its pid 1."""
    return dict((n, ssh(n, "cut -d' ' -f22 /proc/1/stat", quiet=True).strip())
                for n in names)


def rtt():
    """The shortest of three pings from an office to the other, in ms."""
    out = ssh(PC, "ping -c 3 -i 0.2 10.41.2.10")
    found = re.findall(r"time=([\d.]+)", out)
    if len(found) != 3:
        raise Fail("three answers wanted: %s" % out)
    return min(map(float, found))


def t_apply():
    write()
    apply(has=["# two offices", "add cnt %s eth=2" % R1,
               "scp -r", "cnf %s A2B delay=30" % WAN, "is the file"])
    tests()
    if not 58 < rtt() < 90:
        raise Fail("60 ms there and back wanted, %.1f measured" % rtt())
    if "10.41.2.0/24 via 10.41.0.2" not in ssh(R1, "ip route"):
        raise Fail("the run of %s has not read its file" % R1)


def t_twice():
    before = ages(PC, R1, R2, SRV)
    out = apply(has=["nothing to do"])
    if "cloonix cli" in out:
        raise Fail("applied again, something is done:\n%s" % out)
    if ages(PC, R1, R2, SRV) != before:
        raise Fail("a machine was made again by a file not changed")


def t_dry():
    before = dump_list()
    write(TEXT.replace("delay=30", "delay=50 rate=1250"))
    apply("--dry", has=["cnf %s B2A delay=50" % WAN, "rate=1250",
                        "nothing done"], hasnt=["add cnt"])
    if dump_list() != before:
        raise Fail("--dry has changed the net")
    write()


def t_change():
    before = ages(PC, R2, SRV)
    old = ages(R1)
    write(TEXT.replace(", delay=30", ", delay=0").replace(
        "%s 10.41.1.1/24]" % R1, "%s 10.41.1.1/24, %s 10.41.1.11/24 gw "
        "10.41.1.1]" % (R1, MORE)).replace("    %s:\nlinks" % SRV,
                                           "    %s:\n    %s:\nlinks"
                                           % (SRV, MORE)),
          ROUTES + "echo changed > /tmp/routes_said\n")
    apply(has=["%s is made again: its files or its run have changed" % R1,
               "add cnt %s" % MORE, "delay=0"], hasnt=["del %s" % PC])
    tests()
    ping(MORE, "10.41.2.10", 2)
    if rtt() > 25:
        raise Fail("the delay is still there: %.1f ms" % rtt())
    if ages(PC, R2, SRV) != before:
        raise Fail("a machine the change does not touch was made again")
    if ages(R1) == old:
        raise Fail("%s, its file changed, was not made again" % R1)
    if "changed" not in ssh(R1, "cat /tmp/routes_said"):
        raise Fail("the new file of %s was not run" % R1)
    write(TEXT.replace(", delay=30", ""))
    apply(has=["del %s" % WAN])
    tests()
    write()
    apply("--only", has=["unplug %s eth1" % R1, "add a2b %s" % WAN,
                         "del %s" % MORE, "is the file"])
    if in_topo(MORE):
        raise Fail("--only has left %s" % MORE)
    tests()


def t_hand():
    before = ages(PC, R1, R2, SRV)
    must(cli("plug", PC, "eth0", L2), "plug")
    must(cli("cnf", SRV, "eth0", "link=down"), "link=down")
    must(cli("cnf", SRV, "eth0", "ip=10.41.2.99/24"), "ip=")
    must(cli("cnf", WAN, "A2B", "loss=100"), "loss=")
    apply(has=["plug %s eth0 %s" % (PC, L1), "cnf %s eth0 link=up" % SRV,
               "ip=10.41.2.10/24", "cnf %s A2B loss=0" % WAN],
          hasnt=["made again", "add cnt"])
    tests()
    if ages(PC, R1, R2, SRV) != before:
        raise Fail("a machine was made again to put a cable back")


def t_only():
    must(cli("add", "tap", TAP), "add tap")
    apply(has=["left as they are: %s" % TAP], hasnt=["del "])
    if not in_topo(TAP):
        raise Fail("an item the file has not was deleted")
    apply("--only", has=["del %s" % TAP])
    if in_topo(TAP):
        raise Fail("--only has left %s" % TAP)


def t_dump():
    again = os.path.join(HERE, "again", "lab.yml")
    ssh(R1, "echo '# seen' >> /etc/lab_routes")
    must(cli("dump", "lab", again), "dump lab")
    with open(again) as f:
        text = f.read()
    for one in (r"%s: \[.*10.41.0.1/30.* delay=30\]" % WAN, "%s: nat" % NAT,
                "gw 10.41.1.1"):
        if not re.search(one, text):
            raise Fail("dump lab has no line %s:\n%s" % (one, text))
    with open(os.path.join(HERE, "again", R1, "etc", "lab_routes")) as f:
        if "# seen" not in f.read():
            raise Fail("the file of %s is not as it is in it" % R1)
    clean(*ALL)
    apply(path=again, has=["is the file"])
    if "# seen" not in ssh(R1, "cat /etc/lab_routes"):
        raise Fail("%s made again has not its files" % R1)
    ping(PC, "10.41.2.10", 20)
    apply(path=again, has=["nothing to do"])
    r = cli("dump", "lab", again)
    if r.returncode != 2:
        raise Fail("dump lab has written over a file: exit %d" % r.returncode)
    apply(has=["is made again"])


def t_by_hand():
    """What was typed in the machines comes back: a file of /etc of one that
    apply gave none, one more in r1; not its users, not one too big."""
    back()
    r = cli("dump", "lab", os.path.join(HERE, "none", "lab.yml"))
    must(r, "dump lab")
    if "changed by hand" in r.stderr:
        raise Fail("nothing was typed, and dump lab says: " + r.stderr)
    ssh(PC, "mkdir -p /etc/x/y; echo mine > /etc/x/y/z.conf; echo >> "
            "/etc/passwd; head -c 300000 /dev/zero > /etc/big; touch "
            "/etc/x/.z.swp /etc/passwd-; chmod 755 /etc/x/y/z.conf")
    ssh(R1, "echo typed > /etc/typed.conf; echo '# more' >> /etc/lab_routes")
    kept = os.path.join(HERE, "kept", "lab.yml")
    r = cli("dump", "lab", kept)
    must(r, "dump lab")
    top = os.path.dirname(kept)
    got = sorted(os.path.relpath(os.path.join(d, f), top)
                 for d, _, files in os.walk(top) for f in files)
    want = sorted(["lab.yml", PC + "/etc/x/y/z.conf", R1 + "/etc/lab_routes",
                   R1 + "/etc/typed.conf"])
    if got != want or not os.access(os.path.join(top, PC, "etc/x/y/z.conf"),
                                    os.X_OK):
        raise Fail("dump lab has taken %s, %s wanted" % (got, want))
    for one in ("in %s, taken: /etc/x/y/z.conf" % PC, "its users: /etc/passwd",
                "or 256 KB: /etc/big", "in %s, taken: /etc/typed.conf" % R1):
        if one not in r.stderr:
            raise Fail("dump lab does not say %s: %s" % (one, r.stderr))
    # it is what the machines have: none is made again
    before = ages(PC, R1)
    apply(path=kept, has=["is the file"], hasnt=["made again"])
    apply(path=kept, has=["nothing to do"])
    if ages(PC, R1) != before:
        raise Fail("a machine was made again by the files that it had")
    clean(*ALL)
    apply(path=kept, has=["is the file"])
    if ssh(PC, "cat /etc/x/y/z.conf").strip() != "mine" or \
       "# more" not in ssh(R1, "cat /etc/lab_routes /etc/typed.conf"):
        raise Fail("what was typed has not come back")


def t_leaving():
    back()
    for i in range(12):
        must(cli("add", "cnt", MORE, "eth=1", CNT_ROOTFS), "add")
        wait_answer(MORE)
        gone = threading.Timer(0.008 * i, cli, ("del", MORE))
        gone.start()
        r = cli("dump", "lab", os.path.join(HERE, "leaving%d.tar.gz" % i))
        gone.join()
        must(r, "dump lab, %s deleted %d ms after" % (MORE, 8 * i))


def t_packed():
    path = os.path.join(HERE, "all.tar.gz")
    must(cli("dump", "lab", path), "dump lab all.tar.gz")
    with tarfile.open(path) as tar:
        names, owners = tar.getnames(), {m.uname for m in tar}
    for one in ("lab.yml", "%s/etc/lab_routes" % R1):
        if "%s/%s" % (NET, one) not in names:
            raise Fail("no %s in the tar of dump lab: %s" % (one, names))
    if owners != {""}:
        raise Fail("the name of the user is in the tar: %s" % owners)
    clean(*ALL)
    apply("--test", path=path, has=["is the file"], hasnt=["cd /tmp"])
    ping(PC, "10.41.2.10", 5)
    net = "%s cli %s" % (os.environ.get("CLOONIX_CLIENT", "cloonix"), NET)
    line = "%s dump lab - | %s apply -" % (net, net)
    show(line)
    r = subprocess.run(["sh", "-c", line], capture_output=True, text=True)
    if r.returncode or "nothing to do" not in r.stdout:
        raise Fail("%s: exit %d\n%s" % (line, r.returncode,
                                        r.stdout + r.stderr))
    write()
    apply("--test", has=["ok 1 ", "ok 2 "])


def t_refused():
    before = dump_list()
    write(TEXT.replace("[%s 10.41.2.1/24" % R2, "[tisubApX 10.41.2.1/24"))
    apply(rc=2, has=["lab.yml:16: tisubApX is no node", "nothing done, 1 "
                     "mistake"])
    if dump_list() != before:
        raise Fail("a file with a mistake has changed the net")
    write(routes="echo what it said; exit 3\n")
    apply(rc=1, has=["the run of %s has ended by exit 3" % R1, "what it said",
                     "not finished: %s" % R1])
    write()
    apply(has=["is the file"])
    tests()


def t_tests():
    write(TEXT + "    - %s ping -c 1 -W 1 10.41.2.77\n" % PC)
    tests(rc=1)
    write()


def t_clab():
    path = os.path.join(HERE, "two.clab.yml")
    with open(path, "w") as f:
        f.write("""\
name: two
topology:
  kinds:
    linux: {image: %s}
  nodes:
    %s: {exec: [ip addr add 10.41.5.1/24 dev eth1]}
    %s: {kind: linux}
  links:
    - endpoints: ["%s:eth1", "%s:eth1"]
      ipv4: ["", 10.41.5.2/24]
""" % (CNT_ROOTFS, MORE, SRV, MORE, SRV))
    apply(path=path, has=["is the file", "%s is made again: eth=1" % SRV])
    ping(MORE, "10.41.5.2", 5)
    apply(path=path, has=["nothing to do"])


def t_dhcp():
    path = os.path.join(HERE, "dhcp.yml")
    with open(path, "w") as f:
        f.write("nodes: {%s: %s, %s: %s}\nitems: {%s: nat}\nlinks:\n  %s: [%s "
                "dhcp, %s dhcp, %s]\n" % (PC, CNT_ROOTFS, SRV, CNT_ROOTFS, NAT,
                                         L1, PC, SRV, NAT))
    apply("--only", path=path, has=["cnf %s eth0 ip=dhcp" % PC, "is the file"])
    got = {ssh(n, "ip -4 -o addr show dev eth0").split()[3]
           for n in (PC, SRV)}
    if got != {"10.117.0.10/24", "10.117.0.11/24"}:
        raise Fail("the addresses that the nat gave: %s" % got)
    ping(PC, "10.117.0.1", 5)
    apply(path=path, has=["nothing to do"])
    must(cli("cnf", PC, "eth0", "ip=10.117.0.50/24"), "ip=")
    apply(path=path, has=["cnf %s eth0 ip=dhcp" % PC],
          hasnt=["cnf %s eth0 ip=dhcp" % SRV, "made again"])


def t_kvm():
    need_kvm()
    clean(*ALL)
    with open(LAB, "w") as f:
        f.write("addresses: 10.42.0.0/16\nnodes:\n  %s: %s\n  %s: {kvm: %s, "
                "run: sysctl -qw net.ipv4.ip_forward=1}\n  %s: %s\nlinks:\n  "
                "%s: [%s, %s]\n  %s: [%s, %s]\ntests:\n  - %s ping -c 1 -W 1 "
                "10.42.1.2 within 20\n" % (
                    PC, CNT_ROOTFS, R1, KVM_ROOTFS, SRV, CNT_ROOTFS, L1, PC,
                    R1, L2, R1, SRV, PC))
    apply(has=["add kvm %s" % R1, "is the file"])
    tests()
    apply(has=["nothing to do"])


def back():
    """The net of the file, for the step after one that failed."""
    write()
    apply("--only")


def sub_apply():
    try:
        clean(*ALL)
        steps(t_apply, t_twice, t_dry, t_change, t_hand, t_only, t_dump,
              t_by_hand, t_leaving, t_packed, t_refused, t_tests, t_clab, t_dhcp,
              t_kvm, mend=back)
    finally:
        clean(*ALL)
        shutil.rmtree(HERE, ignore_errors=True)


if __name__ == "__main__":
    run("a lab as a file", sub_apply)
