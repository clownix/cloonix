#!/usr/bin/env python3
r"""lab_srlinux - a router of Nokia and one of FRRouting speak BGP.

    ./lab_srlinux.py [net]         the net defaults to nemo

  hA ---- l1 ---- srl1 ---- l2 ---- frr1 ---- l3 ---- hB
  10.0.1.10   .1 AS 65001 .1    .2 AS 65002 .1   10.0.3.10

srl1 is the SR Linux that Nokia puts in its switches of data centre. hA and hB
reach each other only when the two routers have told their networks by BGP.

  eth0 of srl1 is its port ethernet-1/1, eth1 is ethernet-1/2.

Images: srlinux, got by ./get_srlinux.sh when bulk has it not, and frr_trixie
Size:   4 containers, 3 lans, about 2 GB of memory for srl1

THE PACKET TO CATCH
-------------------
  BGP is tcp 179:

    cloonix cli nemo cnf frr1 eth0 sniff=on
    cloonix cli nemo sniff frr1 eth0 --dump tcp port 179
"""
from vendorlab import COMMON, report, vendor_image
from demolib import (
    NET, erase_net, failed, frr_setup, guarded, need_image, put, run, step,
    wait_answer, wait_said)

# As typed in its CLI after "enter candidate". A router speaking eBGP gives
# and takes no route without a policy: this one is "all of them".
SRL1 = """\
set / interface ethernet-1/1 admin-state enable
set / interface ethernet-1/1 subinterface 0 admin-state enable
set / interface ethernet-1/1 subinterface 0 ipv4 admin-state enable
set / interface ethernet-1/1 subinterface 0 ipv4 address 10.0.1.1/24
set / interface ethernet-1/2 admin-state enable
set / interface ethernet-1/2 subinterface 0 admin-state enable
set / interface ethernet-1/2 subinterface 0 ipv4 admin-state enable
set / interface ethernet-1/2 subinterface 0 ipv4 address 10.0.2.1/24
set / network-instance default interface ethernet-1/1.0
set / network-instance default interface ethernet-1/2.0
set / routing-policy policy all statement 10 action policy-result accept
set / network-instance default protocols bgp admin-state enable
set / network-instance default protocols bgp autonomous-system 65001
set / network-instance default protocols bgp router-id 10.0.2.1
set / network-instance default protocols bgp afi-safi ipv4-unicast admin-state enable
set / network-instance default protocols bgp group ebgp export-policy all
set / network-instance default protocols bgp group ebgp import-policy all
set / network-instance default protocols bgp neighbor 10.0.2.2 admin-state enable
set / network-instance default protocols bgp neighbor 10.0.2.2 peer-as 65002
set / network-instance default protocols bgp neighbor 10.0.2.2 peer-group ebgp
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

# written by SR Linux once its management server takes a configuration
READY = "/etc/opt/srlinux/devices/app_ephemeral.mgmt_server.ready_for_config"


def main():
    step("checking the server and the images")
    vendor_image("srlinux", "get_srlinux.sh")
    need_image("frr_trixie")
    erase_net()

    step("placing, creating and cabling the four machines")
    run(f"""
cloonix cli {NET} cnf hA x=-450 y=0
cloonix cli {NET} cnf l1 x=-300 y=0
cloonix cli {NET} cnf srl1 x=-150 y=0
cloonix cli {NET} cnf l2 x=0 y=0
cloonix cli {NET} cnf frr1 x=150 y=0
cloonix cli {NET} cnf l3 x=300 y=0
cloonix cli {NET} cnf hB x=450 y=0
cloonix cli {NET} add cnt srl1 eth=2 srlinux
cloonix cli {NET} add cnt frr1 eth=2 frr_trixie
cloonix cli {NET} add cnt hA eth=1 frr_trixie
cloonix cli {NET} add cnt hB eth=1 frr_trixie
cloonix cli {NET} plug hA eth0 l1
cloonix cli {NET} plug srl1 eth0 l1
cloonix cli {NET} plug srl1 eth1 l2
cloonix cli {NET} plug frr1 eth0 l2
cloonix cli {NET} plug frr1 eth1 l3
cloonix cli {NET} plug hB eth0 l3
""")
    for name in ("hA", "srl1", "frr1", "hB"):
        wait_answer(name)
    run(f"""
cloonix cli {NET} cnf hA eth0 ip=10.0.1.10/24 gw=10.0.1.1
cloonix cli {NET} cnf hB eth0 ip=10.0.3.10/24 gw=10.0.3.1
cloonix cli {NET} cnf frr1 eth0 ip=10.0.2.2/24
cloonix cli {NET} cnf frr1 eth1 ip=10.0.3.1/24
cloonix cli {NET} ssh frr1 "sysctl -w net.ipv4.ip_forward=1"
""")

    step("act 1: SR Linux starts, one to three minutes")
    ready, said = wait_said(f'cloonix cli {NET} ssh srl1 "cat {READY}"',
                            "loaded initial configuration", 300)
    if not ready:
        report("srl1", ("cat /var/log/cloonix_start.log",
                        "cat /tmp/topology.yml",
                        "ls -la /var/log/srlinux /var/log/srlinux/*",
                        "tail -n 40 /var/log/srlinux/stdout/*",
                        "tail -n 40 /var/log/srlinux/debug/*") + COMMON)
    r = run(f'cloonix cli {NET} ssh hA "ping -c 3 -W 1 10.0.3.10"', check=False)
    if "100% packet loss" not in r.stdout:
        failed("hA reaches hB before any configuration: %s" % r.stdout)

    step("act 2: the configuration of the two routers")
    put("srl1", "/tmp/lab.cfg", SRL1)
    print(run(f'cloonix cli {NET} ssh srl1 "su -s /bin/bash admin -c '
              f'\'/opt/srlinux/bin/sr_cli -ed < /tmp/lab.cfg\'"').stdout)
    print(run(f'cloonix cli {NET} ssh srl1 '
              f'"/opt/srlinux/bin/sr_cli -ed commit save"').stdout)
    frr_setup("frr1", ["bgpd"], FRR1)

    step("act 3: BGP between Nokia and FRRouting")
    up, said = wait_said(f'cloonix cli {NET} ssh frr1 "ip route show proto bgp"',
                         "10.0.1.0/24", 90)
    print(said)
    print(run(f'cloonix cli {NET} ssh frr1 "vtysh -c \'show bgp summary\'"',
              check=False).stdout)
    print(run(f'cloonix cli {NET} ssh srl1 "/opt/srlinux/bin/sr_cli show '
              f'network-instance default protocols bgp neighbor"',
              check=False).stdout)
    if not up:
        failed("frr1 has no route to 10.0.1.0/24 after 90 s")
    r = run(f'cloonix cli {NET} ssh hA "ping -c 5 -W 1 10.0.3.10"', check=False)
    print(r.stdout)
    if " 0% packet loss" not in r.stdout:
        failed("hA does not reach hB: %s" % r.stdout)

    print(f"""
the network is left up. The CLI of Nokia:
cloonix cli {NET} ssh srl1
/opt/srlinux/bin/sr_cli

every BGP message between the two:
cloonix cli {NET} cnf frr1 eth0 sniff=on
cloonix cli {NET} sniff frr1 eth0 --dump tcp port 179
""")


guarded(main, ["hA", "srl1", "frr1", "hB"])
