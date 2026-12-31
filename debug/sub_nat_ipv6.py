#!/usr/bin/env python3
"""sub_nat_ipv6 - the nat in ipv6, whatever the host has: one with no ipv6
gets, for the test, an address and a route on its lo, that lead nowhere (sudo,
taken away at the end).

    C, D -- LAN -- nat -- the host

  address    C has an address of the /64 of the host and a route by itself, 20 s
             at most; D too, and the two reach each other
  gateway    the address of the router, link-local, is the loopback of the host
  tcp        5 MB each way with a server at the address of the host, whole; a
             closed port refuses at once
  udp        a datagram of 4000 bytes there and back, in fragments; a port with
             nobody behind says so
  ping       the host by its address, up to 1452 bytes, the most of 1500
  published  a client of the host by ::1, seen by the guest as 10.117.0.1
  dhcp       a dhcp of ipv6 asked: the address of the host for the first who
             asks, none for the next, the name servers for both
"""
import hashlib
import socket
import threading
import time

from sublib import *

C, D, N, L = "tisubN6C", "tisubN6D", "tisubN6n", "tisubN6l"
FAR, MINE = "2001:4860:4860::8888", "fd6a:6a:6a:6a::1"
BIG = 5000000
HOST = None

# a solicit with a rapid commit then an information request: what each gives
DHCP6 = r'''
import re, socket, struct
def ask(kind, opts):
    s = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    s.settimeout(5)
    s.bind(("", 546))
    s.sendto(bytes([kind, 1, 2, 3]) + opts,
             ("ff02::1:2", 547, 0, socket.if_nametoindex("eth0")))
    b = s.recv(2000)
    s.close()
    got, i = {}, 4
    while i + 4 <= len(b):
        k, n = struct.unpack("!HH", b[i:i + 4])
        got[k] = b[i + 4:i + 4 + n]
        i += 4 + n
    ia, dns = got.get(3, b""), got.get(23, b"")
    addr = socket.inet_ntop(10, ia[16:32]) if ia[12:14] == b"\0\5" else "none"
    dns = [socket.inet_ntop(10, dns[j:j + 16]) for j in range(0, len(dns), 16)]
    return "%d %s %s" % (b[0], addr, ",".join(dns))
mac = bytes.fromhex(open("/sys/class/net/eth0/address").read().replace(":", ""))
cid = struct.pack("!HHHH", 1, 10, 3, 1) + mac
print(ask(1, cid + struct.pack("!HHIII", 3, 12, 1, 0, 0) + b"\0\x0e\0\0"))
print(ask(11, cid))
'''


def host_address():
    """what the host writes from to the ipv6 internet, "" for none"""
    try:
        with socket.socket(socket.AF_INET6, socket.SOCK_DGRAM) as u:
            u.connect((FAR, 53))
            ip = u.getsockname()[0]
    except OSError:
        return ""
    return "" if ip.startswith("fe80") or ip == "::1" else ip


def host_ipv6(on):
    if on:
        for cmd in (("addr", "add", MINE + "/128", "dev", "lo", "nodad"),
                    ("route", "add", FAR + "/128", "dev", "lo", "src", MINE)):
            r = sudo("ip", "-6", *cmd)
            if r.returncode:
                raise Skip("no ipv6 on this host: ip -6 %s: %s"
                           % (" ".join(cmd), r.stderr.strip()))
    else:
        sudo("ip", "-6", "route", "del", FAR + "/128", "dev", "lo")
        sudo("ip", "-6", "addr", "del", MINE + "/128", "dev", "lo")


def own(node):
    """its global address, "" as long as it has none"""
    w = ssh(node, "ip -6 -o addr show dev eth0 scope global -tentative",
            quiet=True, check=False).split()
    return w[3].split("/")[0] if len(w) > 3 else ""


def server(serve, addr, kind=socket.SOCK_STREAM):
    """the port of a server of the host for one client, its thread"""
    s = socket.socket(socket.AF_INET6, kind)
    s.bind((addr, 0))
    s.settimeout(60)
    if kind == socket.SOCK_STREAM:
        s.listen(1)

    def one():
        try:
            with s:
                if kind == socket.SOCK_STREAM:
                    c = s.accept()[0]
                    with c:
                        c.settimeout(60)
                        serve(c)
                else:
                    serve(s)
        except OSError as err:
            print("      the server of the host: %s" % err)

    threading.Thread(target=one, daemon=True).start()
    return s.getsockname()[1]


