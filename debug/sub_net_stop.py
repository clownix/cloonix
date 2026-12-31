#!/usr/bin/env python3
r"""sub_net_stop - cloonix start and stop, their mistakes, and a net stopped
under its clients.

    ./sub_net_stop.py [net] [peer]          defaults: nemo mito

A third net of this machine, none of the two of the tests, is started for it
and stopped at its end; skipped in a toy, started by its own command, and
when no net of cloonix.cfg is free.

  words     start and stop of no net, of a net the config has not, of two
            nets, of one that runs, of one that does not: exit code and why,
            no server started nor stopped
  port      the ports of connections the client closed are free for a net,
            the doors ports being among those the kernel gives out
  taken     the port of its canvas held by another program: started, said, the
            canvas there once the port is free; that of its doors held: not
            started, said
  under     a ssh, a scp each way, a sniff, a trace, a demo of the canvas and
            an add at work when the net is stopped: the stop is ok, each
            client ends by itself, not with 0, and says why with no
            traceback; the demo ends too, its script not left in /tmp
  after     nothing answers, a client says how to start it; started again
            right behind the stop it is empty and takes a guest; two starts
            at once give one net, the other told so after 10 s
  last      the file of dump last held by another user: said, and nothing
            of the try is left, that would stop the next one
"""
from sublib import *

C = "tisubZc"


def cloonix(*args, timeout=90):
    show("cloonix " + " ".join(args))
    r = subprocess.run(CLOONIX + list(args), capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=timeout)
    return r.returncode, " ".join((r.stdout + r.stderr).split())


def said(args, rc, words):
    got = cloonix(*args)
    if got[0] != rc or words not in got[1]:
        raise Fail("cloonix %s: exit %d and '%s' wanted, exit %d: %s"
                   % (" ".join(args), rc, words, got[0], got[1][-600:]))


def answering(net):
    return cli("dump", "config", net=net, quiet=True).returncode == 0


def port_free(port):
    """as the server takes it"""
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("", int(port)))
            return True
        except OSError:
            return False


def free_net():
    """a net of this machine that nobody runs"""
    client, = client_modules("client")
    nets, _ = client.load_config()
    for net, cfg in sorted(nets.items()):
        if net not in (NET, PEER) and cfg.get("cloonix_ip") == "127.0.0.1" \
                and port_free(cfg["cloonix_port"]) \
                and port_free(cfg.get("cloonix_web", 0)):
            return net
    raise Skip("no net of cloonix.cfg is free on this machine")


def t_port():
    """the connections by tcp the client closed leave their ports to a net"""
    client, = client_modules("client")
    nets, _ = client.load_config()
    ip, port, _ = client.resolve(NET, nets)
    ports = []
    show("50 connections to %s, closed, then a listen on the port of each"
         % NET)
    for _ in range(50):
        sock = client.tls_connect(ip, port, 15)
        ports.append(sock.getsockname()[1])
        sock.close()
    # one that a connection of another program holds is not of the client
    with open("/proc/net/tcp") as fd:
        rows = [line.split() for line in fd][1:]
    ours = {int(w[1][-4:], 16) for w in rows if int(w[2][-4:], 16) == port}
    held = [p for p in ports if p in ours and not port_free(p)]
    if held:
        raise Fail("%d of %d ports of closed connections held: a net of one "
                   "of them does not start for a minute"
                   % (len(held), len(ports)))


def t_words():
    each("lines", (
        (("start",), 1, "start wants a net name: "),
        (("start", "tisubnonet"), 2, "'tisubnonet' is not a net of "),
        (("start", Z, NET), 2, "start takes the net and nothing else"),
        (("start", NET), 0, "%s runs already, version " % NET),
        (("stop",), 2, "stop wants a net name"),
        (("stop", "tisubnonet"), 2, "is not a net of the config"),
        (("stop", Z, NET), 2, "stop takes the net and nothing else"),
        (("stop", Z), 2, Z + " is not running"),
        (("cli", Z, "dump", "topo"), 2, "try : cloonix start " + Z)),
        lambda case: said(*case))
    if answering(Z) or not answering(NET):
        raise Fail("a refused start or stop: %s answers %s, %s %s"
                   % (Z, answering(Z), NET, answering(NET)))


