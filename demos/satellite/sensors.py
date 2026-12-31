#!/usr/bin/env python3
r"""sensors - pipeline sensors on Slotted Aloha, no slot reserved.

    ./sensors.py [net]             the net defaults to nemo

One sat, a gateway and four terminals on Slotted Aloha; a control centre
behind the gateway, a well of a pipeline behind each terminal; one subnet
across the satellite::

                        control 10.0.0.1
                     (broker and subscriber)
                              |
                            lan_gw
                              |
                              G1
                         [ sat sat1 ]
                        T1  T2  T3  T4
                       /    |    |    \
                 lan_st1 lan_st2 lan_st3 lan_st4
                    |       |       |       |
                  well1   well2   well3   well4
                   .11     .12     .13     .14

A sensor sends a few bytes a minute: reserving it slots every superframe
would waste the return band. On Slotted Aloha a terminal sends when it
has something to send, in slots it draws at random, each packet twice;
the gateway acknowledges what it decodes, and a packet with no
acknowledgement is sent again after a random backoff. MQTT, the protocol
of the readings, was written for pipelines over satellite.

  ACT 1  a quiet sky: each well publishes a reading to the broker of the
         control centre, in the 123 slots of a frame of 80 ms.
  ACT 2  a busy sky with DSA: 60 packets of other terminals in every
         frame; two replicas meeting others in their slots are both
         lost, the wells send again and again.
  ACT 3  the same sky with CRDSA: the gateway decodes a packet alone in
         its slot, takes its replica out of the other slot, and decodes
         what that frees; the readings come through.

Image: mqtt_trixie (mosquitto and mosquitto-clients)
Size:  5 containers, 5 lans, 1 sat

THE PACKET TO CATCH
-------------------
  A reading, a PUBLISH of MQTT on tcp 1883, arriving at the control
  centre:

    cloonix cli nemo cnf control eth0 sniff=on
    cloonix cli nemo sniff control eth0 --dump tcp port 1883

  On the satellite, each replica of Slotted Aloha, decoded or collided,
  in the webshark of the sat with the filter sat.verdict == 3:

    cloonix cli nemo cnf sat1 sniff=on
"""
import os
import re
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, build, check_net, choose_rootfs, erase_net, failed, field,
    guarded, hold, in_parallel, item_show, needs_subuid, num, place, put,
    run, ssh, step, story, tools_present)
from satlib import logged_on

ROOTFS_CHOICES = ("mqtt_trixie",)

HISTORY = """\
Norman Abramson linked the islands of Hawaii by radio in 1971: a terminal of
ALOHAnet sent when it had something, and again when no answer came. Slots
doubled what it carries, in 1972. At the European Space Agency, CRDSA, of
2007, sends each packet twice and uses the ones read to find the others.

Today: the logon of every satellite terminal and the short messages of
sensors, buoys and trucks go at random.
"""

CONTROL = "control"
WELLS = ("well1", "well2", "well3", "well4")
ALL = (CONTROL,) + WELLS
SAT = "sat1"
TERMS = ("st1", "st2", "st3", "st4")
LAN_GW = "lan_gw"
ADDR = {CONTROL: "10.0.0.1", "well1": "10.0.0.11", "well2": "10.0.0.12",
        "well3": "10.0.0.13", "well4": "10.0.0.14"}
WIRING = {
    CONTROL: [(0, LAN_GW, "10.0.0.1/24")],
    "well1": [(0, "lan_st1", "10.0.0.11/24")],
    "well2": [(0, "lan_st2", "10.0.0.12/24")],
    "well3": [(0, "lan_st3", "10.0.0.13/24")],
    "well4": [(0, "lan_st4", "10.0.0.14/24")],
}
GATEWAY = {}
ATTACH = (("gw1", LAN_GW), ("st1", "lan_st1"), ("st2", "lan_st2"),
          ("st3", "lan_st3"), ("st4", "lan_st4"))
LOG = "/tmp/readings.log"
LOAD = 60                    # packets of other terminals in each frame