def t_address():
    net = socket.inet_pton(socket.AF_INET6, HOST)[:8]
    for node in (C, D):
        if not until(lambda: own(node), 20):
            raise Fail("%s has no global ipv6 after 20 s:\n%s"
                       % (node, ssh(node, "ip -6 addr; ip -6 route",
                                    check=False)))
        ip = own(node)
        if socket.inet_pton(socket.AF_INET6, ip)[:8] != net:
            raise Fail("%s has %s, the host %s" % (node, ip, HOST))
        if " via fe80:" not in ssh(node, "ip -6 route show default"):
            raise Fail("%s has no default route in ipv6" % node)
    other = own(D)
    ssh(C, "ping -6 -c 2 -i 0.2 -W 3 %s" % other)
    seen = ssh(C, "ip -6 neigh show %s" % other)
    mac = ssh(D, "cat /sys/class/net/eth0/address").strip()
    if mac not in seen:
        raise Fail("%s for %s is %r, its mac is %s" % (C, D, seen, mac))
    print("      %s: %s, %s: %s, the host: %s" % (C, own(C), D, other, HOST))


def t_gateway():
    gw = ssh(C, "ip -6 route show default").split(" via ")[1].split()[0]
    ssh(C, "ping -6 -c 2 -i 0.2 -W 3 %s%%eth0" % gw)
    port = server(lambda c: c.sendall(b"hello\n"), "::1")
    got = ssh(C, "timeout 20 bash -c 'read l < /dev/tcp/%s%%eth0/%d; echo $l'"
              % (gw, port), check=False).strip()
    if got != "hello":
        raise Fail("a server on ::1 of the host, by %s: %r" % (gw, got))


def t_tcp():
    data = os.urandom(BIG)
    want = hashlib.md5(data).hexdigest()
    down = server(lambda c: c.sendall(data), HOST)
    got = ssh(C, "timeout 60 bash -c 'cat < /dev/tcp/%s/%d | md5sum'"
              % (HOST, down), check=False, timeout=90).split()
    if got[:1] != [want]:
        raise Fail("%d bytes of the host: %s, %s wanted" % (BIG, got, want))
    came = hashlib.md5()

    def take(c):
        n = 0
        while n < BIG:
            b = c.recv(65536)
            if not b:
                break
            came.update(b)
            n += len(b)
        c.sendall(b"%d\n" % n)

    up = server(take, HOST)
    got = ssh(C, "timeout 60 bash -c 'exec 3<>/dev/tcp/%s/%d; head -c %d "
                 "/dev/urandom | tee >(md5sum >&2) >&3; head -1 <&3' 2>&1"
              % (HOST, up, BIG), check=False, timeout=90).split()
    if str(BIG) not in got or came.hexdigest() not in got:
        raise Fail("%d bytes to the host: %s, it has %s"
                   % (BIG, got, came.hexdigest()))
    t0 = time.time()
    got = ssh(C, "timeout 10 bash -c 'exec 3<>/dev/tcp/%s/%d' 2>&1; true"
              % (HOST, host_port_free()), check=False)
    if "refused" not in got or time.time() - t0 > 5:
        raise Fail("a closed port of the host: %r in %.1f s"
                   % (got, time.time() - t0))


