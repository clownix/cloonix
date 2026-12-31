#!/usr/bin/env python3
r"""lab_ceos - a switch of Arista and a router of FRRouting speak BGP.

    ./lab_ceos.py [net]            the net defaults to nemo

  hA ---- l1 ---- ceos1 ---- l2 ---- frr1 ---- l3 ---- hB
  10.0.1.10   .1 AS 65001 .1     .2 AS 65002 .1   10.0.3.10

ceos1 is the EOS of the switches of Arista. hA and hB reach each other only
when the two routers have told their networks by BGP.

  eth0 of ceos1 is its port Ethernet1, eth1 is Ethernet2.

Images: ceos, made by ./get_ceos.sh from the file Arista gives to its account
        holders, and frr_trixie
Size:   4 containers, 3 lans, about 2 GB of memory for ceos1

THE PACKET TO CATCH
-------------------
  BGP is tcp 179:

    cloonix cli nemo cnf frr1 eth0 sniff=on
    cloonix cli nemo sniff frr1 eth0 --dump tcp port 179
"""
import sys
from vendorlab import COMMON, report, vendor_image
from demolib import (
    EXIT_UNAVAILABLE, NET, erase_net, failed, frr_setup, guarded, need_image, put, run, step,
    wait_answer, wait_said)

# As typed in its CLI.
CEOS1 = """\
configure
interface Ethernet1
   no switchport
   ip address 10.0.1.1/24
interface Ethernet2
   no switchport
   ip address 10.0.2.1/24
router bgp 65001
   router-id 10.0.2.1
   neighbor 10.0.2.2 remote-as 65002
   network 10.0.1.0/24
end
write memory
"""

FRR1 = """\
hostname frr1
router bgp 65002
 bgp router-id 10.0.2.2
 no bgp ebgp-requires-policy
 neighbor 10.0.2.1 remote-as 65001
 address-family ipv4 unicast
  network 10.0.3.0/24
 exit-address-family
"""

# what the systemd and the agents of one EOS open
INOTIFY = "/proc/sys/fs/inotify/max_user_instances"


def main():
    step("checking the server and the images")
    with open(INOTIFY) as f:
        if int(f.read()) < 1250:
            print("one EOS opens up to 1250 inotify instances, this host gives "
                  "fewer. Until its next start:\n"
                  "sudo sysctl -w fs.inotify.max_user_instances=8192",
                  flush=True)
            sys.exit(EXIT_UNAVAILABLE)
    vendor_image("ceos", "get_ceos.sh")
    need_image("frr_trixie")
    erase_net()

    step("placing, creating and cabling the four machines")
    run(f"""
cloonix cli {NET} cnf hA x=-450 y=0
cloonix cli {NET} cnf l1 x=-300 y=0
cloonix cli {NET} cnf ceos1 x=-150 y=0
cloonix cli {NET} cnf l2 x=0 y=0
cloonix cli {NET} cnf frr1 x=150 y=0
cloonix cli {NET} cnf l3 x=300 y=0
cloonix cli {NET} cnf hB x=450 y=0
cloonix cli {NET} add cnt ceos1 eth=2 ceos
cloonix cli {NET} add cnt frr1 eth=2 frr_trixie
cloonix cli {NET} add cnt hA eth=1 frr_trixie
cloonix cli {NET} add cnt hB eth=1 frr_trixie
cloonix cli {NET} plug hA eth0 l1
cloonix cli {NET} plug ceos1 eth0 l1
cloonix cli {NET} plug ceos1 eth1 l2
cloonix cli {NET} plug frr1 eth0 l2
cloonix cli {NET} plug frr1 eth1 l3
cloonix cli {NET} plug hB eth0 l3
""")
    for name in ("hA", "ceos1", "frr1", "hB"):
        wait_answer(name)
    run(f"""
cloonix cli {NET} cnf hA eth0 ip=10.0.1.10/24 gw=10.0.1.1
cloonix cli {NET} cnf hB eth0 ip=10.0.3.10/24 gw=10.0.3.1
cloonix cli {NET} cnf frr1 eth0 ip=10.0.2.2/24
cloonix cli {NET} cnf frr1 eth1 ip=10.0.3.1/24
cloonix cli {NET} ssh frr1 "sysctl -w net.ipv4.ip_forward=1"
""")

    step("act 1: EOS starts, one to three minutes")
    ready, said = wait_said(
        f'cloonix cli {NET} ssh ceos1 "Cli -p 15 -c \'show ip interface brief\'"',
        "Ethernet2", 300)
    if not ready:
        report("ceos1", ("systemctl --no-pager --failed",
                         "journalctl --no-pager -b | tail -n 200",
                         "ls -la /mnt/flash /var/log/agents",
                         "tail -n 20 /var/log/agents/*") + COMMON)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 -W 1 10.0.3.10"', check=False)
    if "100% packet loss" not in r.stdout:
        failed("hA reaches hB before any configuration: %s" % r.stdout)

    step("act 2: the configuration of the two routers")
    put("ceos1", "/tmp/lab.cfg", CEOS1)
    print(run(f'cloonix cli {NET} ssh ceos1 '
              f'"Cli -p 15 -c \\"$(cat /tmp/lab.cfg)\\""').stdout)
    frr_setup("frr1", ["bgpd"], FRR1)

    step("act 3: BGP between Arista and FRRouting")
    up, said = wait_said(f'cloonix cli {NET} ssh frr1 "ip route show proto bgp"',
                         "10.0.1.0/24", 90)
    print(said)
    print(run(f'cloonix cli {NET} ssh frr1 "vtysh -c \'show bgp summary\'"',
              check=False).stdout)
    print(run(f'cloonix cli {NET} ssh ceos1 "Cli -p 15 -c \'show bgp summary\'"',
              check=False).stdout)
    if not up:
        failed("frr1 has no route to 10.0.1.0/24 after 90 s")
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 -W 1 10.0.3.10"', check=False)
    print(r.stdout)
    if " 0% packet loss" not in r.stdout:
        failed("hA does not reach hB: %s" % r.stdout)

    print(f"""
the network is left up. The CLI of Arista:
cloonix cli {NET} ssh ceos1
Cli -p 15

every BGP message between the two:
cloonix cli {NET} cnf frr1 eth0 sniff=on
cloonix cli {NET} sniff frr1 eth0 --dump tcp port 179
""")


guarded(main, ["hA", "ceos1", "frr1", "hB"])
