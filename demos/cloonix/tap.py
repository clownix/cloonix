#!/usr/bin/env python3
r"""tap - the host on a lan: a container, a tap, the host answering.

    ./tap.py [net]              the net defaults to nemo

A container and a tap on one lan::

  cnt1 -- lan1 -- cloontap == the host

A tap is a veth pair: the end named cloontap stays on the host, an
interface like its others, its peer goes into cloonix_<net> and onto lan1.
The host is then a station of the lan. In a toy, the host of the tap is the
network namespace of the toy.

Nobody is given an address: each side has the ipv6 link-local address its
kernel made when its interface came up, enough to talk on one lan, and no
root is needed on the host::

  ACT 1  cnt1 pings ff02::1, all the stations of lan1: cnt1 answers
         itself, and the host answers through cloontap
  ACT 2  cnt1 pings the host at its link-local address, cloontap captured:
         the neighbour solicitation, the arp of ipv6, then the echoes
  ACT 3  del cloontap: the interface leaves the host with the item, the
         pings get no answer

Image: trixie
Size:  1 container, 1 lan, 1 tap

THE PACKET TO CATCH
-------------------
  The echo reply of the host, its source the link-local address of
  cloontap, its mac the mac cloonix gave cloontap:

    cloonix cli nemo cnf cloontap sniff=on
    cloonix cli nemo sniff cloontap --dump icmp6
"""
import os
import re
import socket
import subprocess
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, cut_off, erase_net, failed, guarded, hold, in_lst, need_image,
    reached, run, sniffed, step, story, unavailable, wait_answer, wait_said)



CARD = r"""
    cnt1 -- lan1 -- cloontap == the host

    A tap is a veth pair: cloontap stays on the host, its peer goes
    onto lan1. The host is then a station of the lan, reached from the
    container with no address given to anyone: ipv6 link-local.
"""

ICMP6 = {128: "echo request", 129: "echo reply",
         133: "router solicitation", 134: "router advertisement",
         135: "neighbour solicitation", 136: "neighbour advertisement"}

def silent_host():
    """What this host says of cloontap when it does not answer: on a bundle
    cloontap is one of its interfaces, in a toy it is not here."""
    conf = '/proc/sys/net/ipv6/conf/cloontap/disable_ipv6'
    if not os.path.exists(conf):
        return ('cloontap is not an interface of this host: in a toy its host is the network namespace of the toy')
    facts = []
    if open(conf).read().strip() != "0":
        facts.append("ipv6 is off on %s (%s holds 1), as a new interface "
                     "takes it from /proc/sys/net/ipv6/conf/default/"
                     "disable_ipv6" % ("cloontap", conf))
    ign = "/proc/sys/net/ipv6/icmp/echo_ignore_multicast"
    if os.path.exists(ign) and open(ign).read().strip() != "0":
        facts.append("the host ignores the echoes sent to a multicast "
                     "address (%s holds 1)" % ign)
    out = subprocess.run(["ip", "-6", "-o", "addr", "show", "dev", "cloontap",
                          "scope", "link"], capture_output=True,
                         text=True).stdout
    if "dadfailed" in out:
        facts.append("the link-local of %s failed its duplicate address "
                     "detection: %s" % ("cloontap", out.strip()))
    elif "tentative" in out:
        facts.append("the link-local of %s is still tentative after the "
                     "tries of act 1: %s" % ("cloontap", out.strip()))
    elif "fe80" not in out and not facts:
        facts.append('cloontap has no link-local address: is its /proc/sys/net/ipv6/conf/cloontap/addr_gen_mode 1, or a network manager in charge of it?')
    if not facts:
        facts.append("ipv6 is on %s, its link-local ready (%s): a firewall "
                     "of the host drops the icmpv6 echo"
                     % ("cloontap", out.split()[3] if out.split()[3:] else "?"))
    return "; ".join(facts)

def mac(b):
    return ":".join("%02x" % x for x in b)

def eui64(hwaddr):
    """The link-local address made from a mac: ff:fe in its middle, the
    universal/local bit flipped."""
    b = bytearray(int(x, 16) for x in hwaddr.split(":"))
    b[0] ^= 2
    b[3:3] = b"\xff\xfe"
    return socket.inet_ntop(socket.AF_INET6, b"\xfe\x80" + b"\0" * 6 + b)

def decode(d):
    """(src mac, src ip6, dst ip6, icmp6 type) of a frame, None if not
    icmp6 with no extension header."""
    if len(d) < 55 or d[12:14] != b"\x86\xdd" or d[20] != 58:
        return None
    return (mac(d[6:12]), socket.inet_ntop(socket.AF_INET6, d[22:38]),
            socket.inet_ntop(socket.AF_INET6, d[38:54]), d[54])

def main():
    step("checking the net and the image")
    need_image("trixie")
    story(CARD)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf cnt1 x=-300 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf cloontap x=300 y=0
cloonix cli {NET} cnf cnt1 eth0 angle=90
""")

    step("a container, a tap, one lan")
    run(f"""
cloonix cli {NET} add cnt cnt1 eth=1 trixie
cloonix cli {NET} plug cnt1 eth0 lan1
""")
    wait_answer("cnt1")
    run(f"""