def start():
    rc, out = cloonix("start", Z)
    if rc or "NOW RUNNING" not in out:
        raise Fail("cloonix start %s: exit %d: %s" % (Z, rc, out[-600:]))
    port, passwd = cfg_value(Z, "cloonix_web"), cfg_value(Z, "cloonix_passwd")
    if port and "https://127.0.0.1:%s user %s password %s" \
            % (port, Z, passwd) not in out:
        raise Fail("cloonix start %s does not give the address of its canvas, "
                   "its user and its password: %s" % (Z, out[-600:]))
    m = re.search(r"the password of %s is the one shipped, known to anyone; "
                  r"to change it, edit (/\S+)" % Z, out)
    if (passwd == Z + "clown") != bool(m) or \
            m and passwd not in open(m.group(1)).read():
        raise Fail("cloonix start %s, its password %s: whether it is the one "
                   "shipped, and the file that holds it: %s"
                   % (Z, passwd, out[-900:]))


def held(port):
    """another program on that port"""
    show("a program of this test listens on the port %s" % port)
    port = int(port)
    until(lambda: port_free(port), 10)          # a net just stopped
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", port))
    s.listen(1)
    return s


def canvas_there():
    client, = client_modules("client")
    try:
        with client.tls_connect("127.0.0.1", int(cfg_value(Z, "cloonix_web")),
                                2) as s:
            s.sendall(b"GET / HTTP/1.1\r\nHost: x\r\n\r\n")
            return b"cloonix " + Z.encode() in s.recv(4096)
    except OSError:
        return False


def t_taken():
    with held(cfg_value(Z, "cloonix_web")):
        rc, out = cloonix("start", Z)
        if rc or "WARNING no canvas until the port" not in out:
            raise Fail("the port of the canvas taken: exit %d: %s"
                       % (rc, out[:600]))
    if not until(canvas_there, 5):
        raise Fail("its port free again, the canvas of %s is not there" % Z)
    said(("stop", Z), 0, "")
    with held(cfg_value(Z, "cloonix_port")):
        said(("start", Z), 255, "ERROR another program has the port")


def guest():
    add_cnt(C, net=Z)
    wait_answer(C, net=Z)


def job(*args):
    show("cloonix cli %s %s &" % (Z, " ".join(args)))
    return subprocess.Popen(CLOONIX + ["cli", Z] + list(args),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            stdin=subprocess.DEVNULL, text=True)


def demo():
    """a demo as the canvas plays it: its first line read, (socket, pid)"""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(20)
    sock.connect(proxy_dir(Z) + "/proxymous_demo.sock")
    script = b"#!/bin/sh\necho $$\nsleep 1000\n"
    sock.sendall(b"RUN %s %d\n" % (Z.encode(), len(script)) + script)
    said = sock.makefile().readline().split()
    if len(said) != 2 or not said[1].isdigit():
        raise Fail("the demo did not begin: %s" % said)
    return sock, int(said[1])


def demo_left(before, pid):
    """what is left of it, 5 s after its net"""
    end = time.time() + 5
    while True:
        left = sorted(set(glob.glob("/tmp/cloonix_demo_*")) - before)
        if os.path.exists("/proc/%d" % pid):
            left.append("its process %d" % pid)
        if not left or time.time() > end:
            return left
        time.sleep(0.1)


