"""wifilib - what the wifi demos share, written once.

The radios of a cnt or a kvm come from wlan=N; they are wlan0.. inside
it, and plug puts wlan<i> on an air. The cnt radios start on the air
cntwifi, the kvm radios on kvmwifi. An air is captured by its name:
"cloonix cli <net> sniff <air>" gives radiotap
802.11 frames. Names in capitals read through DEMO (WIRING, RADIOS,
ROOTFS_CHOICES, ALL, ADDR) are the constants of the demo being run.
Standard library only.
"""
import os
import subprocess
import sys
import threading
import time
import __main__ as DEMO

from demolib import (CLOONIX, NET, cli, failed, modules_warning, put, show,
                     ssh, story, trace, unavailable)


def hwsim_on_host():
    """The radios are phys of mac80211_hwsim, a module cloonix never loads:
    checked before any radio is made, HOST_MODULES naming it."""
    local = os.path.isdir("/var/lib/cloonix/" + NET)
    if local and os.path.isdir("/sys/module") and \
       not os.path.isdir("/sys/module/mac80211_hwsim"):
        unavailable(modules_warning([m for m in DEMO.HOST_MODULES
                                     if m.startswith("mac80211_hwsim")]))


def create_radio_cnt(node, rootfs):
    """One container with its eths and its radios, retried while a name of
    the previous run is still torn down."""
    eth = "eth=%d" % len(DEMO.WIRING[node])
    last = ""
    for attempt in range(15):
        r = cli("add", "cnt", node, eth, rootfs,
                "wlan=%d" % DEMO.RADIOS[node], check=False)
        if r.returncode == 0:
            if attempt:
                trace("%s created on attempt %d", node, attempt + 1)
            return
        last = (r.stdout + r.stderr).strip()
        time.sleep(2)
    raise RuntimeError("%s was never created. The server said: %s"
                       % (node, last or "nothing at all"))


def hostapd(node, conf, name="hostapd"):
    """An access point: hostapd on the configuration given, AP-ENABLED."""
    put(node, "/etc/%s.conf" % name, conf)
    ssh(node, "hostapd /etc/%s.conf </dev/null >/tmp/%s.log 2>&1 &"
              % (name, name), check=False)
    for _ in range(40):
        out = ssh(node, "cat /tmp/%s.log 2>/dev/null" % name, check=False)
        if "AP-ENABLED" in out:
            return
        if "Could not" in out or "failed" in out.lower():
            break
        time.sleep(0.5)
    sys.exit("hostapd of %s did not come up:\n%s"
             % (node, ssh(node, "cat /tmp/%s.log" % name, check=False)))


def link(node, iface="wlan0"):
    return ssh(node, "iw dev %s link 2>&1" % iface, check=False)


def wait_link(node, connected, secs, iface="wlan0"):
    end = time.time() + secs
    while time.time() < end:
        if ("Connected to" in link(node, iface)) == connected:
            return True
        time.sleep(2)
    return False


def joins(node, iface="wlan0"):
    """The joins of wpa_supplicant with its keys in place: associated is not
    joined, CTRL-EVENT-CONNECTED comes after the 4-way handshake."""
    out = ssh(node, "grep -c CTRL-EVENT-CONNECTED /tmp/wpa_%s.log" % iface,
              check=False).strip()
    return int(out) if out.isdigit() else 0


def wait_joined(node, before, secs, iface="wlan0"):
    """Joined again since joins() gave before."""
    end = time.time() + secs
    while time.time() < end:
        if ("Connected to" in link(node, iface) and
                joins(node, iface) > before):
            return True
        time.sleep(2)
    return False


def station(node, conf, iface="wlan0", secs=40):
    """A station: wpa_supplicant on the configuration given, joined."""
    put(node, "/etc/wpa_%s.conf" % iface, conf)
    ssh(node, "ip link set dev %s up" % iface)
    ssh(node, "rm -f /tmp/wpa_%s.log; wpa_supplicant -B -i %s -D nl80211 "
              "-c /etc/wpa_%s.conf -f /tmp/wpa_%s.log"
        % (iface, iface, iface, iface), check=False)
    if not wait_joined(node, 0, secs, iface):
        sys.exit("%s did not join:\n%s" % (node, ssh(
            node, "tail -n 20 /tmp/wpa_%s.log" % iface, check=False)))


def wifi_state(nodes, iface="wlan0", air_name=None):
    """On a failure: the links of the air as its medium sees them, what
    each radio, hostapd and wpa_supplicant say, and for a kvm what its agent
    counts (/run/cloonix_wifi: its peers, its unicasts lost, the frames
    hwsim refused), into the log of the demo, kept short so that the tail
    of the log a test shows holds every node."""
    if air_name:
        r = cli("cnf", air_name, "show", check=False)
        for line in (r.stdout or r.stderr).splitlines():
            story("  " + line)
    for n in nodes:
        story("  --- %s ---" % n)
        for cmd in ("iw dev %s link | head -n 3" % iface,
                    "iw dev %s station dump | grep -E 'Station|inactive|"
                    "packets|tx retries|tx failed|authorized|associated:'"
                    % iface,
                    "ip -br addr show dev %s; ip neigh show dev %s"
                    % (iface, iface),
                    "tail -n 6 /tmp/hostapd.log /tmp/wpa_%s.log" % iface,
                    "cat /run/cloonix_wifi"):
            for line in ssh(n, "(%s) 2>&1" % cmd, check=False).splitlines():
                if "No such file" not in line and "impossible d" not in line:
                    story("    " + line.strip())


