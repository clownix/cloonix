#!/usr/bin/env python3
"""phy - a real interface brought into a net: absorb, and macvlan.

    ./phy.py [net]              the net defaults to nemo

A phy is a physical interface of the machine running the net, taken into
cloonix_<net>: absorb takes it from that machine, macvlan leaves it there
and makes an instance with a mac of its own. To play both without touching
the cables of this host, each runs inside a kvm with a cloonix of its own,
the two kvm on one lan of the outer net::

  outer net (nemo)
  .------------------------------------------------------------------.
  |                                                                  |
  |  kvm mcv  2.2.2.1 on eth0            kvm abs  eth0 taken away    |
  |  .-------------------------.         .------------------------.  |
  |  | inner net fido          |         | inner net mito         |  |
  |  |  c1 -- lanm -- eth0_1 --+- eth0 --- lan1 --- eth0 -+-- eth0_0 -- lana -- c2
  |  |  .2       (macvlan)     |         |          (absorb)       |  .3
  |  '-------------------------'         '------------------------'  |
  '------------------------------------------------------------------'

  ACT 1  two kvm on one lan, both python_trixie.qcow2 (trixie plus python3,
         for the client): mcv, which macvlans its eth0, and abs, which
         absorbs it
  ACT 2  the cloonix tree of this host and the container image trixie
         copied into both and installed; a net started in each, fido in mcv,
         mito in abs, both with cloonix_ip 127.0.0.1, so the server needs no
         address on an eth0 about to go
  ACT 3  in mcv: 2.2.2.1/24 on eth0, then "add phy eth0 --macvlan" makes
         eth0_1, on lanm with the container c1 at 2.2.2.2/24
  ACT 4  in abs: "add phy eth0" makes eth0_0, and ifconfig shows eth0 gone
         from the kvm; the container c2 at 2.2.2.3/24 is on lana with it
  ACT 5  the pings: c2 to 2.2.2.1 and 2.2.2.2 across the outer lan, c1 to
         c2, and mcv itself, 2.2.2.1 on eth0, to c1 on the macvlan of that
         same eth0

Every inner command is a "cloonix cli nemo ssh <kvm>" carrying a "cloonix
cli fido ..." or "cloonix cli mito ...", printed as one line to paste on
this host. cloonix is installed on this host, in /usr/libexec/cloonix, and
python_trixie.qcow2 is built by vm_create/cnt_kvm_demo/kvm_python_trixie.sh.

Image: python_trixie.qcow2, trixie
Size:  2 kvm, 1 lan, and inside each kvm a cloonix with 1 cnt, 1 phy, 1 lan

THE PACKET TO CATCH
-------------------
  The icmp of c2, whose eth0 is in a container of the net mito, seen on
  the OUTER lan: two hops of virtualisation below, nothing but a frame on
  the eth0 of the kvm, which the net mito took away from it:

    cloonix cli nemo cnf abs eth0 sniff=on
    cloonix cli nemo sniff abs eth0 --bytes icmp

  And the two macs of mcv on the same lan, its eth0 and the macvlan eth0_1
  of c1, each answering arp for its own address:

    cloonix cli nemo sniff mcv eth0 --dump arp

ON YOUR OWN
-----------
  The kernel rule the last ping shows: a macvlan in bridge mode talks to
  the wire and to the other macvlans of its parent, never to the parent's
  own address. Inside mcv, with the two inner nets left up:

    cloonix cli fido ssh c1 'ping -c 5 2.2.2.3'      the wire: answers
    ping -c 5 2.2.2.2                                 the parent: does not
"""
import os
import subprocess
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    CLOONIX, NET, erase_net, failed, guarded, hold, need_image, run, show,
    step, story, unavailable, wait_answer, wait_said, words_of)

# what is packed of the cloonix of this host, to run it inside the kvm
TREE = ["usr/libexec/cloonix", "usr/bin/cloonix", "usr/share/cloonix/cert"]
# installed by a package, its config is there
if os.path.isdir("/etc/cloonix"):
    TREE.append("etc/cloonix")


def scp_live(line):
    """A scp of a big file, its progress on the screen, not captured."""
    show(line)
    if subprocess.run(CLOONIX + words_of(line)[1:],
                      stdin=subprocess.DEVNULL).returncode:
        sys.exit("refused: %s" % line)


