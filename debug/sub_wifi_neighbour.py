#!/usr/bin/env python3
"""sub_wifi_neighbour - an access point and its station of the net do not
feel the wifi containers of the peer that come and go. The kernel knows the
hostapd of an access point by its netlink port, made of its pid, with no look
at the namespace: the same port closed in a container of another net stopped
the access point without a word. So the pids of every container with radios
begin at a place of their own.
  pids       the pids lived in by the containers with radios of both nets do
             not meet, nor their netlink ports
  makers     the socket that made a radio, held as long as the radio, has a
             port no pid makes: a kernel takes the radio away at the close of
             any netlink socket of that port, in any container
  neighbour  on the peer, ROUNDS times, an access point and a station are
             made, join and are deleted: the one of the net keeps its
             carrier, its station and its answers
The module is the host's: loaded here with sudo when absent, the test is
skipped without it.

    ./sub_wifi_neighbour.py [net] [peer]          defaults: nemo mito
"""
import os
import time
from sublib import *

AP, STA = "tisubNbAp", "tisubNbSta"
AIR = "tisubnbair"
AP_IP, STA_IP = "192.168.78.1", "192.168.78.10"
ROUNDS = 2
AP_CONF = ("interface=wlan0\\ndriver=nl80211\\nssid=tisub-%s\\nhw_mode=g\\n"
           "channel=1\\nauth_algs=1\\n")
STA_CONF = "network={\\n    ssid=\"tisub-%s\"\\n    key_mgmt=NONE\\n}\\n"
# under it the pids of a host come back too soon for the ranges to be judged
LARGE = 1000000


def waited(net, what, node, cmd, word, log, secs=60):
    end = time.time() + secs
    while word not in ssh(node, cmd, net=net, check=False, quiet=True):
        if time.time() > end:
            raise Fail("%s on %s: %s, not after %d s:\n%s" % (
                node, net, what, secs,
                ssh(node, "tail -n 20 %s" % log, net=net, check=False)))
        time.sleep(0.5)


def pair_up(net):
    """An access point and its station on that net, joined."""
    for n in (AP, STA):
        add_cnt(n, "s", ("wlan=1",), net=net)
    for n in (AP, STA):
        wait_answer(n, net)
        must(cli("plug", n, "wlan0", AIR, net=net),
             "plug %s wlan0 %s on %s" % (n, AIR, net))
    ssh(AP, "printf '%s' > /etc/hostapd.conf" % (AP_CONF % net), net=net)
    ssh(AP, "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &",
        net=net, check=False)
    waited(net, "its access point up", AP, "cat /tmp/hostapd.log",
           "AP-ENABLED", "/tmp/hostapd.log")
    ssh(STA, "printf '%s' > /etc/wpa_wlan0.conf" % (STA_CONF % net), net=net)
    ssh(STA, "ip link set dev wlan0 up", net=net)
    ssh(STA, "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf "
             "-f /tmp/wpa_wlan0.log", net=net, check=False)
    waited(net, "its station joined", STA, "iw dev wlan0 link 2>&1",
           "Connected to", "/tmp/wpa_wlan0.log")


def pair_down(net):
    for n in (AP, STA):
        if in_topo(n, net):
            cli("del", n, net=net, quiet=True)
    for n in (AP, STA):
        wait_topo(n, False, net=net)


def lives(net, node):
    """The first pid of the container after its init, the last one given, and
    the pids its netlink ports are made of."""
    said = ssh(node, "ls /proc | grep '^[0-9]' | sort -n | sed -n 2p; "
                     "cat /proc/sys/kernel/ns_last_pid; echo ports; "
                     "cat /proc/net/netlink", net=net, quiet=True)
    head, table = said.split("ports", 1)
    ports = set()
    for line in table.splitlines()[2:]:
        f = line.split()
        if len(f) > 2 and f[1] == "16" and f[2].isdigit():
            ports.add(int(f[2]) % (1 << 22))
    first, last = [int(x) for x in head.split()[-2:]]
    return first, last, ports - {0}


def t_pids():
    top = int(open("/proc/sys/kernel/pid_max").read())
    seen = []
    for net in (NET, PEER):
        for n in (AP, STA):
            first, last, ports = lives(net, n)
            print("      %s of %s: pids %d to %d, netlink ports of the pids "
                  "%s" % (n, net, first, last, sorted(ports)))
            for who, a, b, p in seen:
                if p & ports or (top > LARGE and first <= b and a <= last):
                    raise Fail("%s of %s lives in the pids %d to %d, %s in %d "
                               "to %d, ports of the same pids %s: the end of "
                               "one may stop the access point of the other"
                               % (n, net, first, last, who, a, b,
                                  sorted(p & ports)))
            seen.append(("%s of %s" % (n, net), first, last, ports))


def t_makers():
    if TOY or not sudo_ok():
        raise Skip("the namespace of the radios is read with sudo")
    for net in (NET, PEER):
        said = must(sudo("nsenter", "--net=/run/netns/cloonix_%s" % net,
                         "cat", "/proc/net/netlink"), "its netlink table")
        ports = [int(line.split()[2]) for line in said.splitlines()[1:]
                 if line.split()[1] == "16"]
        bad = [p for p in ports if 0 < p < 1 << 22
               and not os.path.isdir("/proc/%d" % p)]
        print("      %s: %d ports, those of a pid that is no more: %s"
              % (net, len(ports), bad))
        if bad:
            raise Fail("the radios of %s are held by the netlink ports %s, "
                       "pids that are free: one of these pids in any "
                       "container takes the radio away" % (net, bad))


def alive(when):
    carrier = ssh(AP, "cat /sys/class/net/wlan0/carrier 2>&1", check=False,
                  quiet=True).split()
    if "1" not in carrier[-1:]:
        raise Fail("%s: the access point of %s has no carrier, stopped with "
                   "no word of its hostapd:\n%s" % (when, AP, ssh(
                       AP, "ip link show wlan0; tail -n 5 /tmp/hostapd.log",
                       check=False)))
    if "Station" not in ssh(AP, "iw dev wlan0 station dump", check=False,
                            quiet=True):
        raise Fail("%s: %s has lost its station" % (when, AP))
    if not ping(STA, AP_IP, 5, check=False):
        raise Fail("%s: %s does not answer %s any more" % (when, AP, STA))


def t_neighbour():
    for node, addr in ((AP, AP_IP), (STA, STA_IP)):
        ssh(node, "ip addr add %s/24 dev wlan0" % addr)
    end = time.time() + 30
    while not ping(STA, AP_IP, 3, check=False):
        if time.time() > end:
            raise Fail("%s does not ping %s before anything" % (STA, AP))
    for i in range(ROUNDS):
        if i:
            pair_up(PEER)
        alive("round %d, %s has its pair" % (i + 1, PEER))
        pair_down(PEER)
        alive("round %d, %s has deleted its pair" % (i + 1, PEER))


def sub_wifi_neighbour():
    if not module_loaded():
        raise Skip("no wifi on this host")
    for net in (NET, PEER):
        pair_down(net)
    try:
        for net in (NET, PEER):
            pair_up(net)
        steps(t_pids, t_makers, t_neighbour)
    finally:
        for net in (NET, PEER):
            pair_down(net)


if __name__ == "__main__":
    run("wifi_neighbour", sub_wifi_neighbour)
