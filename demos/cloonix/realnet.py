#!/usr/bin/env python3
"""realnet - the recipe "A guest on the real network", played inside a kvm.

    ./realnet.py [net]              the net defaults to nemo

The user book gives the recipe for a machine running cloonix, a station of
192.168.100.0/24: a guest of its net becomes another station of the segment
through a tap put into the kernel bridge holding the cable. Here the real
network is a lan of the outer net, so the recipe plays on any machine
without touching its cables::

  outer net (nemo)
  .-----------------------------------------------------------------.
  |                                                                 |
  |  kvm endu  192.168.100.175 (br0)         kvm station            |
  |  .------------------------------.        .---------------.      |
  |  | inner net endu               |        |               |      |
  |  |  cnt1 -- lan1 -- tap1 -- br0 -- eth0 --- lan1 --- eth0 |      |
  |  |  .153                        |        | .238          |      |
  |  '------------------------------'        '---------------'      |
  '-----------------------------------------------------------------'

  ACT 1  two kvm on one lan: endu (python_trixie.qcow2, trixie plus
         python3 for the client), which will run a cloonix of its own, and
         station (trixie.qcow2), left untouched at 192.168.100.238
  ACT 2  the cloonix tree installed on this host is copied whole into
         endu, and the container image trixie from the bulk of this host
         into the bulk of endu
  ACT 3  in endu: br0 holds eth0 and 192.168.100.175, then cloonix start endu
  ACT 4  the recipe, on the inner net: cnt1, tap1, the lan, tap1 into br0,
         192.168.100.153 on cnt1, and a ping to station
  ACT 5  the icmp seen on the outer lan, at the eth0 of station

Every inner command is a "cloonix cli nemo ssh endu" carrying a "cloonix
cli endu ...": the host has no address on the lan of the two kvm. The net
endu of cloonix_config.py has cloonix_ip 192.168.100.175, the config being
the same file on both sides, so the inner server binds the address the
recipe gives the bridge. Nothing of the host network is touched.

cloonix is installed on this host, /usr/libexec/cloonix: that installation
is what is copied. endu needs python3 for the client: python_trixie.qcow2,
trixie.qcow2 plus that package, built by
vm_create/cnt_kvm_demo/kvm_python_trixie.sh.

Image: python_trixie.qcow2, trixie.qcow2, trixie
Size:  2 kvm, 1 lan, and inside one kvm a second cloonix with 1 cnt, 1 tap, 1 lan

THE PACKET TO CATCH
-------------------
  The icmp of the inner container, seen on the OUTER lan at the eth0 of
  station, where nothing of the inner net is visible:

    cloonix cli nemo cnf station eth0 sniff=on
    cloonix cli nemo sniff station eth0 --bytes icmp

  The demo counts them itself while cnt1 pings.
"""
import os
import subprocess
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    CLOONIX, NET, capture, erase_net, failed, guarded, need_image, run,
    show, step, story, unavailable, wait_answer, wait_said, words_of)

# what is packed of the cloonix of this host, to run it inside endu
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


def inner_evidence(why):
    """What the inner server said, read inside endu, when it drops something.

    The refusal reaching this side names the symptom only ("endpoint was
    deleted"); the cause is in the syslog of endu and in the log directory
    of the inner net.
    """
    print(why, file=sys.stderr)
    r = run(f"""
cloonix cli {NET} ssh endu "journalctl -b --no-pager | grep -E 'ERROR|WARNING' | tail -40"
cloonix cli {NET} ssh endu "ls -l /var/lib/cloonix/endu/log"
cloonix cli {NET} ssh endu "grep -n -E 'ERROR|KO' /var/lib/cloonix/endu/log/debug_suid_power.log | head -40"
cloonix cli {NET} ssh endu "cloonix cli endu dump pid"
cloonix cli {NET} ssh endu "mount | grep cgroup; uname -r; ls /var/lib/cloonix/bulk"
""", check=False)
    print((r.stdout + r.stderr).rstrip(), file=sys.stderr)
    sys.exit(1)


# ACT 0 what must be there before anything is created

r = run(f"cloonix cli {NET} dump commands", check=False)
if r.returncode:
    unavailable("no answer from a cloonix net called '%s'.\n"
                "  the client said: %s\n"
                "  start it:\ncloonix start %s"
                % (NET, (r.stderr + r.stdout).strip() or "nothing", NET))
# endu is the kvm and the net it runs inside
if NET == "endu":
    sys.exit("the outer net cannot be endu: that name is the inner one")
for d in ("/usr/libexec/cloonix/cloonfs/lib64", "/usr/bin/cloonix",
          "/usr/share/cloonix/cert"):
    if not os.path.exists(d):
        unavailable("%s is not here: this demo copies the cloonix of this host\n"
                    "  into endu. It must be the one of the site, bundle or\n"
                    "  package: compiled by a distro, it needs the libraries of it" % d)