def main():
    # ACT 0 what must be there before anything is created
    story(f">>> phy.py {NET} (on the host, outside the toy)")
    r = run(f"cloonix cli {NET} dump commands", check=False)
    if r.returncode:
        unavailable("the net %s does not answer:\n  %s\n  start it:\ncloonix start %s"
                    % (NET, (r.stderr + r.stdout).strip(), NET))
    # the inner nets, fido in mcv and mito in abs, both at 127.0.0.1 in
    # cloonix_config.py
    if NET in ("fido", "mito"):
        sys.exit(f"the outer net cannot be {NET}: that name is an inner net here")
    for d in ("/usr/libexec/cloonix/cloonfs/lib64", "/usr/bin/cloonix",
              "/usr/share/cloonix/cert"):
        if not os.path.exists(d):
            unavailable("%s is not here: this demo copies the cloonix of this host\n"
                        "  into the kvm. It must be the one of the site, bundle or\n"
                        "  package: compiled by a distro, it needs the libraries of it" % d)
    # the kvm image of the outer net; the container image of the inner ones,
    # taken from the bulk of this host
    need_image("python_trixie.qcow2")
    need_image("trixie")
    bulk_tgz = "/var/lib/cloonix/bulk/trixie.tar.gz"
    bulk_dir = "/var/lib/cloonix/bulk/trixie"
    if not (os.path.isfile(bulk_tgz) or os.path.isdir(bulk_dir)):
        unavailable("""no container image trixie in /var/lib/cloonix/bulk: the inner nets need it.
  fetch it:
cloonix get trixie
  or build it:
cd vm_create/cnt_kvm && ./cnt_trixie.sh""")

    # ACT 1 the two kvm and their lan
    step("ACT 1  two kvm on lan1: mcv (macvlan) and abs (absorb)")
    erase_net()
    run(f"""
cloonix cli {NET} cnf mcv x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf abs x=250 y=0
cloonix cli {NET} cnf mcv eth0 angle=90
cloonix cli {NET} cnf abs eth0 angle=270
""")
    run(f"""
cloonix cli {NET} add kvm mcv ram=4000 cpu=2 eth=1 python_trixie.qcow2
cloonix cli {NET} add kvm abs ram=4000 cpu=2 eth=1 python_trixie.qcow2
cloonix cli {NET} plug mcv eth0 lan1
cloonix cli {NET} plug abs eth0 lan1
""")
    wait_answer("mcv", 180)
    wait_answer("abs", 180)

    # ACT 2 the cloonix of this host and the image into both, a net in each
    step("ACT 2  packing %s of this host" % ", ".join("/" + t for t in TREE))
    # tar keeps the suid bit of cloonix-suid-power; scp -r would not, and a tree
    # of thousands of files travels faster as one
    cmd = ["tar", "czf", "/tmp/cloonix_tree.tar.gz", "-C", "/", "--warning=no-file-changed"]
    cmd += TREE + ["usr/bin/" + f for f in os.listdir("/usr/bin")
                   if f.startswith("cloonix_") and f.endswith(".py")]
    print("tar " + " ".join(cmd[1:]))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit("tar of the cloonix tree failed:\n  %s" % r.stderr.strip())
    story("      %d MB" % (os.path.getsize("/tmp/cloonix_tree.tar.gz") // (1024 * 1024)))

    if os.path.isfile(bulk_tgz):
        bulk_send = bulk_tgz
    else:
        # packed from inside a container running the image: in bulk the files
        # belong to subuids
        step("packing %s from inside a container running it" % bulk_dir)
        run(f"cloonix cli {NET} add cnt packer eth=1 trixie")
        wait_answer("packer", 180)
        run(f"""
cloonix cli {NET} ssh packer "tar czf /tmp/bulk.tar.gz --one-file-system --warning=no-file-changed --exclude=./tmp/bulk.tar.gz --exclude=./cloonixmnt -C / ."
cloonix cli {NET} scp packer:/tmp/bulk.tar.gz /tmp/trixie.tar.gz
cloonix cli {NET} del packer
""", hang=900)
        bulk_send = "/tmp/trixie.tar.gz"
        story("      %d MB" % (os.path.getsize("/tmp/trixie.tar.gz") // (1024 * 1024)))

    step("copying both into mcv, installing, starting the net fido")
    scp_live(f"cloonix cli {NET} scp /tmp/cloonix_tree.tar.gz mcv:/tmp/cloonix_tree.tar.gz")
    scp_live(f"cloonix cli {NET} scp {bulk_send} mcv:/tmp/trixie.tar.gz")
    # the tar.gz is the image: the inner server extracts it on first use; the
    # inner net is run by a user, as on a host: a net run by root has no
    # container; the server daemonizes itself, its first words in a file
    run(f"""
cloonix cli {NET} ssh mcv "tar xzpf /tmp/cloonix_tree.tar.gz -C /"
cloonix cli {NET} ssh mcv "chmod u+s /usr/libexec/cloonix/cloonfs/bin/cloonix-suid-power"
cloonix cli {NET} ssh mcv "mkdir -p /var/lib/cloonix/bulk && chmod 1777 /var/lib/cloonix && chmod 777 /var/lib/cloonix/bulk"
cloonix cli {NET} ssh mcv "mv /tmp/trixie.tar.gz /var/lib/cloonix/bulk/trixie.tar.gz"
cloonix cli {NET} ssh mcv "id cloonuser >/dev/null 2>&1 || useradd -m cloonuser"
cloonix cli {NET} ssh mcv "runuser -u cloonuser -- sh -c 'cloonix start fido > /tmp/net_fido.log 2>&1 < /dev/null'"
""", hang=900)
    found, _ = wait_said(f"cloonix cli {NET} ssh mcv 'cloonix cli fido dump commands >/dev/null && echo answers'", "answers", 60)
    if not found:
        sys.exit("the inner net fido never answered inside mcv:\n%s"
                 % run(f'cloonix cli {NET} ssh mcv "cat /tmp/net_fido.log"', check=False).stdout)
    story("      the inner net fido answers inside mcv")

    step("copying both into abs, installing, starting the net mito")
    scp_live(f"cloonix cli {NET} scp /tmp/cloonix_tree.tar.gz abs:/tmp/cloonix_tree.tar.gz")
    scp_live(f"cloonix cli {NET} scp {bulk_send} abs:/tmp/trixie.tar.gz")
    run(f"""
cloonix cli {NET} ssh abs "tar xzpf /tmp/cloonix_tree.tar.gz -C /"
cloonix cli {NET} ssh abs "chmod u+s /usr/libexec/cloonix/cloonfs/bin/cloonix-suid-power"
cloonix cli {NET} ssh abs "mkdir -p /var/lib/cloonix/bulk && chmod 1777 /var/lib/cloonix && chmod 777 /var/lib/cloonix/bulk"
cloonix cli {NET} ssh abs "mv /tmp/trixie.tar.gz /var/lib/cloonix/bulk/trixie.tar.gz"
cloonix cli {NET} ssh abs "id cloonuser >/dev/null 2>&1 || useradd -m cloonuser"
cloonix cli {NET} ssh abs "runuser -u cloonuser -- sh -c 'cloonix start mito > /tmp/net_mito.log 2>&1 < /dev/null'"
""", hang=900)
    found, _ = wait_said(f"cloonix cli {NET} ssh abs 'cloonix cli mito dump commands >/dev/null && echo answers'", "answers", 60)
    if not found:
        sys.exit("the inner net mito never answered inside abs:\n%s"
                 % run(f'cloonix cli {NET} ssh abs "cat /tmp/net_mito.log"', check=False).stdout)
    story("      the inner net mito answers inside abs")

    # ACT 3 mcv: the address on eth0, the macvlan, the container beside it
    step("ACT 3  in mcv: 2.2.2.1 on eth0, then a macvlan of eth0 for the net fido")
    # eth0_1, the name cloonix gives the phy, on lanm with the container c1
    run(f"""
cloonix cli {NET} ssh mcv "ip addr add 2.2.2.1/24 dev eth0"
cloonix cli {NET} ssh mcv "ip link set eth0 up"
cloonix cli {NET} ssh mcv 'cloonix cli fido add phy eth0 --macvlan'
cloonix cli {NET} ssh mcv 'cloonix cli fido add cnt c1 eth=1 trixie'
cloonix cli {NET} ssh mcv 'cloonix cli fido plug eth0_1 lanm'
cloonix cli {NET} ssh mcv 'cloonix cli fido plug c1 eth0 lanm'
""", hang=900)
    found, _ = wait_said(f"""cloonix cli {NET} ssh mcv 'cloonix --wait 3 cli fido ssh c1 "echo yes"'""", "yes", 90)
    if not found:
        sys.exit("c1 inside mcv does not answer")
    run(f"""
cloonix cli {NET} ssh mcv 'cloonix cli fido ssh c1 "ip addr add 2.2.2.2/24 dev eth0"'
cloonix cli {NET} ssh mcv 'cloonix cli fido ssh c1 "ip link set eth0 up"'
""")
    r = run(f'cloonix cli {NET} ssh mcv "ip -brief link show"')
    story("      the interfaces of mcv: eth0 is still there, the macvlan "
      "instance went into cloonix_fido")
    for line in r.stdout.strip().split("\n"):
        story("        " + line)

    # ACT 4 abs: eth0 absorbed, gone from the kvm, the container behind it
    step("ACT 4  in abs: eth0 absorbed by the net mito")
    r = run(f"cloonix cli {NET} ssh abs \"ifconfig -a | grep -o '^[a-z0-9_]*'\"")
    story("      ifconfig before: " + " ".join(r.stdout.split()))
    run(f"cloonix cli {NET} ssh abs 'cloonix cli mito add phy eth0'")
    r = run(f"cloonix cli {NET} ssh abs \"ifconfig -a | grep -o '^[a-z0-9_]*'\"")
    story("      ifconfig after:  " + " ".join(r.stdout.split()))
    if "eth0" in r.stdout.split():
        failed("eth0 is still in abs: absorb did not take it")
    else:
        story("      eth0 has left the kvm; it is eth0_0 in the namespace cloonix_mito")
    run(f"""
cloonix cli {NET} ssh abs 'cloonix cli mito add cnt c2 eth=1 trixie'
cloonix cli {NET} ssh abs 'cloonix cli mito plug eth0_0 lana'
cloonix cli {NET} ssh abs 'cloonix cli mito plug c2 eth0 lana'
""", hang=900)
    found, _ = wait_said(f"""cloonix cli {NET} ssh abs 'cloonix --wait 3 cli mito ssh c2 "echo yes"'""", "yes", 90)
    if not found:
        failed("c2 inside abs does not answer")
    run(f"""
cloonix cli {NET} ssh abs 'cloonix cli mito ssh c2 "ip addr add 2.2.2.3/24 dev eth0"'
cloonix cli {NET} ssh abs 'cloonix cli mito ssh c2 "ip link set eth0 up"'
""")

    # ACT 5 the pings
    step("ACT 5  who reaches whom")


    def said(who, target, out):
        """The last lines of five pings, on the screen and kept there a moment."""
        ok = " 0% packet loss" in out
        story()
        story("      %s -> %s: %s" % (who, target, "answers" if ok else "no reply"))
        for line in out.strip().split("\n"):
            story("        " + line)
        hold(3)
        return ok


    ok1 = said("c2 (2.2.2.3)", "2.2.2.1", run(f"""
cloonix cli {NET} ssh abs 'cloonix cli mito ssh c2 "ping -c 5 -W 3 2.2.2.1 2>&1 | tail -3"'
""", check=False).stdout)
    ok2 = said("c2 (2.2.2.3)", "2.2.2.2", run(f"""
cloonix cli {NET} ssh abs 'cloonix cli mito ssh c2 "ping -c 5 -W 3 2.2.2.2 2>&1 | tail -3"'
""", check=False).stdout)
    ok3 = said("c1 (2.2.2.2)", "2.2.2.3", run(f"""
cloonix cli {NET} ssh mcv 'cloonix cli fido ssh c1 "ping -c 5 -W 3 2.2.2.3 2>&1 | tail -3"'
""", check=False).stdout)
    said("mcv eth0 (2.2.2.1)", "2.2.2.2", run(f"""
cloonix cli {NET} ssh mcv "ping -c 5 -W 3 2.2.2.2 2>&1 | tail -3"
""", check=False).stdout)
    story()
    story("""    c2 sits in a container two levels down and its frames leave abs on
    the eth0 that abs no longer has: the absorbed interface is the
    container's wire. They reach the eth0 of mcv, which kept its
    address, and the macvlan instance of that same eth0, which has a
    mac of its own on the lan and belongs to c1.

    The last line is the kernel's macvlan rule, not a fault: a macvlan
    in bridge mode exchanges frames with the wire and with the other
    macvlans of its parent, never with the parent's own stack. mcv and
    c1 share a cable and cannot talk; the wire, and every other machine
    on it, reaches both.""")
    if not (ok1 and ok2 and ok3):
        failed("\na ping across the outer lan failed, the network is left up")
    story("\nthe two inner nets are left up. To look at them:")
    story(f"cloonix cli {NET} ssh mcv 'cloonix cli fido dump topo'")
    story(f"cloonix cli {NET} ssh abs 'ip netns exec cloonix_mito ip link'")


guarded(main, ["mcv", "abs", "packer", "c1", "c2"])
