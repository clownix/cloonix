"""satlib - what the demos of a sat share, written once.

A sat is one item: its gateways gw1.. and terminals st1.., each on a lan
of its own. "cloonix cli <net> cnf <sat> show" gives one line for the
sat, one per gateway, one per terminal, key=value words, read by
item_show of demolib. Standard library only.
"""
import sys
import time

from demolib import Tap, failed, item_show, parse_bytes_line, pings, story


def logged_on(sat, terminals):
    """Every terminal logged on, half a second after the sat starts; asked
    again every 2 s, 30 s at most."""
    for _ in range(15):
        state = item_show(sat)
        if all(" logged " in state.get(st, "") for st in terminals):
            return state
        time.sleep(2)
    sys.exit("the terminals of %s never logged on:\n%s"
             % (sat, "\n".join(item_show(sat).values())))


class Wire(Tap):
    """The echo requests on one wire, the time of each by sequence."""

    def __init__(self, node):
        self.seen = {}
        Tap.__init__(self, node, 0, "icmp")

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live = True
                self.ready_evt.set()
                continue
            pkt = parse_bytes_line(line) if line.startswith("pkt ") else None
            d = pkt["data"] if pkt else b""
            # ethernet, ipv4, icmp echo request: its sequence number
            if len(d) < 34 or d[12:14] != b"\x08\x00" or d[23] != 1:
                continue
            icmp = 14 + (d[14] & 0x0f) * 4
            if len(d) >= icmp + 8 and d[icmp] == 8:
                seq = int.from_bytes(d[icmp + 6:icmp + 8], "big")
                with self.lock:
                    self.seen.setdefault(seq, pkt["when"])
        self.ready_evt.set()

    def clear(self):
        with self.lock:
            self.seen = {}


def wires(nodes):
    """A Wire on eth0 of each node, [] when one of them cannot be sniffed."""
    got = [Wire(n) for n in nodes]
    if all(w.ready() for w in got):
        return got
    for w in got:
        w.stop()
    return []


def one_way(pair):
    """ms from the first wire to the second, the mean over the echo
    requests seen on both; None when none was."""
    if not pair:
        return None
    a, b = pair
    with a.lock, b.lock:
        both = [b.seen[s] - a.seen[s] for s in a.seen if s in b.seen]
    return 1000.0 * sum(both) / len(both) if both else None


def cross(pair, src, dst, low, high, what):
    """Five pings of src to dst, their round trip between low and high ms,
    and the time on the two wires of pair when they were caught."""
    for w in pair:
        w.clear()
    loss, rtts = pings(src, dst)
    time.sleep(1)
    ow = one_way(pair)
    rtt = sum(rtts) / len(rtts) if rtts else None
    if rtt is not None:
        story("      round trip %s to %s, %s: %.0f ms" % (src, dst, what, rtt))
    if ow is not None:
        story("      the echo request, wire of %s to wire of %s: %.0f ms"
              % (pair[0].node, pair[1].node, ow))
    story()
    if rtt is None:
        sys.exit("%s to %s, %s: no reply" % (src, dst, what))
    if loss or not low <= rtt <= high:
        failed("%s to %s, %s: %s%% loss, round trip %s ms, %d to %d wanted"
               % (src, dst, what, loss, rtt, low, high))
    return rtt, ow