cloonix cli {NET} ssh cnt1 "ip link set dev eth0 up"
cloonix cli {NET} add tap cloontap
cloonix cli {NET} plug cloontap lan1
""")
    # the link-local of eth0 once its duplicate address detection is over,
    # -tentative: the addresses that passed it
    _, out = wait_said(f'cloonix cli {NET} ssh cnt1 "ip -6 -o addr show dev eth0 scope link -tentative"', "fe80", 20, every=1)
    m = re.search(r"inet6 (fe80:[0-9a-f:]*)/", out)
    mine = m.group(1) if m else ""
    if not mine:
        unavailable('cnt1 eth0 has no ipv6 link-local address: ipv6 is off in this kernel, ipv6.disable=1 on its command line?')
    story("    cnt1 eth0 made %s as it came up, its kernel alone;" % mine)
    story("    cloontap made its own on the host the same way.")

    step("act 1: who is on lan1")
    # ff02::1, every station of lan1: cnt1 itself, and the host once it
    # has checked its own link-local is unique, a second or two
    for _ in range(5):
        out = run(f'cloonix cli {NET} ssh cnt1 "ping -6 -c 2 -W 2 ff02::1%eth0"', check=False).stdout
        found = list(dict.fromkeys(re.findall(r"from (fe80:[0-9a-f:]*)", out)))
        others = [a for a in found if a != mine]
        if others:
            break
    story()
    for a in found:
        story("      %-28s %s" % (a, "cnt1 itself" if a == mine
                                  else "the host, through cloontap"))
    story()
    if not others:
        unavailable("the host did not answer through %s: %s"
                    % ("cloontap", silent_host()))
    host = others[0]
    story("    ff02::1 is every station of the lan. Two answer, cnt1 and the")
    story("    host: cloontap is an interface of the host like its others.")
    hold()

    step("act 2: cnt1 pings the host, cloontap captured")
    run(f'cloonix cli {NET} ssh cnt1 "ip -6 neigh flush dev eth0"', check=False)
    run(f'cloonix cli {NET} cnf cloontap sniff=on')
    got = sniffed(f'cloonix cli {NET} sniff cloontap --bytes icmp6', lambda: run(f'cloonix cli {NET} ssh cnt1 "ping -6 -c 3 -i 0.5 -W 2 {host}%eth0"', check=False).stdout, settle=1.5)
    if got is None:
        sys.exit('cloontap could not be captured')
    frames = [f for f in (decode(d) for d in got["frames"]) if f]
    story()
    for _, src, dst, kind in frames:
        story("      %-26s > %-26s %s"
              % (src, dst, ICMP6.get(kind, "icmp6 type %d" % kind)))
    story()
    asked = [f for f in frames if f[1] == mine and f[2] == host
             and f[3] == 128]
    told = [f for f in frames if f[1] == host and f[2] == mine
            and f[3] == 129]
    if not reached(got["out"]) or len(asked) < 3 or len(told) < 3:
        sys.exit("%d echo requests and %d replies captured on %s, 3 of each "
                 "wanted\n%s" % (len(asked), len(told), "cloontap", got["out"]))
    if any(f[1] == mine and f[3] == 135 for f in frames):
        story("    cnt1, its neighbours flushed, asks which mac holds the")
        story("    address of the host, and the host answers: the arp of")
        story("    ipv6.")
    story("    The replies come from %s, the mac cloonix" % told[0][0])
    story("    gave cloontap;")
    if eui64(told[0][0]) == host:
        story("    the host made its address from it: ff:fe in its middle,")
        story("    one bit flipped, EUI-64.")
    else:
        story("    the host did not make its address from it, it draws its")
        story("    link-local addresses (stable-privacy).")
    hold()

    step("act 3: del cloontap, the host leaves the lan")
    run(f"cloonix cli {NET} del cloontap")
    if in_lst("cloontap"):
        failed("del cloontap: cloontap still listed")
    out = run(f'cloonix cli {NET} ssh cnt1 "ping -6 -c 3 -W 1 {host}%eth0"', check=False).stdout
    story()
    for line in out.splitlines()[-2:]:
        story("      " + line)
    if not cut_off(out):
        failed("the host still answers after del %s:\n%s" % ("cloontap", out))
    else:
        story()
        story("    del is answered once the veth pair is gone: cloontap left")
        story("    the host with the item, and cnt1 is alone on lan1.")

    story(f"""
cnt1 is left on lan1, the tap deleted. Things to try:

  the tap again, and on a bundle, where cloontap is an interface of this
  host, the host seen from its own side:
cloonix cli {NET} add tap cloontap
cloonix cli {NET} plug cloontap lan1
ip -6 addr show dev cloontap

  an ipv4 address each, the host given its own by root:
sudo ip addr add 10.0.0.1/24 dev cloontap
cloonix cli {NET} ssh cnt1 "ip addr add 10.0.0.2/24 dev eth0"
cloonix cli {NET} ssh cnt1 "ping -c 3 10.0.0.1"

  the capture, live:
cloonix cli {NET} sniff cloontap --dump icmp6
""")

if __name__ == "__main__":
    guarded(main, ["cnt1", "cloontap"])
