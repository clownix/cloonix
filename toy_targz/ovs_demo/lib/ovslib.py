"""ovslib - the talk to Open vSwitch and os-ken of the ovs_demo demos: a
switch is a container running its own ovs-vswitchd, its bridge br0 holding
the interfaces cabled to the hosts; the controller c0 runs osken-manager with
the applications of the Ryu book, ported to os_ken in ../osken_book.
The rest is toylib.py.

The switches use the kernel datapath, so the host loads openvswitch, as for
switching/ovn.py. The control lan is 10.0.0.0/24: c0 at 10.0.0.1, the
switches from 10.0.0.11 up, OpenFlow 1.3 on tcp 6653, the REST API of the
book on tcp 8080 of c0. Standard library only.
"""
import os
import re
import subprocess
import __main__ as DEMO
from demolib import CLOONIX, NET, in_parallel, run, show, ssh
from toylib import opening, ping, proof, until, verdict
# What the demos import from here, toylib re-exported with it.
__all__ = ["opening", "ping", "proof", "until", "verdict",
           "C0_IP", "ovs_up", "bridge", "add_flows", "flows", "trace",
           "controller", "attach", "rest", "osken_log", "reached",
           "loss_of", "port_config", "sdn_switch", "wait_log"]

OVS_CTL = "/usr/share/openvswitch/scripts/ovs-ctl"
C0_IP = "10.0.0.1"
OF_PORT = 6653
BOOK = os.path.join(os.path.dirname(os.path.abspath(DEMO.__file__)),
                    "osken_book")
OSKEN_LOG = "/var/log/osken.log"

def ovs_up(node):
    """ovsdb-server and ovs-vswitchd of one container started, and
    answering; niceness 0, the -10 of ovs-ctl is denied in a container."""
    ctl = ssh(node, "%s --ovsdb-server-priority=0 --ovs-vswitchd-priority=0 "
                    "start 2>&1" % OVS_CTL, check=False)
    if not until(lambda: "ovs_version" in ssh(node, "ovs-vsctl show",
                                              check=False), 20, 1):
        raise RuntimeError("ovs-vswitchd did not start on %s:\n%s\n%s" % (
            node, ctl, ssh(node, "tail -n 20 /var/log/openvswitch/*.log 2>&1",
                           check=False)))

def bridge(node, ports, dpid=None, of13=False):
    """br0 in fail-mode secure, no flow until one is written: ports is
    [(ofport, eth)], each eth a port of br0 on the OpenFlow port asked."""
    opts = "fail-mode=secure"
    if of13:
        opts += " protocols=OpenFlow13"
    if dpid is not None:
        opts += " other-config:datapath-id=%016x" % dpid
    ssh(node, "ovs-vsctl add-br br0 -- set bridge br0 %s" % opts)
    for num, eth in ports:
        ssh(node, "ovs-vsctl add-port br0 %s -- set interface %s "
                  "ofport_request=%d" % (eth, eth, num))

def sdn_switch(node, dpid):
    """A switch of the Ryu book: ovs started, br0 in OpenFlow 1.3 with the
    datapath id dpid, eth1 and up its ports 1 and up; eth0 is on the control
    lan."""
    ovs_up(node)
    bridge(node, [(num, "eth%d" % num) for num, _lan, _a in DEMO.WIRING[node]
                  if num > 0], dpid, of13=True)

def add_flows(node, lines, of13=False):
    """One ovs-ofctl add-flow per line, as the tutorial writes them."""
    opt = "-O OpenFlow13 " if of13 else ""
    for ln in lines:
        ssh(node, "ovs-ofctl %sadd-flow br0 '%s'" % (opt, ln))

def flows(node, table=None, of13=False):
    """dump-flows without the counters that change at every read."""
    out = ssh(node, "ovs-ofctl %sdump-flows br0%s"
              % ("-O OpenFlow13 " if of13 else "",
                 "" if table is None else " table=%d" % table), check=False)
    return re.sub(r"(cookie=0x[0-9a-f]+, )?duration=[0-9.]+s, |"
                  r"idle_age=[0-9]+, |hard_age=[0-9]+, ", "", out)

