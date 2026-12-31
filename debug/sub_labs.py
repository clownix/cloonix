#!/usr/bin/env python3
"""sub_labs - the labs that come with cloonix, demos/labs, each taken by its
name as a student does: made and its tests played, asked again with nothing
to do, given back by dump lab as the same machines. Then the lines of its
try: are typed: the ring of ospf goes on by the other way when a cable is
cut, the site with two providers takes the second, a fabric loses a spine, a
phone goes away from its cell. The exercises, fix_*, fail as they are given,
on the tests of their fault and no other, and hold once the lines of their
answer are typed. A lab whose image is not in bulk, or whose kernel module
this host has not, is skipped. A toy plays three, of the image trixie or, when
bulk has it not, of its own files.
"""
import shlex
import shutil

from sublib import *

LABS = os.path.join(os.environ.get("CLOONIX_DEMO_DIR",
                                   "/usr/share/cloonix/demos"), "labs")


def asked(name, *flags):
    """What apply says of a lab, and its exit."""
    if TOY and not in_bulk("trixie", images()):
        flags += ("--image=self_rootfs",)
    r = cli("apply", name, "--only", *flags, timeout=300)
    lost = re.search(".*(not supported|Unknown device type|Requested type not "
                     "found)", r.stderr)
    if lost:
        raise Skip("this kernel has not what %s asks: %s" % (name, lost[0]))
    return r.stdout + r.stderr, r.returncode


def lab(name, *flags):
    said, code = asked(name, *flags)
    if code:
        raise Fail("apply %s: exit %d\n%s" % (name, code, said[-1500:]))
    return said


def text_of(name, *modules):
    """The lab.yml, its images in bulk and its modules asked."""
    with open(os.path.join(LABS, name, "lab.yml"), encoding="utf-8") as f:
        text = f.read()
    for image in set(re.findall(r"\b(\w+_trixie)\b", text)) | (
            {"frr_trixie"} if "{frr:" in text else set()):
        if not in_bulk(image, images()):
            raise Skip("no %s in bulk" % image)
    for one in modules:
        if not os.path.isdir("/sys/module/" + one) and shutil.which("sudo"):
            sudo("modprobe", one)
    return text


def played(name, *modules):
    """What the lines of its try: answered, its captures open while its
    tests are played again and the other lines typed: they must see."""
    text = text_of(name, *modules)
    nodes = re.findall(r"^    (\w+):", text[text.index("\nnodes:"):
                                           text.index("\nlinks:")], re.M)
    said = lab(name, "--test")
    if "is the file" not in said or "not ok" in said:
        raise Fail("%s: %s" % (name, said[-1500:]))
    again = lab(name)
    if "nothing to do" not in again:
        raise Fail("%s applied twice is made twice" % name)
    back = cli("dump", "lab").stdout
    lost = [n for n in nodes if not re.search(r"^    %s:" % n, back, re.M)]
    if lost:
        raise Fail("%s given back without %s:\n%s" % (name, lost, back))
    lines = re.findall(r"^cloonix cli \S+ (.+)$", again, re.M)
    if not lines:
        raise Fail("%s has nothing to try: %s" % (name, again))
    # sniff <name> [<interface>] --dump [<filter>]
    taps = [Sniff(w[1], "".join(w[2:w.index("--dump")]),
                  " ".join(w[w.index("--dump") + 1:]))
            for w in map(str.split, lines) if w[0] == "sniff"]
    for one in taps:
        one.start()
    must(cli("test", name), "test %s, by its name" % name)
    # a hello of ospf comes every 10 s
    end = time.time() + 15
    while taps and not sum(one.count for one in taps) and time.time() < end:
        time.sleep(0.5)
    said = "".join(must(cli(*shlex.split(one), timeout=200), one)
                   for one in lines if not one.startswith("sniff "))
    if taps and not sum([one.stop() for one in taps]):
        raise Fail("the captures %s proposes see nothing" % name)
    return said


def t_two_sites():
    played("two_sites")