def address(node, iface, addr):
    ssh(node, "ip addr add %s dev %s" % (addr, iface))
    ssh(node, "ip link set dev %s up" % iface)


def adhoc(node, iface="wlan0"):
    """iface in the ad hoc cell demoadhoc of channel 1, ADDR/24 on it."""
    ssh(node, "iw dev %s set type ibss" % iface)
    ssh(node, "ip link set dev %s up" % iface)
    ssh(node, "iw dev %s ibss join demoadhoc 2412" % iface)
    ssh(node, "ip addr add %s/24 dev %s" % (DEMO.ADDR[node], iface))


def cell(node, iface="wlan0"):
    """The ad hoc cell joined, empty before: iw prints Joined IBSS <bssid>."""
    out = link(node, iface).split()
    return out[out.index("IBSS") + 1] if "IBSS" in out else ""


def wait_cell(node, want="", secs=30):
    end = time.time() + secs
    while time.time() < end:
        got = cell(node)
        if got and (not want or got == want):
            return got
        time.sleep(2)
    return cell(node)


def ping(node, target, count=5):
    """Every echo answered, or the ping printed: a failure explains itself."""
    out = ssh(node, "ping -c %d -W 2 %s 2>&1" % (count, target), check=False)
    ok = " 0% packet loss" in out
    if not ok:
        story("  ping from %s to %s, not every echo answered:" % (node, target))
        for ln in (out.strip() or "no output from the ssh").splitlines():
            story("  | " + ln)
    return ok, out


def ping_until(node, target, nodes, air_name=None, secs=60):
    """Every echo answered within secs, or the state of nodes and air_name
    told and the failure of the last ping noted, the demo going on."""
    ok, out = False, ""
    end = time.time() + secs
    while time.time() < end and not ok:
        ok, out = ping(node, target)
        if not ok:
            time.sleep(3)
    if not ok:
        wifi_state(nodes, air_name=air_name)
        failed("%s does not ping %s over the air:\n%s" % (node, target, out))


def air(name, secs, during=None):
    """The 802.11 frames of an air while during() runs, radiotap cut off.
    An air is born not captured: cnf <air> sniff=on."""
    cli("cnf", name, "sniff=on")
    cmd = ["cli", NET, "sniff", name, "--line"]
    show("cloonix " + " ".join(cmd))
    p = subprocess.Popen(CLOONIX + cmd, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True,
                         stdin=subprocess.DEVNULL)
    lines = []
    reader = threading.Thread(target=lambda: lines.extend(p.stdout),
                              daemon=True)
    reader.start()
    try:
        time.sleep(1)
        if during:
            during()
        time.sleep(secs)
    finally:
        p.terminate()
    try:
        err = p.communicate(timeout=5)[1] or ""
    except subprocess.TimeoutExpired:
        p.kill()
        err = ""
    reader.join(2)
    return frames_of(lines, err, name)


def frames_of(lines, err, name):
    """The 802.11 frames of the lines of a sniff --line of an air, radiotap
    cut off; the demo stopped if the air was not captured."""
    if not any(ln.startswith("hdr ") for ln in lines):
        sys.exit("the air %s is not captured: %s"
                 % (name, err.strip() or "no answer"))
    frames = []
    for ln in lines:
        f = ln.split()
        if len(f) >= 5 and f[0] == "pkt":
            b = bytes.fromhex(f[4])
            rt = b[2] | (b[3] << 8) if len(b) > 4 else len(b)
            frames.append(b[rt:])
    return frames

def kind(frame):
    """(type, subtype) of an 802.11 frame: 0 management, 2 data."""
    return ((frame[0] >> 2) & 3, frame[0] >> 4) if frame else (-1, -1)


def payload(frame):
    """The ethertype and the bytes after LLC/SNAP of a clear data frame."""
    t, sub = kind(frame)
    if t != 2 or (frame[1] & 0x40) or (sub & 4):
        return None, b""
    off = 24 + (6 if (frame[1] & 3) == 3 else 0) + (2 if sub & 8 else 0)
    snap = frame[off:off + 8]
    if len(snap) < 8 or snap[:3] != b"\xaa\xaa\x03":
        return None, b""
    return (snap[6] << 8) | snap[7], frame[off + 8:]


def count_icmp(frames):
    return sum(1 for f in frames
               if payload(f)[0] == 0x0800 and len(payload(f)[1]) > 9
               and payload(f)[1][9] == 1)


def count_eapol(frames):
    return sum(1 for f in frames if payload(f)[0] == 0x888e)


def count_protected(frames):
    return sum(1 for f in frames if kind(f)[0] == 2 and (f[1] & 0x40))


def count_mgmt(frames, subtype):
    return sum(1 for f in frames if kind(f) == (0, subtype))


def count_sae(frames):
    """Authentication frames of algorithm 3, SAE: commit and confirm."""
    return sum(1 for f in frames if kind(f) == (0, 11) and len(f) >= 26
               and (f[24] | (f[25] << 8)) == 3)