def trace(node, spec):
    """ovs-appctl ofproto/trace: the tables a packet of that shape crosses,
    and what the datapath would do with it."""
    return ssh(node, "ovs-appctl ofproto/trace br0 %s" % spec, check=False)

def controller(node, *apps):
    """osken_book copied into /root of node, osken-manager started with
    the applications named, its OpenFlow port waited for, and its REST port
    when an application serves one."""
    r = run("cloonix cli %s scp -r %s %s:/root" % (NET, BOOK, node), check=False)
    if r.returncode:
        raise RuntimeError("scp of %s into %s refused: %s" % (
            BOOK, node, (r.stderr + r.stdout).strip() or "no answer"))
    ssh(node, "PYTHONPATH=/root nohup osken-manager "
              "--ofp-tcp-listen-port %d %s </dev/null >%s 2>&1 &"
              % (OF_PORT, " ".join("osken_book." + a for a in apps),
                 OSKEN_LOG))
    want = [OF_PORT] + ([8080] if any(a.startswith("rest_") for a in apps)
                        else [])
    def listening():
        out = ssh(node, "ss -ltn", check=False)
        return all(":%d " % p in out for p in want)
    if not until(listening, 30, 1):
        raise RuntimeError("osken-manager did not start on %s:\n%s"
                           % (node, osken_log(node)))

def attach(switches):
    """Each switch given c0 as its controller, the connection waited for."""
    def one(node):
        ssh(node, "ovs-vsctl set-controller br0 tcp:%s:%d" % (C0_IP, OF_PORT))
        if not until(lambda: "true" in ssh(
                node, "ovs-vsctl --columns=is_connected list controller",
                check=False), 30, 1):
            raise RuntimeError("%s never connected to c0" % node)
    in_parallel(one, list(switches), "set-controller")

def rest(node, method, path, body=None):
    """One call of the REST API of c0, run on c0 with curl; the line is
    printed with its JSON quotes escaped, so it pastes as it is."""
    cmd = "curl -s -X %s" % method
    if body is not None:
        cmd += " -d '%s'" % body
    cmd += " http://127.0.0.1:8080%s" % path
    show('cloonix cli %s ssh %s "%s"' % (NET, node, cmd.replace('"', '\\"')))
    r = subprocess.run(CLOONIX + ["cli", NET, "ssh", node, cmd],
                       capture_output=True, text=True,
                       stdin=subprocess.DEVNULL)
    if r.returncode:
        raise RuntimeError("%s: %s -> %s" % (node, cmd, (r.stderr or
                           r.stdout).strip() or "no output"))
    return r.stdout

def osken_log(node, pattern=None):
    """The log of osken-manager from its first "loading app", the last 30
    lines; the lines matching pattern when given."""
    if pattern is None:
        out = ssh(node, "cat %s" % OSKEN_LOG, check=False)
        start = out.find("loading app")
        return "\n".join(out[max(start, 0):].split("\n")[-30:])
    return ssh(node, "grep -E '%s' %s" % (pattern, OSKEN_LOG), check=False)

def wait_log(node, pattern, timeout=60):
    """The lines of the log of osken-manager matching pattern, waited for;
    empty at the timeout."""
    got = [""]
    def seen():
        got[0] = osken_log(node, pattern)
        return bool(got[0].strip())
    until(seen, timeout, 2)
    return got[0]

def reached(out):
    return " 0% packet loss" in out

def loss_of(out):
    """The packet loss of a ping, in percent, 100 when it says nothing."""
    m = re.search(r" ([0-9.]+)% packet loss", out or "")
    return float(m.group(1)) if m else 100.0

def port_config(node, port):
    """The config line of an OpenFlow port of br0: NO_FWD when stp blocks
    it."""
    out = ssh(node, "ovs-ofctl -O OpenFlow13 dump-ports-desc br0",
              check=False)
    m = re.search(r"^ %d\(.*?\n\s+config:\s+(.*)$" % port, out, re.M)
    return m.group(1).strip() if m else ""
