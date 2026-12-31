#!/usr/bin/env python3
"""sub_airchurn - an access point and a station of mac80211_hwsim radios
stay associated, and a ping between them never loses two in a row, while the
net adds and deletes containers: the medium of the airs is not held by the
commands suid-power runs for the containers (cloonix-box, umount, ip netns),
nor by the iw of a radio of another container, nor by the netlink calls that
make it.
hostapd and wpa_supplicant as in wifi/cnt_open.py, on an air of their own;
the churn is two containers with no radio, one with a radio, and one added
and deleted at once as the image probe of a demo does. The slowest ping is
printed with the step of the churn it was sent in, and each one lost. The
module is the host's: loaded here with sudo when absent, the test is skipped
without it.

    ./sub_airchurn.py [net] [peer]          defaults: nemo mito
"""
import re
import subprocess
import time
from sublib import *

AP, STA = "tiacAP", "tiacSTA"
CHURN = ("tiacX0", "tiacX1", "tiacX2", "tiacX3")
AIR = "tiacair"
AP_IP, STA_IP = "192.168.77.1", "192.168.77.10"
PING_SECS = 60
# the old medium in suid-power: 561 ms idle; its own process: 28 ms
WORST_MS = 200

AP_CONF = ("interface=wlan0\\ndriver=nl80211\\nssid=tiac-open\\nhw_mode=g\\n"
           "channel=1\\nauth_algs=1\\n")
STA_CONF = "network={\\n    ssid=\"tiac-open\"\\n    key_mgmt=NONE\\n}\\n"


def linked(node):
    return "Connected to" in ssh(node, "iw dev wlan0 link 2>&1", check=False,
                                 quiet=True)


def ap_sta_up():
    ssh(AP, "printf '%s' > /etc/hostapd.conf" % AP_CONF)
    ssh(AP, "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &",
        check=False)
    end = time.time() + 20
    while "AP-ENABLED" not in ssh(AP, "cat /tmp/hostapd.log", check=False,
                                  quiet=True):
        if time.time() > end:
            raise Fail("hostapd of %s did not come up:\n%s"
                       % (AP, ssh(AP, "cat /tmp/hostapd.log", check=False)))
        time.sleep(0.2)
    ssh(STA, "printf '%s' > /etc/wpa_wlan0.conf" % STA_CONF)
    ssh(STA, "ip link set dev wlan0 up")
    ssh(STA, "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf "
             "-f /tmp/wpa_wlan0.log", check=False)
    end = time.time() + 40
    while not linked(STA):
        if time.time() > end:
            raise Fail("%s did not join %s:\n%s" % (STA, AP, ssh(
                STA, "tail -n 20 /tmp/wpa_wlan0.log", check=False)))
        time.sleep(0.2)
    for node, addr in ((AP, AP_IP), (STA, STA_IP)):
        ssh(node, "ip addr add %s/24 dev wlan0" % addr)
        ssh(node, "ip link set dev wlan0 up")
    end = time.time() + 20
    while not ping(STA, AP_IP, 3, check=False):
        if time.time() > end:
            raise Fail("%s does not ping %s before the churn" % (STA, AP))
        time.sleep(0.2)


STEPS = []      # (time, the step of the churn begun then)


def step(what):
    STEPS.append((time.time(), what))


def churn():
    """The containers come and go as in a run of demos."""
    step("add cnt %s" % CHURN[0])
    add_cnt(CHURN[0], "v")
    step("add cnt %s" % CHURN[1])
    add_cnt(CHURN[1], "v")
    step("add cnt %s wlan=1" % CHURN[2])
    must(cli("add", "cnt", CHURN[2], "eth=1", CNT_ROOTFS, "wlan=1"),
         "add cnt %s with a radio" % CHURN[2])
    step("waiting for their agents")
    for n in CHURN[:3]:
        wait_answer(n)
    # the image probe of a demo: added, deleted at once
    step("add and del %s" % CHURN[3])
    must(cli("add", "cnt", CHURN[3], "eth=1", CNT_ROOTFS), "add cnt probe")
    must(cli("del", CHURN[3]), "del probe")
    for n in CHURN[:3]:
        step("del %s" % n)
        must(cli("del", n), "del %s" % n)
    step("waiting for them to go")
    for n in CHURN:
        wait_topo(n, False)
    step("after the churn")


