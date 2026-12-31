#!/usr/bin/env python3
"""sub_nat_tcp - what the nat of cloonix owes its guest, the tcp of the
kernel answering it, in a network namespace of the nat.

    guest -- LG -- a2b -- LN -- nat -- the host, by 10.117.0.1

  refused    a closed port of the host refuses at once, no timeout
  many       200 connections open at one time, each answered
  urgent     an urgent byte, each way, holds nothing up: it comes as the
             others, a telnet sends one at each ctrl-c
  churn      36000 connections made and closed in a row, more than the nat
             keeps at one time: none waits for the room of those that ended
  half       the guest ends its side after its request, as nc -N or a pipe
             does: the host has it whole, and its answer comes back after it
  reset      a tcp cut by a reset, by either end, is one at the other: a file
             cut short does not pass for a whole one
  datagram   a datagram of 4000 bytes comes whole, in fragments
  closed     a udp port of the host with nobody behind says so at once, the
             server that comes back is heard by the same socket
  ping       through the nat to the address of the host on its network, up to
             1472 bytes, the most a frame of 1500 carries, the one everybody
             types to look for the mtu of a path
  dhcp       the address of the guest, and the nameservers of the host, three
             at most, the one on 127.0.0.1 by the gateway
  nameserver the host goes to another network, its nameserver is another:
             the guest that keeps the address the dhcp gave it is answered by
             the new one, in udp and in tcp; no other port follows
  publish    ports added, moved to another address of the host and taken
             while a flow goes through one of them: the flow is not cut
  published  a udp port: two clients of the host at once, each has its own
             answers; a tcp port with no server behind it yet: its client is
             closed at once, served once the server is there
  slow       5 MB down behind 10 Mbit/s and 100 ms each way: the 4 s of the
             rate and a start, 12 s at most
"""
import os
import shutil
import socket
import sys
import threading
import time

from sublib import *

C = "tisubNtC"
N, T, LG, LN = "tisubNtN", "tisubNtT", "tisubNtg", "tisubNtn"
GW = "10.117.0.1"
MANY = 200
SLOW_MB, SLOW_SECS = 5, 12
CHURN, CHURN_BY, CHURN_SECS = 36000, 4, 60

# a discover, its options 53 and the end; of the offer the address, option 6
DHCP = r'''use Socket;
socket(S, PF_INET, SOCK_DGRAM, 0);
setsockopt(S, SOL_SOCKET, SO_BROADCAST, 1);
bind(S, sockaddr_in(68, INADDR_ANY)) or die "bind: $!";
open(F, "/sys/class/net/eth0/address"); $m = <F>; $m =~ s/[:\n]//g;
$p = pack("C4Nn2N4", 1, 1, 6, 0, 7, 0, 0, 0, 0, 0, 0) . pack("H12", $m)
     . ("\0" x 202) . pack("NC4", 0x63825363, 53, 1, 1, 255);
send(S, $p, 0, sockaddr_in(67, inet_aton("255.255.255.255"))) or die "$!";
$r = ""; vec($r, fileno(S), 1) = 1;
select($r, undef, undef, 5) or die "no offer";
recv(S, $b, 1500, 0); @a = (substr($b, 16, 4));
for ($i = 240; ($t = ord(substr($b, $i, 1))) != 255; $i += 2 + $l)
  { $l = ord(substr($b, $i + 1, 1));
    push(@a, unpack("(a4)*", substr($b, $i + 2, $l))) if ($t == 6); }
print join(" ", map { inet_ntoa($_) } @a);'''

# datagrams to a closed port until its refusal is told, their number, then one
# a half second until an answer
CLOSED = r'''use Socket; $| = 1;
socket(S, PF_INET, SOCK_DGRAM, 0);
connect(S, sockaddr_in($ARGV[0], inet_aton("10.117.0.1")));
$e = "nothing"; $n = 0;
for (1..20) { $n++; if (!defined(send(S, "a", 0))) { $e = $!; last; }
  $r = ""; vec($r, fileno(S), 1) = 1;
  if (select($r, undef, undef, 0.5) && !defined(recv(S, $b, 100, 0)))
    { $e = $!; last; } }
print "$e $n\n";
for (1..40) { send(S, "a", 0); $r = ""; vec($r, fileno(S), 1) = 1;
  if (select($r, undef, undef, 0.5) && defined(recv(S, $b, 100, 0)))
    { print "$b\n"; exit; } }
print "no answer\n";'''