def t_ospf_ring():
    said = played("ospf_ring")
    cut = re.search(r"the cable of r1 eth1 cut.*\n.*", said)
    if not cut or "via 10.0.12.2" not in said:
        raise Fail("the ring: by r2, then cut, wanted: " + said)
    print("      " + " ".join(cut[0].split()))


def t_bgp_two_isps():
    played("bgp_two_isps")
    end = time.time() + 30
    way = ""
    while "via 10.0.2.1" not in way:
        if time.time() > end:
            raise Fail("the first provider lost, the second is not taken: "
                       + way)
        time.sleep(1)
        way = ssh("home", "ip route get 203.0.113.10; true")
    ping("pc", "203.0.113.10", 10)


def t_evpn_fabric():
    said = played("evpn_fabric", "vxlan")
    if "[2]:[0]:[48]" not in said or "the cable of leaf1 eth0 cut" not in said:
        raise Fail("the fabric: the macs by BGP, a spine lost, wanted: "
                   + said)


def t_firewall_dmz():
    said = played("firewall_dmz", "nf_tables", "nf_conntrack")
    if "dnat to 10.0.2.10" not in said or "ASSURED" not in said:
        raise Fail("the rules and the connections of fw wanted: " + said)


def t_satellite():
    said = played("satellite")
    if not re.search(r"time=[56]\d\d ms", said) or "modcod" not in said:
        raise Fail("a mesh of half a second, its modcods, wanted: " + said)


def t_lte_phones():
    said = played("lte_phones")
    if not re.search(r"ue1 .*x=1500", said):
        raise Fail("phone 1 at 1500 m wanted: " + said)


def t_nr_phones():
    """After the lte: the same machines, another gateway of the same
    address, which their arp tables must not say to be the lte: its tests
    would last more than their within."""
    said = played("nr_phones")
    if not re.search(r"ue1 .*x=1500", said):
        raise Fail("phone 1 at 1500 m wanted: " + said)


def t_vlan_trunk():
    said = played("vlan_trunk", "8021q")
    if not re.search(r"eth0\s+10\b", said):
        raise Fail("the trunk of sw1 in vlan 10 wanted: " + said)


def t_ipv6_ra():
    if not os.path.exists("/proc/net/if_inet6"):
        raise Skip("this host has no ipv6")
    played("ipv6_ra")


def t_dhcp_dns():
    said = played("dhcp_dns")
    if "cnf pc1 eth0 ip=10.0.1.1" not in said or \
            not re.search(r"10.* pc2 ", said):
        raise Fail("an address given again, the table of box, wanted: " + said)


def t_isis_triangle():
    said = played("isis_triangle")
    if "0000.0000.0002" not in said or "r1 eth1 cut" not in said:
        raise Fail("the link states, then the way by r2, wanted: " + said)


def t_mpls_ldp():
    said = played("mpls_ldp", "mpls_router", "mpls_iptunnel")
    if "encap mpls" not in said:
        raise Fail("a label on the way of pe1 wanted: " + said)


def t_vrrp_gateway():
    said = played("vrrp_gateway", "macvlan")
    if not re.search(r"Status \(v4\) +Master", said):
        raise Fail("gw2 master once gw1 is cut, wanted: " + said)


def t_vpn_ipsec():
    said = played("vpn_ipsec", "esp4")
    if "proto esp" not in said:
        raise Fail("the keys of gw1 wanted: " + said)


def t_nat_two_homes():
    said = played("nat_two_homes", "nf_tables", "nf_conntrack")
    if "dst=203.0.113.1 " not in said or "dnat to" in said:
        raise Fail("the connections of box1, then no dnat, wanted: " + said)


def t_qos_voice():
    said = played("qos_voice", "sch_htb", "cls_u32")
    slow = re.search(r"= [0-9.]+/([0-9.]+)/", said)
    if not slow or float(slow[1]) < 150:
        raise Fail("without the queues of r the call waits, wanted: " + said)


def t_anycast_web():
    said = played("anycast_web")
    if "tokyo" not in said:
        raise Fail("paris lost, tokyo wanted: " + said)