def t_under():
    start()
    guest()
    scripts = set(glob.glob("/tmp/cloonix_demo_*"))
    sock, demo_pid = demo()
    must(cli("plug", C, "eth0", "tisubZl", net=Z), "plug")
    jobs = {"ssh": job("ssh", C, "echo here; sleep 1000"),
            "sniff": job("sniff", C, "eth0"),
            "trace": job("trace", "lan"),
            "scp up": job("scp", "/dev/zero", C + ":/dev/null"),
            "scp down": job("scp", C + ":/dev/zero", "/dev/null")}
    try:
        # each at work: its first line, a copy in the guest
        for what in ("ssh", "sniff", "trace"):
            if not jobs[what].stdout.readline():
                raise Fail("%s did not begin: %s"
                           % (what, jobs[what].stderr.read()))
        end = time.time() + 20
        while int(ssh(C, "pgrep -c cloonix-cxp-srv", net=Z, check=False,
                      quiet=True)) < 4:
            if time.time() > end:
                raise Fail("the copies did not begin")
            time.sleep(0.2)
        jobs["add"] = job("add", "cnt", C + "2", "eth=1", CNT_ROOTFS)
        rc, out = cloonix("stop", Z)
        if rc:
            raise Fail("cloonix stop %s under its clients: exit %d: %s"
                       % (Z, rc, out))
        ended = []
        for what, p in jobs.items():
            try:
                why = p.communicate(timeout=30)[1].strip()
            except subprocess.TimeoutExpired:
                raise Fail("%s still there 30 s after the stop of the net"
                           % what)
            # the add may be done before the stop
            if (p.returncode == 0 and what != "add") or \
                    (p.returncode and not why) or \
                    "Traceback" in why or "itself broke" in why:
                raise Fail("%s, its net stopped: exit %s: %s"
                           % (what, p.returncode, why))
            ended.append("%s %d" % (what, p.returncode))
        left = demo_left(scripts, demo_pid)
        if left:
            raise Fail("left of a demo by the stop of its net: %s" % left)
        print("      the net stopped under them, each ended: "
              + ", ".join(ended))
    finally:
        sock.close()
        for p in jobs.values():
            p.kill()


def t_after():
    if answering(Z):
        raise Fail("%s stopped still answers" % Z)
    said(("cli", Z, "dump", "topo"), 2, "cannot reach the cloonix server")
    start()
    if "(no objects)" not in topo(Z):
        raise Fail("%s started again is not empty:\n%s" % (Z, topo(Z)))
    if " add cnt %s " % C not in must(cli("dump", "last", net=Z), "dump last"):
        raise Fail("dump last of %s does not give its net before the stop" % Z)
    guest()
    show("cloonix stop %s; two cloonix start %s at once" % (Z, Z))
    said(("stop", Z), 0, "")
    ps = [subprocess.Popen(CLOONIX + ["start", Z], text=True,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL) for _ in range(2)]
    outs = [p.communicate(timeout=120)[0] for p in ps]
    # the other waited for it, or came once it answered
    others = [bool(p.returncode) or "%s runs already, version" % Z in o
              for p, o in zip(ps, outs) if "NOW RUNNING" not in o]
    if others != [True]:
        raise Fail("two starts at once: one net wanted, exits %s:\n%s"
                   % ([p.returncode for p in ps],
                      "\n".join(o[-300:] for o in outs)))
    guest()
    said(("stop", Z), 0, "")


def t_last():
    if not sudo_ok():
        raise Skip("no passwordless sudo for a file of another user")
    last = "/var/lib/cloonix/%s.last" % Z
    start()
    guest()
    sudo("rm", "-f", last)
    sudo("touch", last)
    try:
        said(("stop", Z), 0, "")
        if os.path.exists(last + "_part"):
            raise Fail("%s_part is left" % last)
    finally:
        sudo("rm", "-f", last, last + "_part")


def sub_net_stop():
    global Z
    if TOY:
        raise Skip("a toy is started and stopped by its own command")
    Z = free_net()
    try:
        steps(t_words, t_port, t_taken, t_under, t_after, t_last)
    finally:
        if answering(Z):
            cloonix("stop", Z)


if __name__ == "__main__":
    run("start, stop, and the clients of a net stopped", sub_net_stop)