# what comes in udp 7007 and in tcp 7008, given back between < and >
ECHO = r'''use Socket;
socket(U, PF_INET, SOCK_DGRAM, 0); bind(U, sockaddr_in(7007, INADDR_ANY));
socket(T, PF_INET, SOCK_STREAM, 0); setsockopt(T, SOL_SOCKET, SO_REUSEADDR, 1);
bind(T, sockaddr_in(7008, INADDR_ANY)); listen(T, 5);
while (1) { $r = ""; vec($r, fileno(U), 1) = 1; vec($r, fileno(T), 1) = 1;
  select($r, undef, undef, undef);
  if (vec($r, fileno(U), 1)) { $a = recv(U, $b, 2000, 0);
    send(U, "<$b>", 0, $a) if defined($a); }
  if (vec($r, fileno(T), 1)) { accept(C, T); sysread(C, $b, 100); chomp $b;
    syswrite(C, "<$b>"); close(C); } }'''


def listener(back):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 0))
    s.listen(back)
    s.settimeout(60)
    return s, s.getsockname()[1]


def t_refused():
    port = host_port_free()
    t0 = time.time()
    out = ssh(C, "timeout 10 bash -c 'exec 3<>/dev/tcp/%s/%d' 2>&1; true"
              % (GW, port), check=False)
    took = time.time() - t0
    if "refused" not in out:
        raise Fail("a closed port of the host does not refuse: %r" % out)
    if took > 5:
        raise Fail("a closed port of the host refuses in %.1f s" % took)
    print("      a closed port refuses in %.1f s" % took)


def t_many():
    srv, port = listener(MANY)
    err = []

    def serve():
        held = []
        try:
            # answered when all are there: they are open at one time
            while len(held) < MANY:
                held.append(srv.accept()[0])
            for c in held:
                c.sendall(b"hello\n")
        except OSError as e:
            err.append("%d of %d came: %s" % (len(held), MANY, e))
        finally:
            for c in held:
                c.close()
            srv.close()

    th = threading.Thread(target=serve, daemon=True)
    th.start()
    t0 = time.time()
    out = ssh(C, "for i in {1..%d}; do (exec 3<>/dev/tcp/%s/%d; "
                 "read -t 60 l <&3; echo $l) & done; wait"
              % (MANY, GW, port), timeout=120, check=False)
    th.join(10)
    nb = out.split().count("hello")
    if err or nb != MANY:
        raise Fail("%d connections at one time, %d answered %s"
                   % (MANY, nb, " ".join(err)))
    print("      %d connections at one time in %.1f s"
          % (MANY, time.time() - t0))


def t_urgent():
    need_in(C, "perl")
    srv, port = listener(1)
    came = []

    def serve():
        try:
            c, _ = srv.accept()
            with c:
                c.settimeout(8)
                for data, how in ((b"123", 0), (b"4", socket.MSG_OOB),
                                  (b"567", 0)):
                    c.send(data, how)
                    time.sleep(0.1)
                while True:
                    came.append(c.recv(100))
                    if not came[-1]:
                        break
        except OSError as e:
            came.append(str(e).encode())
        finally:
            srv.close()

    th = threading.Thread(target=serve, daemon=True)
    th.start()
    out = ssh(C, "timeout 10 perl -MSocket -e 'socket(S, PF_INET, "
                 "SOCK_STREAM, 0); connect(S, sockaddr_in(%d, "
                 "inet_aton(\"%s\"))) or die; syswrite(S, \"abc\"); "
                 "send(S, \"d\", MSG_OOB); select(undef, undef, undef, 0.1); "
                 "syswrite(S, \"efg\"); while ($n < 7) { $n += "
                 "sysread(S, $b, 7) or last; print $b }' 2>&1; true"
              % (port, GW), check=False).strip()
    th.join(15)
    if (out, b"".join(came)) != ("1234567", b"abcdefg"):
        raise Fail("7 bytes each way, the 4th urgent: %r came to the guest, "
                   "%r to the host" % (out, b"".join(came)))
    print("      an urgent byte goes as the others, both ways")