def main():
    # the kvm images of the outer net; the container image of the inner one,
    # taken from the bulk of this host
    need_image("python_trixie.qcow2")
    need_image("trixie.qcow2")
    need_image("trixie")
    bulk_tgz = "/var/lib/cloonix/bulk/trixie.tar.gz"
    bulk_dir = "/var/lib/cloonix/bulk/trixie"
    if not (os.path.isfile(bulk_tgz) or os.path.isdir(bulk_dir)):
        unavailable("""no container image trixie in /var/lib/cloonix/bulk: fetch it
cloonix get trixie
  or build it:
cd vm_create/cnt_kvm && ./cnt_trixie.sh""")

    # ACT 1 the two kvm and their lan
    step("ACT 1  two kvm on lan1: endu (will run cloonix) and station")
    erase_net()
    run(f"""
cloonix cli {NET} cnf endu x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf station x=250 y=0
cloonix cli {NET} cnf endu eth0 angle=90
cloonix cli {NET} cnf station eth0 angle=270
""")
    run(f"""
cloonix cli {NET} add kvm endu ram=4000 cpu=2 eth=1 python_trixie.qcow2
cloonix cli {NET} add kvm station ram=1000 cpu=2 eth=1 trixie.qcow2
cloonix cli {NET} plug endu eth0 lan1
cloonix cli {NET} plug station eth0 lan1
""")
    wait_answer("endu", 180)
    wait_answer("station", 180)
    run(f"""
cloonix cli {NET} ssh station "ip addr add 192.168.100.238/24 dev eth0"
cloonix cli {NET} ssh station "ip link set eth0 up"
""")
    r = run(f'cloonix cli {NET} ssh endu "python3 --version"', check=False)
    if r.returncode:
        sys.exit("no python3 in endu: the cloonix client needs it there.\n"
             "  rebuild python_trixie.qcow2:  cd vm_create/cnt_kvm_demo && ./kvm_python_trixie.sh")

    # ACT 2 the cloonix of this host into endu, the bulk image into its bulk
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

    step("copying both into endu")
    scp_live(f"cloonix cli {NET} scp /tmp/cloonix_tree.tar.gz endu:/tmp/cloonix_tree.tar.gz")
    scp_live(f"cloonix cli {NET} scp {bulk_send} endu:/tmp/trixie.tar.gz")

    step("installing in endu")
    # the tar.gz is the image: the inner server extracts it on first use; the
    # inner net is run by a user, as on a host: a net run by root has no
    # container
    run(f"""
cloonix cli {NET} ssh endu "tar xzpf /tmp/cloonix_tree.tar.gz -C /"
cloonix cli {NET} ssh endu "chmod u+s /usr/libexec/cloonix/cloonfs/bin/cloonix-suid-power"
cloonix cli {NET} ssh endu "mkdir -p /var/lib/cloonix/bulk && chmod 1777 /var/lib/cloonix && chmod 777 /var/lib/cloonix/bulk"
cloonix cli {NET} ssh endu "mv /tmp/trixie.tar.gz /var/lib/cloonix/bulk/trixie.tar.gz"
cloonix cli {NET} ssh endu "id cloonuser >/dev/null 2>&1 || useradd -m cloonuser"
cloonix cli {NET} ssh endu "cloonix list"
""", hang=900)

    # ACT 3 the bridge of the recipe, then the inner server
    step("ACT 3  br0 holds eth0 and 192.168.100.175, as the recipe makes it from the cable")
    # the agent of the outer net reaches endu on a virtio channel, not on eth0,
    # so eth0 can be moved into the bridge under the ssh that does it
    run(f"""
cloonix cli {NET} ssh endu "ip link add br0 type bridge"
cloonix cli {NET} ssh endu "ip link set eth0 master br0"
cloonix cli {NET} ssh endu "ip addr flush dev eth0"
cloonix cli {NET} ssh endu "ip addr add 192.168.100.175/24 dev br0"
cloonix cli {NET} ssh endu "ip link set eth0 up"
cloonix cli {NET} ssh endu "ip link set br0 up"
cloonix cli {NET} ssh endu "ip link set br0 type bridge stp_state 0"
""")
    r = run(f'cloonix cli {NET} ssh endu "ping -c 5 192.168.100.238"', check=False)
    if r.returncode:
        sys.exit("endu does not reach station through br0 before any cloonix is "
             "started inside:\n%s" % (r.stdout + r.stderr))
    story("      endu pings station from br0: the outer lan carries the segment")

    step("cloonix start endu, inside endu, as cloonuser")
    # the server daemonizes itself, the ssh comes back; its first words go to
    # a file in case it does not come up
    run(f"""
cloonix cli {NET} ssh endu "runuser -u cloonuser -- sh -c 'cloonix start endu > /tmp/net_endu.log 2>&1 < /dev/null'"
""")
    found, _ = wait_said(f"cloonix cli {NET} ssh endu 'cloonix cli endu dump commands >/dev/null && echo answers'", "answers", 60)
    if not found:
        r = run(f'cloonix cli {NET} ssh endu "cat /tmp/net_endu.log; ip addr show br0"', check=False)
        sys.exit("the inner net endu never answered inside endu:\n%s"
                 % (r.stdout + r.stderr))
    story("      the inner net answers")

    # ACT 4 the recipe
    step("ACT 4  the recipe on the inner net: cnt1 as a station of the segment")
    r = run(f"cloonix cli {NET} ssh endu 'cloonix cli endu add cnt cnt1 eth=1 trixie'", check=False, hang=900)
    if r.returncode:
        unavailable("the inner server would not start a container on trixie:\n  %s"
                    % (r.stdout + r.stderr).strip())
    # cnt1 seen in the list, and not dropped from it in the next 30 s
    seen = False
    end = time.time() + 30
    show(f"cloonix cli {NET} ssh endu 'cloonix cli endu dump commands'")
    while time.time() < end:
        r = run(f"cloonix cli {NET} ssh endu 'cloonix cli endu dump commands'", check=False, quiet=True)
        if " cnt1 " in r.stdout:
            seen = True
        elif seen:
            inner_evidence("cnt1 was created inside endu and then dropped:")
        time.sleep(1)
    if not seen:
        inner_evidence("cnt1 never appeared in the list of the inner net:")

    run(f"cloonix cli {NET} ssh endu 'cloonix cli endu add tap tap1'")
    r = run(f"cloonix cli {NET} ssh endu 'cloonix cli endu plug cnt1 eth0 lan1'", check=False)
    if r.returncode:
        inner_evidence("the inner net refused the lan on cnt1:\n  %s"
                       % (r.stdout + r.stderr).strip())
    run(f"""
cloonix cli {NET} ssh endu 'cloonix cli endu plug tap1 lan1'
cloonix cli {NET} ssh endu "ip link set tap1 master br0"
cloonix cli {NET} ssh endu "ip link set tap1 up"
""")
    found, _ = wait_said(f"""cloonix cli {NET} ssh endu 'cloonix cli endu ssh cnt1 "echo yes"'""", "yes", 60, every=1)
    if not found:
        failed("cnt1 does not answer inside endu")
    run(f"""
cloonix cli {NET} ssh endu 'cloonix cli endu ssh cnt1 "ip addr add 192.168.100.153/24 dev eth0"'
cloonix cli {NET} ssh endu 'cloonix cli endu ssh cnt1 "ip link set eth0 up"'
""")
    r = run(f'cloonix cli {NET} ssh endu "bridge link"', check=False)
    story("      bridge link in endu:\n%s" % r.stdout)

    # ACT 5 the ping, watched from the outer lan
    step("ACT 5  cnt1 pings station; the outer net sniffs the eth0 of station")
    run(f"cloonix cli {NET} cnf station eth0 sniff=on")
    time.sleep(2)
    got = {}


    def ping_inside():
        got["r"] = run(f"""cloonix cli {NET} ssh endu 'cloonix cli endu ssh cnt1 "ping -c 5 192.168.100.238"'""", check=False)


    lines, _ = capture(f"cloonix cli {NET} sniff station eth0 --bytes icmp", 2, during=ping_inside)
    r = got["r"]
    story(r.stdout)
    story("      %d icmp packets seen at the eth0 of station"
          % sum(1 for l in lines if l.startswith("pkt ")))
    if r.returncode:
        print("the ping failed. Look in this order:", file=sys.stderr)
        print("  inside endu:  bridge link          tap1 and eth0 both on br0, forwarding", file=sys.stderr)
        print("  inside endu:  cloonix cli endu dump lans lan1", file=sys.stderr)
        print("  inside endu:  tcpdump -ni br0", file=sys.stderr)
        print("  station:    tcpdump -ni eth0", file=sys.stderr)
        failed(1)

    r = run(f'cloonix cli {NET} ssh station "ping -c 5 192.168.100.153"', check=False)
    story(r.stdout)
    story("""cnt1, a container of a cloonix running inside endu, is a station of the segment:
  station reaches 192.168.100.153, 192.168.100.153 reaches station.""")
    story("""Inside endu the canvas is https://192.168.100.175:4494 seen from station, and everything
goes with the two kvm:""")
    story(f"cloonix cli {NET} del all")


guarded(main, ["endu", "station", "packer", "cnt1"])
