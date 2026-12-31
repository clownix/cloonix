"""ltelib - what the demos of an lte and of an nr share, written once.

An lte is one item: its cells enb1.., its PDNs pdn1.. and its UEs ue1..,
a PDN and a UE each on a lan of its own; an nr the same, its cells gnb1..,
its data networks dn1... "cloonix cli <net> cnf <item> show" gives one
line for the item, one per cell, one per PDN or DN, one per UE, key=value
words, read by item_show of demolib; "show events" the events of its UEs,
"<seconds> <kind> ue<k> enb<c> <value>", gnb<c> for an nr. Standard
library only.
"""
import re
import signal
import subprocess
import sys
import threading
import time

from demolib import CLOONIX, NET, capture, item_show, run, show, ssh, story

EVENT = re.compile(r"^\s*([\d.]+) (\S+) (ue\d+) ([eg]nb\d+) (-?\d+)\s*$")


def attached(lte, ues):
    """Every UE registered, its pdu session up for an nr, a tenth of a
    second after the item starts; asked again every 2 s, 30 s at most."""
    for _ in range(15):
        state = item_show(lte)
        if all(" registered " in state.get(ue, "") and
               "session=" not in state.get(ue, "").replace("session=up", "")
               for ue in ues):
            return state
        time.sleep(2)
    sys.exit("the UEs of %s never attached:\n%s"
             % (lte, "\n".join(item_show(lte).values())))


def events(lte, after=0.0, quiet=False):
    """The events after a time: (seconds, kind, ue, cell, value), each in
    the Comments panel unless quiet."""
    r = run("cloonix cli %s cnf %s show events" % (NET, lte), quiet=quiet, check=False)
    got = []
    for line in r.stdout.splitlines():
        m = EVENT.match(line)
        if m and float(m.group(1)) > after:
            got.append((float(m.group(1)), m.group(2), m.group(3),
                        m.group(4), int(m.group(5))))
            if not quiet:
                story("      " + line.strip())
    return got


def wait_event(lte, kind, ue, after, timeout):
    """The first event of that kind and UE after a time, None at the
    timeout."""
    end = time.time() + timeout
    while time.time() < end:
        for ev in events(lte, after, quiet=True):
            if (ev[1] == kind) and (ev[2] == ue):
                return ev
        time.sleep(0.5)
    return None


def now_of(lte):
    """The time of the last event, 0 none: what comes after it is new."""
    got = events(lte, quiet=True)
    return got[-1][0] if got else 0.0


class Pinger(threading.Thread):
    """Pings of a node to an address, five a second, in the background:
    the number lost once joined."""

    def __init__(self, node, addr, count):
        threading.Thread.__init__(self, daemon=True)
        self.node, self.addr, self.count, self.out = node, addr, count, ""
        self.start()

    def run(self):
        self.out = ssh(self.node, "ping -c %d -i 0.2 -W 1 %s"
                       % (self.count, self.addr), check=False)

    def lost(self):
        self.join()
        m = re.search(r"(\d+) packets transmitted, (\d+) received", self.out)
        return int(m.group(1)) - int(m.group(2)) if m else self.count


def air_records(item, during, seconds):
    """The records of the air of an lte or an nr captured while during()
    runs, then seconds: each its header of 32 bytes and its bytes."""
    lines, _err = capture("cloonix cli %s sniff %s --line" % (NET, item),
                          seconds, during)
    return [bytes.fromhex(l.split()[4]) for l in lines
            if l.startswith("pkt ") and len(l.split()) == 5]


def air_count(lte, seconds):
    """The records of the air of the lte a reader gets in that many
    seconds, None when the capture does not answer."""
    line = "cloonix cli %s sniff %s --count" % (NET, lte)
    show(line)
    p = subprocess.Popen(CLOONIX + line.split()[1:], stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True,
                         stdin=subprocess.DEVNULL)
    time.sleep(seconds)
    p.send_signal(signal.SIGINT)
    try:
        out, _ = p.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
        out, _ = p.communicate()
    m = re.search(r"total (\d+) packets", out)
    return int(m.group(1)) if m else None