def perl_tcp(port, then, node=C):
    """what a perl of the guest prints, S connected to port of the host"""
    return ssh(node, "timeout 20 perl -MSocket -e '$| = 1; socket(S, PF_INET, "
                     "SOCK_STREAM, 0); connect(S, sockaddr_in(%d, "
                     "inet_aton(\"%s\"))) or die \"connect: $!\"; %s' 2>&1; "
                     "true" % (port, GW, then), check=False).strip()


def one_client(serve):
    """the port of a server on the host, serve(connection) for one client;
    what it returned, or its error, in the list"""
    srv, port = listener(1)
    came = []

    def one():
        try:
            c, _ = srv.accept()
            with c:
                c.settimeout(20)
                came.append(serve(c))
        except OSError as e:
            came.append(e)
        finally:
            srv.close()

    th = threading.Thread(target=one, daemon=True)
    th.start()
    return port, came, th


def t_half():
    need_in(C, "perl")

    def serve(c):
        n = 0
        while True:
            got = c.recv(65536)
            if not got:
                break
            n += len(got)
        time.sleep(0.5)
        c.sendall(b"y" * 200000 + b"%d" % n)
        return n

    port, came, th = one_client(serve)
    out = perl_tcp(port, "print S \"x\" x 100000; S->flush(); shutdown(S, 1); "
                         "while (sysread(S, $b, 65536)) { $a .= $b } "
                         "print length($a), \" \", substr($a, 200000);"
                   .replace("S->flush()", "select((select(S), $| = 1)[0])"))
    th.join(25)
    if came != [100000] or out != "200006 100000":
        raise Fail("100000 bytes and the end of the guest, 200000 back: %s "
                   "came to the host, %r to the guest" % (came, out[:200]))
    print("      a request ended by the guest is answered after its end")


def t_reset():
    need_in(C, "perl")
    linger = struct.pack("ii", 1, 0)

    def cut(c):
        c.recv(100)
        c.sendall(b"half a file")
        time.sleep(0.5)
        c.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, linger)
        return "cut"

    port, came, th = one_client(cut)
    out = perl_tcp(port, "syswrite(S, \"get\"); while (1) { $n = sysread(S, "
                         "$b, 100); last if (!$n); print \"$b\"; } "
                         "print defined($n) ? \", an end\" : \", $!\";")
    th.join(25)
    if out != "half a file, Connection reset by peer":
        raise Fail("a tcp reset by the host: the guest has %r" % out)

    def heard(c):
        return c.recv(100), c.recv(100)

    port, came, th = one_client(heard)
    perl_tcp(port, "syswrite(S, \"half\"); select(undef, undef, undef, 0.5); "
                   "setsockopt(S, SOL_SOCKET, SO_LINGER, pack(\"ii\", 1, 0)); "
                   "close(S);")
    th.join(25)
    if not came or not isinstance(came[0], ConnectionResetError):
        raise Fail("a tcp reset by the guest: the host has %s" % came)
    print("      a reset of either end is a reset at the other")