def step_at(sent):
    during = [w for t, w in STEPS if t <= sent]
    return during[-1] if during else "before the churn"


def lost_pings(out, t0):
    """(the most lost in a row, their words): the numbers with no reply up to
    the last one, sent every 0.2 s."""
    got = dict((int(m.group(2)), float(m.group(1))) for m in
               re.finditer(r"\[([\d.]+)\] .*icmp_seq=(\d+) .*time=", out))
    row, most, words, at = 0, 0, [], t0
    for n in range(1, max(got) + 1 if got else 1):
        if n in got:
            row, at = 0, got[n]
            continue
        row += 1
        at += 0.2
        most = max(most, row)
        words.append("number %d %.1fs in, %s" % (n, at - t0, step_at(at)))
    return most, words


def slowest(out, t0):
    """The slowest reply of ping -D: its rtt, when it was sent after t0, and
    the step of the churn then."""
    worst = None
    for m in re.finditer(r"\[([\d.]+)\] .* time=([\d.]+) ms", out):
        sent, rtt = float(m.group(1)) - float(m.group(2)) / 1000, \
            float(m.group(2))
        if worst is None or rtt > worst[0]:
            worst = (rtt, sent)
    if worst is None:
        return ""
    return ", sent %.1fs in, %s" % (worst[1] - t0, step_at(worst[1]))


def sub_airchurn():
    if not module_loaded():
        return
    clean(AP, STA, *CHURN)
    try:
        for n in (AP, STA):
            must(cli("add", "cnt", n, "eth=1", CNT_ROOTFS, "wlan=1"),
                 "add cnt %s with a radio" % n)
        for n in (AP, STA):
            wait_answer(n)
            must(cli("plug", n, "wlan0", AIR), "plug %s wlan0 %s" % (n, AIR))
        ap_sta_up()
        cmd = ("timeout -s INT %d ping -D -i 0.2 -W 1 %s 2>&1"
               % (PING_SECS, AP_IP))
        show('cloonix cli %s ssh %s "%s" &' % (NET, STA, cmd))
        p = subprocess.Popen(CLOONIX + ["cli", NET, "ssh", STA, cmd],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, stdin=subprocess.DEVNULL)
        t0 = time.time()
        try:
            time.sleep(2)
            churn()
            took = time.time() - t0
            if took > PING_SECS - 10:
                raise Fail("the churn took %.0fs, the ping lasts %ds: it "
                           "did not cover it all" % (took, PING_SECS))
            out, _ = p.communicate(timeout=PING_SECS + 30)
        finally:
            if p.poll() is None:
                p.kill()
        m = re.search(r"([\d.]+)% packet loss", out)
        r = re.search(r"= [\d.]+/[\d.]+/([\d.]+)/", out)
        if not m or not r:
            raise Fail("the ping over the air gave:\n%s" % out[-600:])
        loss, worst = float(m.group(1)), float(r.group(1))
        print("      churn of %d containers in %.0fs; ping over the air: "
              "%g%% loss, worst rtt %.0f ms%s" % (len(CHURN), took, loss,
                                                 worst, slowest(out, t0)))
        most, words = lost_pings(out, t0)
        for w in words[:20]:
            print("      lost: " + w)
        beacon = ssh(STA, "grep -c BEACON-LOSS /tmp/wpa_wlan0.log; true",
                     check=False, quiet=True).split()
        lost = int(beacon[-1]) if beacon and beacon[-1].isdigit() else -1
        if loss > 1 or most > 1 or worst > WORST_MS or lost:
            raise Fail("the air stalled while containers came and went: "
                       "%g%% loss, worst rtt %.0f ms%s, %d BEACON-LOSS, "
                       "%s %s\n%s"
                       % (loss, worst, slowest(out, t0), lost, STA,
                          "still joined" if linked(STA) else "not joined",
                          ssh(STA, "tail -n 8 /tmp/wpa_wlan0.log",
                              check=False)))
        if not linked(STA):
            raise Fail("%s is no longer joined to %s after the churn"
                       % (STA, AP))
    finally:
        clean(AP, STA, *CHURN)


if __name__ == "__main__":
    run("airchurn", sub_airchurn)
