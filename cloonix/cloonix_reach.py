# cloonix_reach.py - "cloonix cli <net> dump reach": which guest answers a
# ping from which, as one table, to find what a topology does not carry.
import re
import threading
import time

# a table past it is unreadable, and its pings grow as its square
MAX_GUESTS = 40
# the seconds a guest is given for each of its two rounds
ROUND_S = 20
MAX_SAID = 1 << 20

ADDR = re.compile(r"^\d+:\s+(\S+?)(?:@\S+)?\s+inet6?\s+([\da-fA-F.:]+)/(\d+)"
                  r"(.*)$")

ADDRS_CMD = "ip -o addr show"
# one ping each, all at once; "noping" where the guest has none
PINGS_CMD = ("command -v ping >/dev/null 2>&1 || { echo noping; exit 0; }; "
             "for a in %s; do "
             "(ping -c 1 -W 1 $a >/dev/null 2>&1 && echo ok $a || echo no $a) & "
             "done; wait")


def topology(door):
    """The topology the server holds, one round trip."""
    door.send_json({"fctident": "event_topo_sub", "tid": 0})
    while True:
        got = door.recv_json()
        if got is None:
            return None
        if got.get("fctident") == "event_topo":
            return got


def guests(topo):
    """(answering, not answering): the cnt and kvm, by name."""
    up, down = [], []
    for kind in ("cnt", "kvm"):
        for g in topo.get(kind) or []:
            (up if g.get("ping_ok") else down).append(g.get("name", "?"))
    return sorted(up), sorted(down)


def answer(cl, mkleg, cmd, limit):
    """(exit code, stdout, stderr) of cmd run in the guest, no code and why
    in stderr when the guest is not reached, when its pipe breaks, past limit
    seconds or MAX_SAID bytes."""
    end = time.time() + limit
    said = (bytearray(), bytearray())

    def keep(some):
        def more(data):
            some.extend(data)
            if len(some) > MAX_SAID:
                raise IOError("more than %d bytes said" % MAX_SAID)
            if time.time() > end:
                raise IOError("not ended after %d s" % limit)
        return more

    try:
        leg = mkleg()
    except (OSError, IOError) as err:
        return None, "", str(err)
    try:
        leg.sock.settimeout(limit)
        cxp = cl.Cxp(leg)
        cxp.send(cl.OP_EXEC, {"cmd": "exec < /dev/null\n" + cmd})
        code = cxp.pump(keep(said[0]), keep(said[1]))
        if not cxp.exit_info:
            raise IOError("not ended after %d s" % limit if leg.quiet else
                          "the guest closed the pipe")
    except (OSError, IOError, ValueError) as err:
        return None, "", str(err)
    finally:
        leg.close()
    return (code,) + tuple(s.decode("utf-8", "replace") for s in said)


def run_in(cl, mkleg, cmd):
    """The stdout of cmd run in the guest, None when it could not run."""
    code, out, _ = answer(cl, mkleg, cmd, ROUND_S)
    return None if code is None else out


def addresses(text):
    """[(interface, address, prefix)] of ip -o addr, ipv4 and ipv6: lo, the
    link-local fe80::/10, one per link and pinged only with its interface,
    and an ipv6 still in its duplicate address detection left out."""
    found = []
    for line in (text or "").splitlines():
        m = ADDR.match(line)
        if not m or m.group(1) == "lo":
            continue
        addr, rest = m.group(2), m.group(4).split()
        if addr.startswith("127.") or ":" in addr and (
                "link" in rest or "host" in rest or
                "tentative" in rest and "dadfailed" not in rest):
            continue
        found.append((m.group(1), addr, m.group(3)))
    return found


def in_parallel(names, fn):
    """{name: fn(name)}, each in its thread; fn has its own bound. An error
    in one is raised here; one that exits is not in the answer."""
    got, bad = {}, []

    def one(n):
        try:
            got[n] = fn(n)
        except Exception as err:
            bad.append(err)

    threads = [threading.Thread(target=one, args=(n,), daemon=True)
               for n in names]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    if bad:
        raise bad[0]
    return got


def cell(src, dst, addrs, said):
    """What the table shows for a ping from src to every address of dst."""
    if src == dst:
        return "."
    if said.get(src) is None:
        return "nossh"
    if said[src] == "noping":
        return "noping"
    if not addrs.get(dst):
        return "noip"
    ok = sum(1 for _, a, _ in addrs[dst] if ("ok", a) in said[src])
    if ok == len(addrs[dst]):
        return "ok"
    return "%d/%d" % (ok, len(addrs[dst])) if ok else "--"


def run(cl, door, mkleg_for, net):
    topo = topology(door)
    if topo is None:
        return cl.fault("no topology from %s" % net)
    up, down = guests(topo)
    if not up:
        print("reach of %s: no guest answers, nothing to ping" % net)
        if down:
            print("not answering yet: %s" % " ".join(down))
        return 0
    if len(up) > MAX_GUESTS:
        print("WARNING: %d guests, the table holds the first %d by name"
              % (len(up), MAX_GUESTS))
        up = up[:MAX_GUESTS]
    texts = in_parallel(up, lambda n: run_in(cl, mkleg_for(n), ADDRS_CMD))
    addrs = dict((n, addresses(texts.get(n))) for n in up)

    def pings(n):
        targets = sorted(set(a for m in up if m != n for _, a, _ in addrs[m]))
        if texts.get(n) is None:
            return None
        if not targets:
            return set()
        text = run_in(cl, mkleg_for(n), PINGS_CMD % " ".join(targets))
        if text is None:
            return None
        if text.strip() == "noping":
            return "noping"
        return set(tuple(l.split()[:2]) for l in text.splitlines()
                   if len(l.split()) >= 2)

    said = in_parallel(up, pings)
    width = max(len("noping") + 2, max(len(n) for n in up) + 2)
    print("reach of %s: a ping from each guest of a row to every address "
          "of each column" % net)
    print(("%-*s%s" % (width, "", "".join("%-*s" % (width, n)
                                          for n in up))).rstrip())
    for s in up:
        print(("%-*s%s" % (width, s, "".join("%-*s" % (width,
               cell(s, d, addrs, said)) for d in up))).rstrip())
    misses = []
    for s in up:
        if not isinstance(said.get(s), set):
            continue
        for d in up:
            lost = ["%s (%s)" % (a, i) for i, a, _ in addrs[d]
                    if s != d and ("ok", a) not in said[s]]
            if lost:
                misses.append("  %s -> %s %s" % (s, d, " ".join(lost)))
    if misses:
        print("\nno answer:")
        print("\n".join(misses))
        print("\nwhere one stops, and why:\ncloonix cli %s why %s" % (
            net, " ".join(misses[0].split()[::2][:1] + [
                misses[0].split()[3]])))
    print("\nthe addresses:")
    for n in up:
        print("  %-*s%s" % (width, n, "  ".join("%s %s/%s" % x
                                                for x in addrs[n])
                            or ("none" if texts.get(n) is not None
                                else "nossh")))
    if down:
        print("\nnot answering the server, left out: %s" % " ".join(down))
    print("\nok: every address answered, ipv4 and ipv6, n/m: n of m, --: "
          "none, noip: no address, nossh: the guest not reached, noping: no "
          "ping in it; the ipv6 link-local left out")
    return 0