def t_churn():
    need_in(C, "perl")
    ports, stop = [], []

    def serve(srv):
        srv.settimeout(0.5)
        while not stop:
            try:
                srv.accept()[0].close()
            except OSError:
                pass
        srv.close()

    for _ in range(CHURN_BY):
        srv, port = listener(1000)
        ports.append(port)
        threading.Thread(target=serve, args=(srv,), daemon=True).start()
    t0 = time.time()
    out = ssh(C, "for p in %s; do timeout %d perl -MSocket -e '$a = "
                 "sockaddr_in($ARGV[0], inet_aton(\"%s\")); for (1..%d) { "
                 "socket(S, PF_INET, SOCK_STREAM, 0); $ok++ if (connect(S, "
                 "$a) && defined(sysread(S, $b, 1))); close(S); $| = 1; "
                 "print \"$ok\\n\" if ($_ %% 500 == 0) }' $p | tail -1 & "
                 "done; wait"
              % (" ".join(map(str, ports)), CHURN_SECS, GW,
                 CHURN // CHURN_BY), timeout=CHURN_SECS + 30, check=False)
    stop.append(1)
    took = time.time() - t0
    nb = sum(int(i) for i in out.split() if i.isdigit())
    if nb != CHURN:
        raise Fail("%d connections in a row, %d made in %.0f s: %r"
                   % (CHURN, nb, took, out[-200:]))
    print("      %d connections in a row in %.0f s" % (CHURN, took))


def t_datagram():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind(("127.0.0.1", 0))
    u.settimeout(20)

    def answer():
        try:
            _, who = u.recvfrom(100)
            u.sendto(b"x" * 4000, who)
        except OSError:
            pass

    threading.Thread(target=answer, daemon=True).start()
    out = ssh(C, "timeout 10 bash -c 'exec 3<>/dev/udp/%s/%d; echo a >&3; "
                 "head -c 4000 <&3 | wc -c'" % (GW, u.getsockname()[1]),
              check=False).strip()
    u.close()
    if out != "4000":
        raise Fail("a datagram of 4000 bytes: %r came" % out)
    print("      a datagram of 4000 bytes came whole")


def t_closed():
    need_in(C, "perl")
    port = host_port_free()
    ssh(C, "cat > /tmp/closed.pl << 'E'\n%s\nE" % CLOSED, quiet=True)
    show("cloonix cli %s ssh %s perl /tmp/closed.pl %d" % (NET, C, port))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "ssh", C,
                                    "perl /tmp/closed.pl %d 2>&1" % port],
                         stdout=subprocess.PIPE, stdin=subprocess.DEVNULL,
                         text=True)
    u = None
    try:
        first = p.stdout.readline().strip()
        if first not in ("Connection refused 1", "Connection refused 2"):
            raise Fail("a udp port with nobody behind, the first or the "
                       "second datagram refused is wanted: %r" % first)
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.bind(("127.0.0.1", port))
        u.settimeout(20)
        try:
            u.sendto(b"back", u.recvfrom(100)[1])
        except socket.timeout:
            pass
        rest = p.communicate(timeout=30)[0].strip()
    finally:
        if u:
            u.close()
        p.kill()
    if rest != "back":
        raise Fail("the server is back on its udp port, the guest has %r"
                   % rest)
    print("      a udp port with nobody behind refuses, its server back is "
          "heard")


def t_ping():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        u.connect(("198.51.100.1", 9))
        host = u.getsockname()[0]
    except OSError as err:
        print("      SKIP the large pings: the host is on no network: %s" % err)
        return
    finally:
        u.close()
    if not ping(C, host, 1, check=False):
        print("      SKIP the large pings: %s does not answer through the nat "
              "(net.ipv4.ping_group_range ?)" % host)
        return
    for size in (1452, 1453, 1472):
        out = ssh(C, "ping -M do -c 3 -i 0.2 -W 2 -s %d %s" % (size, host),
                  check=False)
        if " 0% packet loss" not in out:
            raise Fail("ping -s %d through the nat:\n%s" % (size, out[-400:]))
    print("      a ping of 1472 bytes crosses the nat to %s" % host)


def host_dns():
    """what the nat must give, of the files that proxymous reads"""
    for path in ("/run/systemd/resolve/resolv.conf", "/etc/resolv.conf"):
        try:
            with open(path) as f:
                dns = [l.split()[1] for l in f
                       if l.startswith("nameserver ") and "." in l]
        except OSError:
            continue
        dns = [GW if d == "127.0.0.1" else d for d in dns]
        dns = [d for d in dns if not d.startswith("127.")][:3]
        if dns:
            return dns
    return ["9.9.9.9"]


def t_dhcp():
    need_in(C, "perl")
    ssh(C, "cat > /tmp/dhcp.pl << 'E'\n%s\nE" % DHCP, quiet=True)
    out = ssh(C, "perl /tmp/dhcp.pl 2>&1; true", check=False).split()
    want = ["10.117.0.10"] + host_dns()
    if out != want:
        raise Fail("the dhcp gives %s, wanted %s"
                   % (" ".join(out), " ".join(want)))
    print("      the dhcp gives %s, dns %s" % (out[0], " ".join(out[1:])))


# a nameserver that says which it is, on every address given
NAMES = r'''
import select, socket, sys
who = {}
for a in sys.argv[1:]:
    ip, port, word = a.split(",")
    for kind in (socket.SOCK_DGRAM, socket.SOCK_STREAM):
        s = socket.socket(socket.AF_INET, kind)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((ip, int(port)))
        if kind == socket.SOCK_STREAM:
            s.listen(8)
        who[s] = (kind, word.encode())
print("up", flush=True)
while True:
    for s in select.select(list(who), [], [])[0]:
        kind, word = who[s]
        if kind == socket.SOCK_STREAM:
            c = s.accept()[0]
            c.recv(100)
            c.sendall(word)
            c.close()
        else:
            s.sendto(word, s.recvfrom(100)[1])
'''