def t_udp():
    def back(u):
        data, who = u.recvfrom(65536)
        u.sendto(data[::-1], who)

    port = server(back, HOST, socket.SOCK_DGRAM)
    got = ssh(C, "timeout 20 bash -c 'exec 3<>/dev/udp/%s/%d; "
                 "printf ba >&3; head -c 2 <&3'" % (HOST, port),
              check=False).strip()
    if got != "ab":
        raise Fail("a datagram there and back: %r" % got)
    port = server(lambda u: u.sendto(b"x" * 4000, u.recvfrom(10)[1]), HOST,
                  socket.SOCK_DGRAM)
    got = ssh(C, "timeout 20 bash -c 'exec 3<>/dev/udp/%s/%d; echo a >&3; "
                 "head -c 4000 <&3 | wc -c'" % (HOST, port),
              check=False).strip()
    if got != "4000":
        raise Fail("a datagram of 4000 bytes: %r came" % got)
    need_in(C, "python3")
    got = ssh(C, "python3 -c 'import socket\n"
                 "u = socket.socket(10, 2); u.settimeout(5)\n"
                 "u.connect((\"%s\", %d)); u.send(b\"a\")\n"
                 "try:\n  print(u.recv(9))\nexcept OSError as e:\n  print(e)'"
              % (HOST, host_port_free()), check=False)
    if "refused" not in got:
        raise Fail("a udp port of the host with nobody behind: %r" % got)


def t_ping():
    if not ping(C, HOST, 1, check=False):
        raise Skip("%s does not answer through the nat (net.ipv4."
                   "ping_group_range ?)" % HOST)
    for size in (56, 1452):
        out = ssh(C, "ping -6 -M do -c 3 -i 0.2 -W 3 -s %d %s" % (size, HOST),
                  check=False)
        if " 0% packet loss" not in out:
            raise Fail("ping -s %d in ipv6:\n%s" % (size, out[-400:]))


def t_published():
    need_in(C, "python3")
    port = host_port_free()
    address(C, 0, "10.117.0.10/24")
    ping(C, "10.117.0.1", 2)
    must(cli("cnf", N, "publish=%d:7009" % port), "cnf publish")
    ssh(C, "python3 -c 'import socket\n"
           "s = socket.create_server((\"\", 7009))\nwhile 1:\n  c, a = s.accept(); c.sendall(a[0].encode()); c.close()' "
           "> /dev/null 2>&1 < /dev/null &", quiet=True)
    got, end = b"", time.time() + 20
    while not got and time.time() < end:
        try:
            with socket.create_connection(("::1", port), timeout=10) as s:
                got = s.recv(100)
        except OSError:
            time.sleep(0.3)
    if got != b"10.117.0.1":
        raise Fail("a client by ::1 of a published port is seen as %r" % got)
    must(cli("cnf", N, "publish=none"), "cnf publish=none")


def t_dhcp():
    need_in(C, "python3")
    for node, ip in ((C, HOST), (D, "none")):
        ssh(node, "cat > /tmp/dhcp6.py << 'E'\n%s\nE" % DHCP6, quiet=True)
        got = ssh(node, "python3 /tmp/dhcp6.py 2>&1", check=False).split("\n")
        dns = got[0].split()[-1:]
        if got[:2] != ["7 %s %s" % (ip, dns[0] if dns else "")] + \
                ["7 none %s" % (dns[0] if dns else "")] or ":" not in dns[0]:
            raise Fail("%s, the address %s and name servers wanted: %s"
                       % (node, ip, got))
        print("      %s: %s" % (node, got[0]))


def sub_nat_ipv6():
    global HOST
    clean(N, C, D)
    HOST = host_address()
    lent = not HOST
    if lent and not sudo_ok():
        raise Skip("this host has no ipv6 and no passwordless sudo lends one")
    try:
        if lent:
            host_ipv6(True)
            HOST = MINE
        must(cli("add", "nat", N), "add nat")
        wait_topo(N, True)
        must(cli("plug", N, L), "plug nat")
        for node in (C, D):
            add_cnt(node, "v", rootfs=FLOW_ROOTFS)
            must(cli("plug", node, "eth0", L), "plug %s" % node)
        for node in (C, D):
            wait_answer(node)
            if ssh(node, "cat /proc/sys/net/ipv6/conf/eth0/disable_ipv6",
                   check=False).strip() != "0":
                raise Skip("no ipv6 in the containers")
            ssh(node, "ip link set dev eth0 up")
        steps(t_address, t_gateway, t_tcp, t_udp, t_ping, t_published, t_dhcp)
        for node in (C, D, N):
            delete(node)
    finally:
        clean(N, C, D)
        if lent:
            host_ipv6(False)


if __name__ == "__main__":
    run("the nat in ipv6", sub_nat_ipv6)