LAYOUT = {
    CONTROL: (0, -260),
    LAN_GW: (0, -170),
    SAT: (0, -60),
    "lan_st1": (-330, 60),
    "lan_st2": (-110, 60),
    "lan_st3": (110, 60),
    "lan_st4": (330, 60),
    "well1": (-330, 160),
    "well2": (-110, 160),
    "well3": (110, 160),
    "well4": (330, 160),
}

ETHS = {
    (CONTROL, "eth0"): 180,
    (SAT, "gw1"): 0,
    (SAT, "st1"): 250,
    (SAT, "st2"): 223,
    (SAT, "st3"): 137,
    (SAT, "st4"): 110,
    ("well1", "eth0"): 0,
    ("well2", "eth0"): 0,
    ("well3", "eth0"): 0,
    ("well4", "eth0"): 0,
}

BROKER_CONF = """listener 1883 0.0.0.0
allow_anonymous true
user root
persistence false
log_dest file /var/log/mosquitto/mosquitto.log
"""

def broker_start():
    ssh(CONTROL, "mkdir -p /etc/mosquitto /var/log/mosquitto")
    put(CONTROL, "/etc/mosquitto/mosquitto.conf", BROKER_CONF)
    ssh(CONTROL, "mosquitto -c /etc/mosquitto/mosquitto.conf -d "
                 "</dev/null >/dev/null 2>&1", check=False)
    for _ in range(40):
        if ssh(CONTROL, "ss -ltn | grep -q ':1883 ' && echo up",
               check=False).strip():
            break
        time.sleep(0.5)
    else:
        sys.exit("mosquitto did not start on %s:\n%s"
                 % (CONTROL, ssh(CONTROL, "cat /var/log/mosquitto/"
                                          "mosquitto.log", check=False)))
    ssh(CONTROL, "mosquitto_sub -h 127.0.0.1 -t 'pipeline/#' -F '%%U %%t "
                 "%%p' </dev/null >%s 2>&1 &" % LOG, check=False)

def readings():
    """The lines of the subscriber: arrival time, topic, payload."""
    out = ssh(CONTROL, "cat %s" % LOG, check=False)
    return [l.split(None, 2) for l in out.splitlines()
            if re.match(r"^\d+\.\d+ pipeline/", l)]

def round_of(value, what):
    """Each well publishes value once, all at the same time; the delay of
    each reading at the control centre, the tries that collided."""
    seen = len(readings())
    before = item_show(SAT)
    t0 = time.time()

    def publish(well):
        out = ssh(well, "timeout 120 mosquitto_pub -h %s -t pipeline/%s/"
                        "pressure -m '%s bar' -i %s 2>&1; echo rc=$?"
                  % (ADDR[CONTROL], well, value, well), check=False)
        return "%s after %.1f s" % (" ".join(out.split()), time.time() - t0)
    pubs = in_parallel(publish, list(WELLS), "mosquitto_pub")
    got = []
    for _ in range(60):
        got = readings()[seen:]
        if len(got) >= len(WELLS):
            break
        time.sleep(2)
    after = item_show(SAT)

    def moved(st, key):
        return int(num(after.get(st), key) - num(before.get(st), key))

    def total(key):
        return sum(moved(st, key) for st in TERMS)
    story()
    for when, topic, payload in got:
        story("      %-26s %-10s after %5.1f s"
              % (topic, payload, float(when) - t0))
    story()
    story("      %s: %d of 4 readings; aloha packets acked %d, tries "
          "collided %d, given up %d" % (what, len(got), total("sa_ok"),
                                         total("sa_coll"), total("sa_drop")))
    story()
    if len(got) != len(WELLS):
        heard = set(topic.split("/")[1] for _, topic, _ in got)
        failed("%s: %d readings of %d at the control centre; %s"
               % (what, len(got), len(WELLS), "; ".join(
                   "%s: mosquitto_pub %s, %s sa_ok=%d sa_coll=%d "
                   "sa_drop=%d" % (w, pubs[w], st, moved(st, "sa_ok"),
                                   moved(st, "sa_coll"),
                                   moved(st, "sa_drop"))
                   for w, st in zip(WELLS, TERMS) if w not in heard)))
    return total("sa_coll")