def t_nameserver():
    place, old, new = "/run/systemd/resolve", "10.99.1.1", "10.99.2.1"
    if TOY or os.path.exists(place) or not sudo_ok():
        raise Skip("a toy, a host with systemd-resolved, or no sudo")

    def host_has(ip):
        sudo("mkdir", "-p", place)
        sudo("sh", "-c", "echo nameserver %s > %s/resolv.conf" % (ip, place))

    def ask(proto, port=53):
        return ssh(C, "timeout 4 bash -c 'exec 3<>/dev/%s/%s/%d && echo q >&3 "
                   "&& head -c 3 <&3' 2>/dev/null; true"
                   % (proto, old, port), check=False).strip()

    def wanted(what, *cases):
        got = [ask(*c[:-1]) for c in cases]
        print("      %s: %s" % (what, " ".join(g or "nothing" for g in got)))
        if got != [c[-1] for c in cases]:
            raise Fail("%s: %s, wanted %s" % (what, got,
                                              [c[-1] for c in cases]))

    names = None
    try:
        for ip in (old, new):
            sudo("ip", "addr", "add", ip + "/32", "dev", "lo")
        names = subprocess.Popen(
            ["sudo", "-n", sys.executable, "-c", NAMES, old + ",53,old",
             old + ",5353,old", new + ",53,new", new + ",5353,new"],
            stdout=subprocess.PIPE, text=True)
        if names.stdout.readline().strip() != "up":
            raise Skip("the port 53 of the host is not free")
        host_has(old)
        # asked by the nat each 10 s
        time.sleep(12)
        wanted("the nameserver of the host", ("udp", "old"), ("tcp", "old"))
        host_has(new)
        time.sleep(12)
        wanted("the host has another", ("udp", "new"), ("tcp", "new"),
               ("udp", 5353, "old"), ("tcp", 5353, "old"))
        host_has(old)
        time.sleep(12)
        wanted("the first again", ("udp", "old"), ("tcp", "old"))
    finally:
        sudo("rm", "-f", place + "/resolv.conf")
        sudo("rmdir", place)
        for ip in (old, new):
            sudo("ip", "addr", "del", ip + "/32", "dev", "lo")
        if names:
            sudo("kill", str(names.pid))
            names.wait(5)