def t_spanning_tree():
    if TOY and not in_bulk("trixie", images()):
        raise Skip("a toy has no bridge command")
    said = played("spanning_tree", "bridge")
    if "state blocking" not in said or "sw3 eth0 cut" not in said:
        raise Fail("a port closed, then a cut, wanted: " + said)


def t_lacks():
    """A run whose image has not a command, and that ends well all the same,
    as the switch of a toy with no bridge: the lab is not what it says."""
    with tempfile.TemporaryDirectory() as place:
        path = os.path.join(place, "lab.yml")
        with open(path, "w") as f:
            f.write("nodes:\n  tisubLk: {run: 'tisubNoProgram; true'}\n")
        said, code = asked(path)
    if code or not re.search("the run of tisubLk: .*tisubNoProgram: (command )?"
                             "not found, the machine is not whole", said):
        raise Fail("a command that is not in it is not told: exit %d, %s" % (
            code, said))


# the tests that the fault of each exercise makes fail
EXERCISES = {"fix_half_lan": "2", "fix_wrong_door": "3",
             "fix_no_answer": "2", "fix_wrong_page": "3",
             "fix_closed_port": "2", "fix_big_page": "2",
             "fix_deaf_router": "3 4", "fix_idle_session": "3 4",
             "fix_red_alone": "2", "fix_old_name": "3",
             "fix_going_round": "3", "fix_lost_half": "3"}


def exercise(name):
    """It fails on its fault alone; its answer, <machine># <line>, typed in
    the machines, it holds, and apply finds nothing to do."""
    text_of(name)
    said, code = asked(name, "--test")
    failed = " ".join(re.findall(r"^not ok (\d+)", said, re.M))
    if "# where it stops: cloonix cli %s %s" % (
            NET, "ssh" if name == "fix_old_name" else "why") not in said:
        raise Fail("%s: no why is proposed for what fails: %s" % (name, said))
    if (failed, code) != (EXERCISES[name], 1):
        raise Fail("%s, as given: %s fail, exit %d, not %s:\n%s" % (
            name, failed or "none", code, EXERCISES[name], said[-1500:]))
    asks = re.search(r"^cloonix cli \S+ (ssh \S+ cat /answer)$", said, re.M)
    if not asks:
        raise Fail("%s does not say where its answer is: %s" % (name, said))
    told = must(cli(*asks[1].split()), "the answer of %s" % name)
    todo = re.findall(r"^ +(\w+)# (.+)$", told, re.M)
    if not todo:
        raise Fail("no line to type in the answer of %s: %s" % (name, told))
    for guest, line in todo:
        ssh(guest, line)
    said = lab(name, "--test")
    if "nothing to do" not in said or "not ok" in said:
        raise Fail("%s, its answer typed: %s" % (name, said[-1500:]))
    print("      %s failed, then repaired" % failed)


def t_exercises():
    there = {n for n in os.listdir(LABS) if n.startswith("fix_")}
    if there != set(EXERCISES):
        raise Fail("exercises in the labs or here alone: %s"
                   % " ".join(sorted(there ^ set(EXERCISES))))


def sub_labs():
    if not os.path.isdir(LABS):
        raise Skip("no labs in %s" % LABS)
    try:
        if TOY:
            return steps(t_two_sites, t_spanning_tree, t_lacks,
                         ("fix_half_lan", lambda: exercise("fix_half_lan")),
                         ("fix_wrong_door", lambda: exercise(
                             "fix_wrong_door")))
        steps(t_two_sites, t_ospf_ring, t_bgp_two_isps, t_evpn_fabric,
              t_firewall_dmz, t_satellite, t_lte_phones, t_nr_phones,
              t_vlan_trunk, t_dhcp_dns, t_ipv6_ra, t_isis_triangle, t_mpls_ldp,
              t_vrrp_gateway, t_vpn_ipsec, t_nat_two_homes, t_qos_voice,
              t_anycast_web, t_spanning_tree, t_lacks, t_exercises,
              *[(n, lambda n=n: exercise(n)) for n in EXERCISES])
    finally:
        cli("del", "all")


if __name__ == "__main__":
    run("the labs that come with cloonix", sub_labs)
