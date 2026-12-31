#!/usr/bin/env python3
"""sub_c2c_udp_garbage - the udp port of a c2c is open to anybody: datagrams
not from the peer's address and port are dropped, here short ones, bad
magic, lengths that lie, probes with no number, unknown kinds, frames of a
number far before or after the real ones, in a former format and in the c2c
one. The c2c process is the same one afterwards, and the ping still crosses.
Before that, both c2c processes hold no capability and have 8 MB to receive
in, what the kernel gives in a toy, and 60 pings sent at once cross whole
both ways, of each size, with and without that garbage beside: their frames go
in runs that the kernel cuts and puts together.
"""
from sublib import *

C, P = "tisubUGc", "tisubUGp"
L, LP = "tisubUGl", "tisubUGlp"
C2C = "%s2%s" % (NET, PEER)
BAD = [b"\x00", b"\xca\xfe", b"junk" * 300,
       b"\xca\xfe\xde\xca\x05\xdc\x00\x01" + b"A" * 10,    # says 1500, holds 10
       b"\xca\xfe\xde\xca\xff\xff\x00\x01" + b"A" * 100,   # length over the max
       b"\xca\xfe\xbe\xef\x00\x05\x00\x00hello",           # probe, no number
       b"\xca\xfe\xbe\xef\x00\x09\x00\x00",                # probe, length lies
       b"\xca\xfe\xaa\xbb\x00\x00\x00\x00",                # ready, not for udp
       b"\xca\xfe\x12\x34\x00\x04\x00\x00abcd",             # unknown kind
       b"\xc2\x01\x00\x01\x00\x00\x00\x01\x05\xdc\x00\x00" + b"A" * 10,  # says 1500
       b"\xc2\x01\x03\x02\x00\x00\x00\x01\x00\x10\x00\x00" + b"A" * 16,  # chunk 3 of 2
       b"\xc2\x02\x00\x01\x00\x00\x00\x00\x00\x05\x00\x00hello",       # probe, no number
       b"\xc2\x09\x00\x01\x00\x00\x00\x01\x00\x04\x00\x00abcd",        # unknown kind
       b"\xc2\x01\x00\x01\x40\x00\x00\x00\x00\x04\x00\x00abcd",   # a frame far after
       b"\xc2\x01\x00\x01\xc0\x00\x00\x00\x00\x04\x00\x00abcd",   # far before
       b""]


def c2c_pids():
    r = subprocess.run(["pgrep", "-f", "cloonix-c2c"], capture_output=True,
                       text=True)
    return sorted(r.stdout.split())


def sized_no_caps():
    """each side's c2c holds no capability, its socket 8 MB to receive in: a
    toy, root of a user namespace, can force no buffer"""
    pids = pgrep("cloonix-c2c .* %s " % C2C)
    if len(pids) != 2:
        raise Fail("%d cloonix-c2c of %s, 2 wanted: %s"
                   % (len(pids), C2C, pids))
    for pid in [] if TOY else pids:
        for tid in os.listdir("/proc/%d/task" % pid):
            st = open("/proc/%d/task/%s/status" % (pid, tid)).read()
            caps = dict(re.findall(r"^(CapPrm|CapEff):\s*(\w+)", st, re.M))
            if int(caps.get("CapPrm", "1"), 16) or \
               int(caps.get("CapEff", "1"), 16):
                raise Fail("c2c %s pid %s thread %s keeps capabilities: "
                           "CapPrm %s CapEff %s"
                           % (C2C, pid, tid, caps.get("CapPrm"),
                              caps.get("CapEff")))
    for net in (NET, PEER):
        path = "/dev/shm/cloonix_%s/c2c/%s.stats" % (net, C2C)
        got = re.search(r"rcvbuf (\d+)", open(path).read())
        if not got or int(got.group(1)) < (200000 if TOY else 8000000):
            raise Fail("%s: %s, 8 MB to receive in wanted"
                       % (path, got and got.group(0)))
    print("      both c2c processes: no capability left in a thread, %s"
          % ("the buffer of a toy" if TOY else "8 MB to receive in"))


def garbage(to, times):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for _ in range(times):
        for blob in BAD:
            s.sendto(blob, to)
        time.sleep(0.001)
    s.close()


def bursts(what=""):
    bad = []
    for size in (0, 1, 100, 1000, 1459, 1472):
        out = ssh(C, "ping -q -c 60 -l 60 -i 0.2 -W 3 -s %d 10.5.6.2" % size,
                  check=False)
        if " 0% packet loss" not in out or "wrong data" in out:
            bad.append("60 pings of %d bytes at once:\n%s" % (size, out))
    if bad:
        raise Fail("not whole across the c2c: %s\n%s"
                   % ("\n".join(bad), ti.c2c_evidence(C2C)))
    print("      60 pings at once of 6 sizes, all answered whole" + what)


def udp_port():
    for c in ftopo(NET).get("c2c", []) or []:
        if c.get("name") == C2C:
            return int(c.get("loc_udp_port") or 0)
    return 0


def sub_c2c_udp_garbage():
    clean(C, C2C)
    if in_topo(P, PEER):
        cli("del", P, net=PEER, quiet=True)
        wait_topo(P, False, net=PEER)
    try:
        add_cnt(C, "s")
        add_cnt(P, "s", net=PEER)
        must(cli("plug", C, "eth0", L), "plug")
        must(cli("plug", P, "eth0", LP, net=PEER), "plug peer")
        ti.add_c2c(C2C, L, LP)
        wait_answer(C)
        wait_answer(P, PEER)
        address(C, 0, "10.5.6.1/24")
        address(P, 0, "10.5.6.2/24", net=PEER)
        end = time.time() + 30
        while not ping(C, "10.5.6.2", 1, check=False):
            if time.time() > end:
                raise Fail("nothing crosses the c2c\n" + ti.c2c_evidence(C2C))
            time.sleep(0.2)
        time.sleep(1.2)
        sized_no_caps()
        bursts()
        port, before = udp_port(), c2c_pids()
        if not port:
            raise Fail("dump json gives no loc_udp_port for %s" % C2C)
        ip = cfg_value(NET, "c2c_udp_ip") or "127.0.0.1"
        show("python socket -> udp %s:%d: %d bad datagrams, 20 times, then beside pings"
             % (ip, port, len(BAD)))
        garbage((ip, port), 20)
        beside = threading.Thread(target=garbage, args=((ip, port), 4000))
        beside.start()
        bursts(", garbage beside")
        beside.join()
        time.sleep(1)
        after = c2c_pids()
        if after != before:
            raise Fail("the c2c processes changed under garbage: %s then %s\n%s"
                       % (before, after, ti.c2c_evidence(C2C)))
        if not ping(C, "10.5.6.2", 3, check=False):
            raise Fail("no ping across the c2c after the garbage\n"
                       + ti.c2c_evidence(C2C))
        print("      %d datagrams dropped, same c2c processes, ping crosses"
              % (4020 * len(BAD)))
        delete(C2C)
        wait_topo(C2C, False, net=PEER)
    finally:
        clean(C, C2C)
        if in_topo(P, PEER):
            cli("del", P, net=PEER, quiet=True)
            wait_topo(P, False, net=PEER)


if __name__ == "__main__":
    run("c2c_udp_garbage", sub_c2c_udp_garbage)
