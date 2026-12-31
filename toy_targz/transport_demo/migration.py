#!/usr/bin/env python3
r"""migration - a NAT changes the address of a download: TCP dies, QUIC follows.

    ./migration.py [net]     the net defaults to nemo

A TCP connection is its four numbers, the two addresses and the two ports:
change one and it is another connection. A QUIC connection is its
connection ids: a packet from a new address that carries a known id is the
same connection, the server checks the new path with PATH_CHALLENGE and
moves there, RFC 9000 section 9. Here the address changes under the client
the commonest way, a NAT rebinding: nat, the router of client, maps it to
10.0.2.1, then, its mapping dropped, to 10.0.2.3, in the middle of a
download of 3 MB through a cable of 200 kB/s.
https://www.rfc-editor.org/rfc/rfc9000#section-9

    client 10.0.1.2 -- lan1 -- nat 10.0.1.1 | 10.0.2.1, 10.0.2.3 -- lan2 --
                         [cable 200 kB/s, 20 ms] -- lan3 -- server 10.0.2.2
                                       http tcp 8080, HTTP/3 udp 443 (aioquic)

  ACT 1  curl downloads over TCP; 5 s in, nat changes its source address
         and forgets its mappings: the server knows no connection from
         10.0.2.3, the download stalls and curl gives up, the file short.
  ACT 2  quicdemo.py downloads by HTTP/3, a PING every half second as
         clients do to keep their mapping; the same rebinding 5 s in: the
         next PING leaves from 10.0.2.3, the server sees the connection id
         it knows, validates the new path, and the file arrives whole.
  ACT 3  the log of the server: one connection, two addresses.

Image: transport_trixie (python3-aioquic, curl, nftables, conntrack)
Size:  3 containers, 3 lans, 1 a2b

THE PACKET TO CATCH
-------------------
    cloonix cli nemo cnf server eth0 sniff=on
    cloonix cli nemo sniff server eth0 --dump "udp port 443 and host 10.0.2.3"

  The first datagram from 10.0.2.3, then the PATH_CHALLENGE of the server,
  in a short header packet, and its PATH_RESPONSE: encrypted, seen by the
  dump only by their sizes and their timing. The webshark of lan3 opens
  them with the secrets quicdemo.py sends: quic.frame_type == 0x1a.
"""
import os
import sys
import threading
import time

# What every demo shares is in demos/lib/demolib.py, toylib.py, translib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import NET, hold, ssh, step, story
from translib import (
    cable, cable_set, certificate, forwarding, install, json_of, opening,
    proof, say, until, verdict)

HISTORY = """\
NAT came in 1994, RFC 1631 of Kjeld Egevang and Paul Francis, as a stopgap
until IPv6; it stayed, and it forgets a UDP mapping after a few tens of
seconds of silence. Connection migration was in the first QUIC of Jim
Roskind at Google, for phones moving from wifi to cellular; RFC 9000 kept
it, with the PATH_CHALLENGE that keeps a spoofed address from stealing a
connection.
"""

ROOTFS_CHOICES = ("transport_trixie",)
TOOL = "python3 curl nft conntrack"

CLIENT, NAT, SERVER, CABLE = "client", "nat", "server", "cable"
ALL = (CLIENT, NAT, SERVER)
WIRING = {
    CLIENT: [(0, "lan1", "10.0.1.2/24")],
    NAT: [(0, "lan1", "10.0.1.1/24"), (1, "lan2", "10.0.2.1/24")],
    SERVER: [(0, "lan3", "10.0.2.2/24")],
}
GATEWAY = {CLIENT: "10.0.1.1"}
LAYOUT = {CLIENT: (-480, 120), "lan1": (-320, 120), NAT: (-160, 120),
          "lan2": (0, 120), CABLE: (160, 120), "lan3": (320, 120),
          SERVER: (480, 120)}
ETHS = {(CLIENT, "eth0"): 90, (NAT, "eth0"): 270, (NAT, "eth1"): 90,
        (SERVER, "eth0"): 270, (CABLE, "A"): 270, (CABLE, "B"): 90}
CARD = r"""
    client -- nat 10.0.2.1, then 10.0.2.3 -- [ 200 kB/s ] -- server
  Rebinding under a download: TCP is cut, QUIC moves to the new path.
"""
SIZE = 3000000
FIRST = ("nft flush chain ip nat post; nft add rule ip nat post oifname "
         "eth1 snat to 10.0.2.1; conntrack -F 2>/dev/null; true")
