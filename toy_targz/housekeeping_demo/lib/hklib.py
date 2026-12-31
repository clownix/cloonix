"""hklib - what the demos of housekeeping_demo share: lldpd and its
neighbours, ptp4l and its management client pmc, avahi-daemon on its own
D-Bus. The rest is toylib.py.

The daemons run in the foreground of no one: started with nohup, their
log in /var/log. ptp4l runs free_running, it measures and steers nothing,
the clock of a container being its host's. avahi-daemon keeps root, with
--no-drop-root, and its D-Bus is a dbus-daemon of a configuration that
keeps root too: neither changes its uid, so they run with the single uid
mapping of a toy as well. lldpd drops to _lldpd. Standard library only.
"""
import json
import re
from demolib import ssh, story
from toylib import (
    need_module, opening, ping, proof, put_any, until, verdict)

# What the demos import from here, toylib re-exported with it.
__all__ = ["need_module", "opening", "ping", "proof", "put_any", "until",
           "verdict", "say", "lldpd_up", "neighbours", "ptp4l_up", "pmc",
           "gm_of", "identity_of", "current", "avahi_up"]


def say(line):
    """One line of result in the Comments panel, a blank line after it."""
    story("    %s" % line)
    story()


LLDPD_CONF = """\
configure system hostname %s
configure lldp tx-interval %d
configure lldp portidsubtype ifname
"""


def lldpd_up(node, tx=2):
    """lldpd on every eth of node, its name the name of node, a frame every
    tx seconds, the port id the name of the interface."""
    ssh(node, "mkdir -p /etc/lldpd.d")
    put_any(node, "/etc/lldpd.d/demo.conf", LLDPD_CONF % (node, tx))
    ssh(node, "lldpd -I 'eth*' </dev/null >/var/log/lldpd.log 2>&1")
    if not until(lambda: "Chassis" in ssh(node, "lldpcli show chassis",
                                          check=False), 10, 0.5):
        raise RuntimeError("lldpd did not start on %s:\n%s" % (
            node, ssh(node, "cat /var/log/lldpd.log", check=False)))
    ssh(node, "lldpcli -c /etc/lldpd.d/demo.conf >/dev/null")


def neighbours(node):
    """[(local interface, chassis name, port id, management ip,
    [capabilities enabled], protocol)] of lldpcli on node."""
    out = ssh(node, "lldpcli -f json0 show neighbors", check=False)
    try:
        doc = json.loads(out)
    except ValueError:
        return []
    got = []
    for lldp in doc.get("lldp", []):
        for itf in lldp.get("interface", []):
            ch = (itf.get("chassis") or [{}])[0]
            port = (itf.get("port") or [{}])[0]
            name = (ch.get("name") or [{}])[0].get("value")
            pid = (port.get("id") or [{}])[0].get("value")
            ip = (ch.get("mgmt-ip") or [{}])[0].get("value")
            caps = [c.get("type") for c in ch.get("capability", [])
                    if c.get("enabled")]
            got.append((itf.get("name"), name, pid, ip, caps,
                        itf.get("via")))
    return got


PTP4L_CONF = """\
[global]
time_stamping           software
network_transport       UDPv4
delay_mechanism         E2E
free_running            1
priority1               %d
logAnnounceInterval     0
logSyncInterval         0
logMinDelayReqInterval  0
announceReceiptTimeout  3
[eth0]
delayAsymmetry          %d
"""


def ptp4l_up(node, priority1=128, asymmetry=0):
    """ptp4l on eth0 of node, software timestamps, UDP over IPv4, free
    running; started again if it runs."""
    ssh(node, "mkdir -p /etc/linuxptp")
    put_any(node, "/etc/linuxptp/demo.conf", PTP4L_CONF % (priority1,
                                                          asymmetry))
    ssh(node, "pkill -x ptp4l; sleep 0.5; nohup ptp4l -f "
              "/etc/linuxptp/demo.conf -m </dev/null >/var/log/ptp4l.log "
              "2>&1 &", check=False)
    if not until(lambda: "PORT_DATA_SET" in pmc(node, "GET PORT_DATA_SET"),
                 10, 0.5):
        raise RuntimeError("ptp4l did not start on %s:\n%s" % (
            node, ssh(node, "cat /var/log/ptp4l.log", check=False)))


def pmc(node, *queries):
    """The answers of the ptp4l of node, by its unix socket."""
    return ssh(node, "pmc -u -b 0 %s </dev/null" % " ".join(
        "'%s'" % q for q in queries), check=False)


def field(text, name):
    m = re.search(r"\b%s\s+(\S+)" % re.escape(name), text)
    return m.group(1) if m else None


def gm_of(node):
    """The grandmaster node follows, its port state."""
    out = pmc(node, "GET PARENT_DATA_SET", "GET PORT_DATA_SET")
    return field(out, "grandmasterIdentity"), field(out, "portState")


def identity_of(node):
    return field(pmc(node, "GET DEFAULT_DATA_SET"), "clockIdentity")


def current(node):
    """offsetFromMaster and meanPathDelay of node, in ns."""
    out = pmc(node, "GET CURRENT_DATA_SET")
    try:
        return (float(field(out, "offsetFromMaster")),
                float(field(out, "meanPathDelay")))
    except (TypeError, ValueError):
        return None, None


AVAHI_CONF = """\
[server]
host-name=%s
use-ipv4=yes
use-ipv6=no
allow-interfaces=eth0
enable-dbus=yes
ratelimit-interval-usec=1000000
ratelimit-burst=1000

[wide-area]
enable-wide-area=no

[publish]
publish-hinfo=no
publish-workstation=no
"""
# A system bus that keeps root and lets everyone talk: the one of Debian
# changes to the user messagebus, refused with a single uid mapping.
DBUS_CONF = """\
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>system</type>
  <listen>unix:path=/run/dbus/system_bus_socket</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow user="*"/>
    <allow own="*"/>
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
  </policy>
</busconfig>
"""


def avahi_up(node, hostname):
    """dbus-daemon and avahi-daemon on node, its mDNS name hostname.local;
    the resolver of node asks mDNS for the names in .local."""
    ssh(node, "mkdir -p /etc/avahi/services /etc/dbus-1")
    put_any(node, "/etc/avahi/avahi-daemon.conf", AVAHI_CONF % hostname)
    put_any(node, "/etc/dbus-1/demo.conf", DBUS_CONF)
    ssh(node, "sed -i 's/^hosts:.*/hosts: files mdns4_minimal "
              "[NOTFOUND=return] dns/' /etc/nsswitch.conf")
    ssh(node, "test -s /etc/machine-id || dbus-uuidgen --ensure=/etc/machine-id")
    ssh(node, "mkdir -p /run/dbus; nohup dbus-daemon "
              "--config-file=/etc/dbus-1/demo.conf --nofork --nopidfile "
              "</dev/null >/var/log/dbus.log 2>&1 &")
    until(lambda: "socket" in ssh(node, "test -S /run/dbus/system_bus_socket "
                                        "&& echo socket", check=False), 10, 0.5)
    ssh(node, "nohup avahi-daemon --no-drop-root --no-chroot --no-rlimits "
              "</dev/null >/var/log/avahi.log 2>&1 &")
    if not until(lambda: "Server startup complete" in ssh(
            node, "cat /var/log/avahi.log", check=False), 15, 0.5):
        raise RuntimeError("avahi-daemon did not start on %s:\n%s" % (
            node, ssh(node, "cat /var/log/avahi.log", check=False)))