def t_publish():
    if not shutil.which("iperf3"):
        raise Skip("no iperf3 on the host")
    one, two = host_port_free(), host_port_free()
    ti.iperf_server(C)
    must(cli("cnf", N, "publish=%d:%d" % (one, ti.IPERF_PORT)), "cnf publish")
    show("iperf3 -c 127.0.0.1 -p %d -t 8 -f m &" % one)
    flow = subprocess.Popen(["iperf3", "-c", "127.0.0.1", "-p", str(one),
                             "-t", "8", "-f", "m"], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    try:
        time.sleep(2)
        kept = "publish=%d:%d" % (one, ti.IPERF_PORT)
        lo = "publish=127.0.0.1:%d:%d" % (one, ti.IPERF_PORT)
        for ports in ((kept, "publish=%d:22" % two), (lo,), (kept,),
                      ("publish=none",)):
            must(cli("cnf", N, *ports), "cnf %s" % " ".join(ports))
            time.sleep(1)
        out = flow.communicate(timeout=30)[0]
    finally:
        flow.kill()
    _, rcv, _ = ti.iperf_parse(out)
    if flow.returncode or not rcv:
        raise Fail("the flow of a published port cut by a change of the "
                   "ports:\n%s" % out[-600:])
    ti.mbits("the flow through four changes of the ports", rcv, rcv)


def t_published():
    need_in(C, "perl")
    udp, tcp = host_port_free(), host_port_free()
    must(cli("cnf", N, "publish=%d:7007/udp" % udp, "publish=%d:7008" % tcp),
         "cnf publish")
    # no server yet: closed at once, not held
    t0 = time.time()
    try:
        with socket.create_connection(("127.0.0.1", tcp), timeout=20) as s:
            got = s.recv(10)
    except ConnectionResetError:
        got = b""
    if got or time.time() - t0 > 10:
        raise Fail("a published port with no server behind it: %r in %.1f s"
                   % (got, time.time() - t0))
    ssh(C, "cat > /tmp/echo.pl << 'E'\n%s\nE\nperl /tmp/echo.pl > /dev/null "
           "2>&1 < /dev/null &" % ECHO, quiet=True)
    us = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
    try:
        end = time.time() + 20
        us[0].settimeout(0.5)
        while True:
            us[0].sendto(b"up", ("127.0.0.1", udp))
            try:
                us[0].recv(100)
                break
            except (socket.timeout, ConnectionRefusedError):
                if time.time() > end:
                    raise Fail("a server on a published udp port: no answer "
                               "in 20 s")
        time.sleep(0.6)
        us[0].setblocking(False)
        try:
            while True:
                us[0].recv(100)
        except BlockingIOError:
            pass
        for i in range(20):
            for k, u in enumerate(us):
                u.settimeout(5)
                u.sendto(b"%d of %d" % (i, k), ("127.0.0.1", udp))
        for k, u in enumerate(us):
            got = [u.recv(100) for _ in range(20)]
            want = [b"<%d of %d>" % (i, k) for i in range(20)]
            if sorted(got) != sorted(want):
                raise Fail("client %d of a published udp port has %s"
                           % (k, got))
    except socket.timeout:
        raise Fail("a client of a published udp port: an answer missing")
    finally:
        for u in us:
            u.close()
    with socket.create_connection(("127.0.0.1", tcp), timeout=20) as s:
        s.sendall(b"hello\n")
        got = s.recv(100)
    if got != b"<hello>":
        raise Fail("a published tcp port once its server is there: %r" % got)
    ssh(C, "pkill -f echo.pl; true", check=False, quiet=True)
    must(cli("cnf", N, "publish=none"), "cnf publish=none")
    print("      a published udp port, two clients; a tcp one before and "
          "after its server")


def t_slow():
    size = SLOW_MB * 1000 * 1000
    for way in ("A2B", "B2A"):
        for s in ("rate=1250", "delay=100"):
            must(cli("cnf", T, way, s), "cnf %s %s %s" % (T, way, s))
    srv, port = listener(1)

    def serve():
        try:
            c, _ = srv.accept()
            with c:
                c.sendall(bytes(size))
        except OSError:
            pass
        finally:
            srv.close()

    try:
        threading.Thread(target=serve, daemon=True).start()
        t0 = time.time()
        got = ssh(C, "timeout 60 bash -c 'exec 3<>/dev/tcp/%s/%d; cat <&3 | "
                     "wc -c'" % (GW, port), timeout=90, check=False).strip()
        took = time.time() - t0
    finally:
        for way in ("A2B", "B2A"):
            for s in ("rate=0", "delay=0"):
                must(cli("cnf", T, way, s), "cnf %s %s %s" % (T, way, s))
    if got != str(size):
        raise Fail("%d MB behind 10 Mbit/s and 100 ms: %r bytes in %.0f s"
                   % (SLOW_MB, got, took))
    if took > SLOW_SECS:
        raise Fail("%d MB behind 10 Mbit/s and 100 ms: %.1f s, %d at most"
                   % (SLOW_MB, took, SLOW_SECS))
    print("      %d MB behind 10 Mbit/s and 100 ms in %.1f s"
          % (SLOW_MB, took))


def sub_nat_tcp():
    clean(T, N, C)
    try:
        add_cnt(C, "s", rootfs=FLOW_ROOTFS)
        wait_answer(C)
        must(cli("add", "nat", N), "add nat")
        wait_topo(N, True)
        must(cli("add", "a2b", T), "add a2b")
        wait_topo(T, True)
        for item in ((C, "eth0", LG), (T, "A", LG), (T, "B", LN), (N, LN)):
            must(cli("plug", *item), "plug %s" % " ".join(item))
        address(C, 0, "10.117.0.10/24")
        ssh(C, "ip route replace default via %s" % GW)
        ping(C, GW, 3)
        steps(t_refused, t_many, t_urgent, t_half, t_reset, t_churn,
              t_datagram, t_closed, t_ping, t_dhcp, t_nameserver,
              t_publish, t_published,
              t_slow)
        for n in (C, T, N):
            delete(n)
    finally:
        clean(T, N, C)


if __name__ == "__main__":
    run("the tcp of the nat", sub_nat_tcp)