REBIND = ("nft flush chain ip nat post; nft add rule ip nat post oifname "
          "eth1 snat to 10.0.2.3; conntrack -D -p udp 2>/dev/null; "
          "conntrack -D -p tcp 2>/dev/null; true")


def rebind_later(seconds):
    """REBIND on nat, seconds from now, in a thread."""
    def later():
        time.sleep(seconds)
        ssh(NAT, REBIND, check=False)
    t = threading.Thread(target=later)
    t.start()
    return t


def main():
    opening()
    cable(CABLE, "lan2", "lan3")
    cable_set(CABLE, "both", rate=200, delay=20)

    step("nat: 10.0.2.1 and 10.0.2.3, a masquerade toward the server")
    forwarding(NAT)
    ssh(NAT, "ip addr add 10.0.2.3/24 dev eth1")
    ssh(NAT, "nft add table ip nat; nft add chain ip nat post "
             "{ type nat hook postrouting priority 100 \\; }")
    ssh(NAT, FIRST)

    step("server: a file of 3 MB over http and over HTTP/3")
    certificate(SERVER)
    install(SERVER, "quicdemo.py")
    install(CLIENT, "quicdemo.py")
    ssh(SERVER, "mkdir -p /srv/files; head -c %d /dev/urandom > /srv/files/big"
                % SIZE)
    want = ssh(SERVER, "sha256sum /srv/files/big").split()[0]
    ssh(SERVER, "cd /srv/files && nohup python3 -m http.server 8080 "
                "</dev/null >/var/log/http.log 2>&1 &")
    ssh(SERVER, "nohup python3 /root/quicdemo.py serve /root/cert.pem "
                "/root/key.pem 443 /srv/files /var/log/quic.log "
                "</dev/null >/var/log/quic.out 2>&1 &")
    until(lambda: "8080" in ssh(SERVER, "ss -tlnH sport = 8080", check=False),
          20, 1)
    ok_path = " 0% packet loss" in ssh(CLIENT, "ping -c 2 -W 2 10.0.2.2",
                                      check=False)
    hold()

    step("act 1: a download over TCP, nat rebinds 5 s in")
    t = rebind_later(5)
    tcp = ssh(CLIENT, "curl -sS -o /root/big.tcp --speed-limit 1000 "
                      "--speed-time 6 -w '%{size_download}' "
                      "http://10.0.2.2:8080/big 2>&1; true", check=False)
    t.join()
    tcp_bytes = int(tcp.split()[-1]) if tcp.split() and \
        tcp.split()[-1].isdigit() else 0
    proof("curl over TCP:", tcp.strip())
    say("%d bytes of %d arrived" % (tcp_bytes, SIZE))
    hold()

    step("act 2: a download by HTTP/3, nat rebinds 5 s in")
    ssh(NAT, FIRST)
    ssh(SERVER, "rm -f /var/log/quic.log")
    t = rebind_later(5)
    quic = json_of(CLIENT, "python3 /root/quicdemo.py get 10.0.2.2 443 /big "
                           "/root/big.quic /root/ticket") or {}
    t.join()
    got = ssh(CLIENT, "sha256sum /root/big.quic", check=False).split()
    proof("quicdemo.py get, by HTTP/3:", str(quic))
    proof("the file:", "sha256 sent     %s\nsha256 received %s"
          % (want, got[0] if got else "-"))
    hold()

    step("act 3: what the server saw")
    log = ssh(SERVER, "cat /var/log/quic.log", check=False)
    peers = [l for l in log.split("\n") if '"peer"' in l]
    proof("server, /var/log/quic.log, the addresses of the client:",
          "\n".join(peers))
    cids = set(l.split('"cid": "')[1].split('"')[0] for l in peers
               if '"cid": "' in l)
    hold()

    verdict([("client reaches server through nat", ok_path),
             ("TCP: the download stopped short", 0 < tcp_bytes < SIZE),
             ("QUIC: the file arrived whole",
              quic.get("bytes") == SIZE and bool(got) and got[0] == want),
             ("the server saw 10.0.2.1, then 10.0.2.3",
              "10.0.2.1:" in log and "10.0.2.3:" in log),
             ("one connection id for the two addresses", len(cids) == 1)])
    story("""
the network is left up. Things to try:

the mappings of nat, conntrack -L
cloonix cli %s ssh nat "conntrack -L"
a rebinding by hand during a download by HTTP/3
cloonix cli %s ssh nat "%s"
""" % (NET, NET, REBIND))


main()