def main():
    step("checking the net and the image")
    check_net()
    needs_subuid()
    rootfs = choose_rootfs()
    story(HISTORY)
    story("""
                    control 10.0.0.1
                          |
                       [sat1]
              /       |       |       \\
           well1    well2   well3    well4
            .11      .12     .13      .14

    A gateway at the control centre, a terminal at each well, the four
    terminals on Slotted Aloha: nothing reserved, nothing scheduled.
""")

    step("erasing the net, then placing the items")
    erase_net()
    place()

    step("five containers, the sat on Slotted Aloha, a broker")
    build(rootfs)
    tools_present(CONTROL, "mosquitto")
    tools_present(WELLS[0], "mosquitto_pub")
    r = run("cloonix cli %s add sat %s gateways=1 terminals=4" % (NET, SAT), check=False)
    if r.returncode:
        sys.exit("add sat %s refused: %s"
                 % (SAT, (r.stdout + r.stderr).strip() or "no reason given"))
    for side, lan in ATTACH:
        r = run("cloonix cli %s plug %s %s %s" % (NET, SAT, side, lan), check=False)
        if r.returncode:
            sys.exit("plug %s %s %s refused: %s"
                     % (SAT, side, lan, (r.stdout + r.stderr).strip()))
    run("cloonix cli %s cnf %s gw1 aloha_bw=1000" % (NET, SAT), check=False)
    run("cloonix cli %s cnf %s access=aloha" % (NET, SAT), check=False)
    broker_start()
    state = logged_on(SAT, TERMS)
    for w in WELLS:
        ssh(w, "ping -c 1 -W 6 %s" % ADDR[CONTROL], check=False)

    step("act 1: a quiet sky, each well publishing a reading")
    story()
    story("      gw1 aloha_slots=%s   st1 access=%s"
          % (field(state["gw1"], "aloha_slots"),
             field(state["st1"], "access")))
    story()
    story("    1000 kHz of the return band for Slotted Aloha: 41 slots of")
    story("    536 symbols a superframe, 123 in a frame of three. A packet")
    story("    of waveform 3 carries 37 bytes, 22 of RLE after its header;")
    story("    each goes in two slots drawn at random, three a frame at most.")
    round_of("41.2", "quiet sky")
    story("    No slot asked for, none reserved: the wells sent when they")
    story("    had a reading, and the gateway acknowledged each packet.")
    hold()

    step("act 2: a busy sky, DSA")
    run("cloonix cli %s cnf %s gw1 aloha=dsa aloha_simu=%d"
        % (NET, SAT, LOAD), check=False)
    dsa = round_of("41.3", "busy sky, dsa")
    story("    60 packets of other terminals in every frame, 120 replicas")
    story("    in 123 slots: with one pass, a packet is decoded only when")
    story("    one of its two replicas is alone in its slot. A well waits")
    story("    10 frames for the acknowledgement, then a random backoff, and")
    story("    sends the packet again, 5 times at most.")
    hold()

    step("act 3: the same sky, CRDSA")
    run("cloonix cli %s cnf %s gw1 aloha=crdsa" % (NET, SAT), check=False)
    crdsa = round_of("41.4", "busy sky, crdsa")
    story("    Each packet decoded frees the slot of its replica, which")
    story("    may hold the last replica left of another packet: decoded")
    story("    in turn. Collided tries: %d with DSA, %d with CRDSA."
          % (dsa, crdsa))
    if dsa <= crdsa:
        failed("collided tries: %d with dsa, %d with crdsa; fewer with "
               "crdsa wanted" % (dsa, crdsa))
    hold()
    run("cloonix cli %s cnf %s gw1 aloha_simu=0" % (NET, SAT), check=False)

    story("""
The sat is left in place, quiet sky. Things to try:

  three replicas of each packet, CRDSA carrying a heavier sky:
cloonix cli %s cnf %s replicas=3
cloonix cli %s cnf %s gw1 aloha_simu=80:3

  the wells on dama, a cra reserved for each, nothing random left:
cloonix cli %s cnf %s access=dama

  the replicas in the webshark of the sat, filter sat.verdict == 3:
cloonix cli %s cnf %s sniff=on
""" % (NET, SAT, NET, SAT, NET, SAT, NET, SAT))

if __name__ == "__main__":
    guarded(main, list(ALL) + [SAT])
