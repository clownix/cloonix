# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_lab.py - the lines of cloonix cli <net> made of several requests:

    cnf <guest> eth<i> ip=<address>/<mask> gw=<address>
    dump commands --ip
    open <guest> [<port here>:]<port>
    wait <guest> ... | all
    test <file>
    ssh all <command>
    save <container> <name of an image>
    sniff all [--pcap] [<filter>]
    outage <guest> <address> [cut <item> eth<i>]
    cnf <machine> map path=<file>.gpx
"""
import base64
import contextlib
import datetime
import heapq
import ipaddress
import math
import os
import queue
import re
import shlex
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET

# the client module, cloonix_reach.py, and the server spoken to
CL = REACH = None
IP = PORT = PASSWD = NET = None


def leg(guest):
    return lambda: CL.GuestLeg(IP, PORT, PASSWD, guest, 15)


def ask(guest, cmd, limit=20):
    """(exit code, stdout, stderr) of cmd in the guest, no code when it could
    not be known."""
    return REACH.answer(CL, leg(guest), cmd, limit)


def line(*words):
    """A line of this net to paste."""
    return "cloonix cli %s %s" % (NET or "<net>", CL.spoken(words))


def refuse(what, why="", *hints):
    """What was typed cannot be."""
    raise SystemExit(CL.fault(what, why, hints))


def failed(what, why="", *hints):
    """What was asked has not been done."""
    raise SystemExit(CL.fault(what, why, hints, CL.EXIT_REFUSED))


def must(guest, cmd, what):
    """What cmd says in the guest, failed() when it does not end well."""
    code, out, err = ask(guest, cmd)
    none = re.search(r'(?:Device "|find device ")(\S+)"', err)
    if code and none:
        failed("%s has no %s" % (guest, none[1]), "its interfaces are made "
               "with it, by the eth= or the wlan= of its add", line(
                   "ssh", guest, "ip -br link"))
    if code is None:
        # a net that is not started says so
        with door():
            pass
    if code != 0:
        failed(what, (err + out).strip(),
               line("why" if code is None else "ssh", guest))
    return out


def door():
    """A connection to the server, for a with."""
    return contextlib.closing(CL.door_of(IP, PORT, PASSWD, 15, NET))


def obey(msg, *hints):
    """What the server says of a request done, failed() when it is not."""
    with door() as d:
        got = CL.status_of(d, msg, CL.ACK_BY_VERB["cnf"])
    if got.get("fctident") != "status_ok":
        failed("refused by the cloonix server" if got else
               "no answer from the server", got and CL.reason(got), *hints)
    return got.get("txt") or ""


def commands():
    """The lines of dump commands, as the server writes them."""
    with door() as d:
        lines = CL.command_lines(d)
    if lines is None:
        failed("no answer from the server")
    return lines


def guests_of(lines):
    """{guest: its add line} of the cnt and of the kvm."""
    return dict((w[5], w) for w in (x.split() for x in lines)
                if w[3:5] in (["add", "cnt"], ["add", "kvm"]))


# --- cnf <guest> eth<i> ip= gw= ---

def address_of(word):
    """<address>/<mask> of a machine, a ValueError (why, the address, the
    mask that is meant) when it is not one."""
    try:
        want = ipaddress.ip_interface(word)
    except ValueError:
        raise ValueError("is not an address with its mask", "10.0.0.1", 24)
    if "/" not in word:
        raise ValueError("has no mask", word, 24 if want.version == 4 else 64)
    net = want.network
    if want.version == 4 and net.prefixlen < 31 and \
            want.ip == net.network_address:
        raise ValueError("is the network, not a machine of it", want.ip + 1,
                         net.prefixlen)
    return want


def the_address(word, itf, guest):
    """ip=<address>/<mask>: an address of a machine with its mask."""
    try:
        return address_of(word)
    except ValueError as err:
        why, addr, mask = err.args
        refuse("ip=%s %s" % (word, why), "",
               line("cnf", guest, itf, "ip=%s/%s" % (addr, mask)))


def cnf_address(words):
    guest, itf, keys = words[0], words[1], words[2:]
    if "=" in itf:
        itf, keys = "eth0", words[1:]
        sys.stderr.write("cloonix: no interface named, eth0 of %s taken\n"
                         % guest)
    want = dict(w.split("=", 1) for w in keys if "=" in w)
    if len(want) != len(keys) or set(want) - {"ip", "gw"}:
        refuse("cnf %s %s: ip= and gw= come alone" % (guest, itf), "",
               line("cnf", guest, itf, "ip=10.0.0.1/24", "gw=10.0.0.254"))
    if want.get("ip") == "dhcp":
        set_by_dhcp(guest, itf)
    elif "ip" in want:
        set_ip(guest, itf, want["ip"])
    if "gw" in want:
        set_gw(guest, itf, want["gw"])
    return 0


# an address told to the lan, where another machine may have had it, and what
# the machine knew of another lan forgotten: its own mac given again to the
# eth is when the kernel of the guest does both
TOLD = (" && { (cd /proc/sys/net; echo 1 > ipv4/conf/%s/arp_notify; echo 1 > "
        "ipv6/conf/%s/ndisc_notify; ip link set dev %s address "
        "$(cat /sys/class/net/%s/address)) > /dev/null 2>&1 || true; }")


def set_ip(guest, itf, word):
    """The address given alone of its family, read back before the ok."""
    dev, what = "dev " + itf, "%s has not taken ip=%s" % (guest, word)

    def held():
        return ["%s/%s" % x[1:] for x in REACH.addresses(
            must(guest, "ip -o addr show " + dev, what))]

    if word == "off":
        cmd = "ip addr flush %s scope global" % dev
    else:
        new = the_address(word, itf, guest)
        text = "%s/%d" % (new.ip, new.network.prefixlen)
        add = "ip addr add %s %s" % (text, dev)
        # of ipv6, held at once and not after 2 s of duplicate detection;
        # the ip of busybox has no nodad
        if new.version == 6:
            add = "{ %s nodad 2> /dev/null || %s; }" % (add, add)
        cmd = "ip link set %s up && ip -%d addr flush %s scope global && %s" \
            % (dev, new.version, dev, add)
        # there already: its routes and its connections are left alone
        if [a for a in held() if (":" in a) == (new.version == 6)] == [text]:
            cmd = "ip link set %s up" % dev
        if itf.startswith("eth"):
            cmd += TOLD % ((itf,) * 4)
    must(guest, cmd, what)
    now = held()
    end = time.time() + (0 if word == "off" or new.version == 4 else 4)
    while time.time() < end and text not in now:
        time.sleep(0.3)
        now = held()
    if now if word == "off" else text not in now:
        failed(what, "it has %s" % (" ".join(now) or "none"))


# the agent asks, whatever the image holds
DHCP = "/cloonixmnt/cnf_fs/cloonix-agent dhcp "


def set_by_dhcp(guest, itf):
    """What a dhcp server of its lan gives, set as if typed."""
    said = must(guest, DHCP + itf,
                "%s has no address by dhcp" % guest).split()
    more = dict(w.split("=") for w in said[2:])
    try:
        got = ipaddress.ip_interface("/".join(said[:2]))
    except ValueError as err:
        failed("%s has no address by dhcp" % guest, err)
    keys = ["ip=%s" % got] + ["gw=" + more["gw"]] * ("gw" in more)
    print(line("cnf", guest, itf, *keys), flush=True)
    set_ip(guest, itf, keys[0][3:])
    if "gw" in more:
        set_gw(guest, itf, more["gw"])
    if "dns" in more:
        # a link to a file is of a program of the guest that keeps it: told
        # when it is that of systemd; a link to nothing gives way to a file
        dns = more["dns"].replace(",", " ")
        must(guest, "f=/etc/resolv.conf; if [ -L $f ] && [ -e $f ]; then "
             "case $(readlink -f $f) in /run/systemd/resolve/*) "
             "resolvectl dns %s %s;; esac; else umask 022; rm -f $f; "
             "printf 'nameserver %%s\\n' %s > $f; fi" % (itf, dns, dns),
             "%s has not taken its name servers" % guest)


def set_gw(guest, itf, word):
    """The default route of the family of the address, by that interface."""
    if word == "off":
        cmd = ("ip route del default dev %s; ip -6 route del default dev %s; "
               "[ -z \"$(ip route show default dev %s)\" ]"
               % (itf, itf, itf))
    else:
        try:
            via = ipaddress.ip_address(word)
        except ValueError:
            refuse("gw=%s is not an address" % word, "",
                   line("cnf", guest, itf, "gw=10.0.0.254"))
        cmd = "ip -%d route replace default via %s dev %s" % (
            via.version, via, itf)
        code, _, err = ask(guest, cmd)
        if code == 0:
            return
        if "gateway" in err or "unreachable" in err:
            has = ["%s/%s" % x[1:] for x in REACH.addresses(must(
                guest, "ip -o addr show dev " + itf, "gw=" + word))]
            failed("gw=%s is on no network of %s %s" % (word, guest, itf),
                   "it has %s" % (" ".join(has) or "no address: ip= first"))
    must(guest, cmd, "%s has not taken gw=%s" % (guest, word))


# --- dump commands --ip ---

def routes(out):
    """[(address, interface)] of the default routes in ip route show default,
    those a router has advertised left out."""
    return re.findall(r"^default via (\S+) dev ((?:eth|wlan)\d+)"
                      r"(?!.* proto ra)", out, re.M)


def dump_addresses():
    """dump commands, then the addresses and the default routes the guests
    have now, on their eth<i> and wlan<i>, as lines that set them again."""
    lines = commands()
    print("\n".join(lines))
    guests = guests_of(lines)
    said = REACH.in_parallel(guests, lambda g: ask(
        g, "ip -o addr show; ip route show default; "
           "ip -6 route show default"))
    if guests:
        print(line("wait", "all"))
    rc = 0
    for g in guests:
        _, out, err = said[g]
        # lo at least is in the answer of a guest that has the command ip
        if not out:
            sys.stderr.write("cloonix: the addresses of %s are not in the "
                             "list: %s\n" % (g, err.strip() or "no answer"))
            rc = 1
        seen = set()
        for itf, addr, mask in REACH.addresses(out):
            text = "%s/%s" % (addr, mask)
            if not re.match(r"(eth|wlan)\d+$", itf):
                sys.stderr.write("cloonix: %s of %s, made in it, is not in the "
                                 "list: %s\n" % (itf, g, text))
            elif (itf, ":" in addr) in seen:
                print(line("ssh", g, "ip addr add %s dev %s < /dev/null"
                           % (text, itf)))
            else:
                print(line("cnf", g, itf, "ip=" + text))
            seen.add((itf, ":" in addr))
        for via, itf in routes(out):
            print(line("cnf", g, itf, "gw=" + via))
    return rc


# --- open <guest> <port> ---

# a guest carries 30 legs at once, some left to ssh
OPEN_MAX = 20
# a client that has closed leaves its connection after that silence
OPEN_IDLE = 5
SCHEME = {80: "http://", 8000: "http://", 8080: "http://", 443: "https://",
          8443: "https://"}
# bash gives /dev/null to what it starts behind, unless told
RELAY = ("bash -c 'exec 3<>/dev/tcp/127.0.0.1/%d || exit 9; "
         "cat <&0 >&3 & cat <&3; kill $! 2>/dev/null; exit 0'")


def port_of(word, guest):
    if not word.isdecimal() or not 0 < int(word) < 65536:
        refuse("open takes a guest and its port%s" % (
            word and ", %s is not a port" % word), "",
               line("open", guest, "80"), line("open", guest, "8080:80"))
    return int(word)


def listen_here(port, asked, guest, there):
    """The port asked on 127.0.0.1, or the first free one from port."""
    for one in range(port, port + 1 if asked else min(port + 50, 65536)):
        try:
            return socket.create_server(("127.0.0.1", one), backlog=OPEN_MAX)
        except OSError as err:
            why = os.strerror(err.errno)
    failed("port %d of this machine cannot be taken" % port, why,
           line("open", guest, there))


def cut(sock):
    """Both ways closed, a thread that reads there freed."""
    try:
        sock.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass


def carry(conn, guest, port, room, say):
    """One connection of this machine, one cat each way in the guest."""
    last = [time.time()]
    to_guest = None

    def up():
        try:
            for data in iter(lambda: conn.recv(32768), b""):
                cxp.send(CL.OP_STDIN, data)
            cxp.send(CL.OP_EOF)
            while time.time() < last[0] + OPEN_IDLE:
                time.sleep(0.5)
        except OSError:
            pass
        cut(to_guest.sock)

    def down(data):
        last[0] = time.time()
        conn.sendall(data)

    try:
        to_guest = leg(guest)()
        to_guest.no_timeout()
        cxp = CL.Cxp(to_guest)
        cxp.send(CL.OP_EXEC, {"cmd": RELAY % port})
        threading.Thread(target=up, daemon=True).start()
        if cxp.pump(down, lambda b: None) == 9:
            say("cloonix: nothing listens on port %d of %s\n" % (port, guest))
    except (OSError, ValueError) as err:
        # closed by up(), or by the client
        if to_guest is None:
            say("cloonix: %s\n" % err)
    finally:
        if to_guest:
            cut(to_guest.sock)
            to_guest.close()
        cut(conn)
        conn.close()
        room.release()


def do_open(words):
    guest = "".join(words[:1])
    here, colon, there = " ".join(words[1:]).rpartition(":")
    port = port_of(there, guest or "cnt1")
    first = port_of(here, guest) if colon else port if port > 1023 else 8000 + port
    must(guest, "command -v bash || { echo no bash in it, which carries the "
                "connections; exit 1; }", "%s is not opened" % guest)
    srv = listen_here(first, colon, guest, there)
    print("%s127.0.0.1:%d is port %d of %s, ctrl-c ends it"
          % (SCHEME.get(port, ""), srv.getsockname()[1], port, guest),
          flush=True)
    room, told = threading.BoundedSemaphore(OPEN_MAX), set()

    def say(text):
        """Once each, a browser asks again and again."""
        if text not in told:
            told.add(text)
            sys.stderr.write(text)

    try:
        while True:
            conn, _ = srv.accept()
            if not room.acquire(blocking=False):
                say("WARNING %d connections at once to %s, the most, the "
                    "next ones wait\n" % (OPEN_MAX, guest))
                room.acquire()
            threading.Thread(target=carry, daemon=True,
                             args=(conn, guest, port, room, say)).start()
    except KeyboardInterrupt:
        return 0
    finally:
        srv.close()


# --- wait <guest> ... | all ---

WAIT_S = 240


def do_wait(words, limit):
    """Until ssh works in each guest named."""
    if not words or "all" in words and len(words) > 1:
        refuse("wait takes the names of guests, or all alone",
               "a limit in seconds is --wait, before cli", line("wait", "all"),
               line("wait", "all").replace("cloonix", "cloonix --wait 60", 1))
    there = guests_of(commands())
    mute = [g for g in there if "--no_qemu_ga" in there[g]]
    if words == ["all"]:
        words = [g for g in there if g not in mute]
        if mute:
            sys.stderr.write("cloonix: made with --no_qemu_ga, not waited "
                             "for: %s\n" % " ".join(mute))
    for g in words:
        if g not in there:
            failed("no machine is called %s" % g, "those of the net: %s"
                   % (" ".join(sorted(there)) or "none"))
        if g in mute:
            failed("%s was made with --no_qemu_ga, nothing in it answers" % g)
    left, end = words, time.monotonic() + limit
    while True:
        with door() as d:
            up, down = REACH.guests(REACH.topology(d) or {})
        gone = set(left) - set(up + down)
        gone = gone and gone - set(guests_of(commands()))
        if gone:
            failed("no more in the net: %s" % " ".join(sorted(gone)))
        said = REACH.in_parallel(set(left).intersection(up),
                                 lambda g: ask(g, "true"))
        left = [g for g in left if said.get(g, (None,))[0] != 0]
        if not left:
            return 0
        if time.monotonic() > end:
            failed("no answer after %g s: %s" % (limit, " ".join(left)), "",
                   *[line("why", g) for g in left[:4]])
        time.sleep(0.3)


# --- ssh all <command> ---

def ssh_all(words):
    """The command in every guest at once, its name before each line."""
    words = words[1:]
    if not words:
        refuse("ssh all wants a command", "", line("ssh", "all", "ip -br addr"))
    guests = sorted(guests_of(commands()))
    cmd = words[0] if len(words) == 1 else shlex.join(words)
    said = REACH.in_parallel(guests, lambda g: ask(g, cmd))
    wide, rc = max(map(len, guests + [""])), 0
    for g in guests:
        code, out, err = said[g]
        for one in (out + err).splitlines() + (
                ["exit %d" % code] if code else []):
            print("%-*s  %s" % (wide, g, one))
        rc = rc or code != 0
    return int(rc)


# --- save <container> <name> ---

# all but what is mounted in it: /proc, /dev, /tmp, a vmount, a file hidden
# ...; the exit 1 of tar is a file that has changed while it was read
PACK = """command -v tar > /dev/null && command -v gzip > /dev/null || exit 99
set -- ; while read -r a m b; do [ "$m" = / ] && continue
[ -d "$m" ] && m="$m/*"; set -- "$@" "--exclude=.$m"; done < /proc/mounts
cd / && exec tar czf - "$@" "--exclude=./tmp/*" \
--exclude=./etc/cloonix_lab ."""


def do_save(words):
    """The files of a container that runs, as an image of bulk."""
    import gzip
    import zlib
    guest, name = words
    get = CL.needed("cloonix_get", "save")
    if not get.good_name(name):
        refuse("%s is not the name of an image" % name, "letters, digits, _ - "
               ". and no .tar.gz: it goes in bulk", line("save", guest,
                                                         "my_image"))
    if not CL.of_this_machine(IP):
        refuse("the image goes in the bulk of the machine of this net: save it "
               "there")
    whole = os.path.join(get.BULK, name + ".tar.gz")
    for path in (whole, whole[:-7]):
        if os.path.exists(path):
            refuse("%s is there already" % path, "another name, or before:",
                   "rm -r " + path)
    if not os.access(get.BULK, os.W_OK):
        refuse("%s cannot be written" % get.BULK, "", "cloonix check")
    part, err = os.path.join(get.BULK, ".save_%s.tar.gz" % name), bytearray()
    shown = get.Progress(name, 0, 0)
    try:
        with get.alone(part, name), contextlib.closing(leg(guest)()) as to, \
                open(part, "wb") as f:
            to.no_timeout()
            cxp = CL.Cxp(to)
            cxp.send(CL.OP_EXEC, {"cmd": "exec < /dev/null\n" + PACK})
            code = cxp.pump(lambda d: (f.write(d), shown.at(f.tell())),
                            err.extend)
            if code not in (0, 1) or not cxp.exit_info:
                raise OSError("no tar or no gzip in it" if code == 99 else
                              err.decode("utf-8", "replace")[-300:].strip() or
                              "its tar has not ended")
            f.flush()
            shown.at(f.tell(), True)
            # whole: read to its end
            with gzip.open(part) as packed:
                while packed.read(1 << 20):
                    pass
            os.rename(part, whole)
    except (OSError, EOFError, zlib.error, get.Refused) as why:
        failed("%s is not saved" % guest, why)
    finally:
        if os.path.exists(part):
            os.unlink(part)
    print("%s, %s: %s" % (whole, get.size_text(os.path.getsize(whole)),
                          line("add", "cnt", "<name>", "eth=1", name)))
    return 0


# --- test <file> ---

LINE_S = 60
KEYS = ("within", "says", "never", "fails")
# a word of a line, its quotes in it
WORD = re.compile(r"""(?:'[^']*'|"(?:\\.|[^"\\])*"|\\.|[^\s'"\\])+""")


class BadCheck(Exception):
    """A line that is no check: what is wrong, the detail."""


def check_of(raw):
    """(line, guest, command, {key: value}) of a line, None of an empty one:
    <guest> <command> [within <s>] [says <regex>] [never <regex>] [fails]"""
    words = list(WORD.finditer(raw))
    end = next((m.start() for m in words if m.group()[0] == "#"), len(raw))
    words = [m for m in words if m.start() < end]
    if WORD.sub("", raw[:end]).strip():
        raise BadCheck("a quote is not closed", raw)
    if not words:
        return None
    at = next((i for i, m in enumerate(words)
               if i > 1 and m.group() in KEYS), len(words))
    if len(words) < 2 or words[1].group() in KEYS:
        raise BadCheck("a guest, then a command", raw,
                       "pc ping -c 1 -W 1 10.0.0.2 within 30")
    want, rest = {}, [shlex.split(m.group())[0] for m in words[at:]]
    while rest:
        key = rest.pop(0)
        if key not in KEYS:
            raise BadCheck("%s is not one of %s" % (key, " ".join(KEYS)), raw)
        if key != "fails" and not rest:
            raise BadCheck("%s wants a value" % key, raw)
        try:
            want[key] = True if key == "fails" else float(rest.pop(
                0).rstrip("s")) if key == "within" else re.compile(rest.pop(0))
        except (ValueError, re.error) as err:
            raise BadCheck(key, err)
    return (raw[:end].strip(), words[0].group(),
            raw[words[1].start():words[at - 1].end()], want)


def checks_of(path):
    """The checks of a file, a line each."""
    try:
        with open(path, encoding="utf-8-sig") as f:
            lines = f.read().splitlines()
    except (OSError, ValueError) as err:
        refuse("%s cannot be read" % path, err)
    found = []
    for nb, raw in enumerate(lines, 1):
        try:
            found.append(check_of(raw))
        except BadCheck as err:
            refuse("line %d of %s: %s" % (nb, path, err.args[0]),
                   *err.args[1:])
    found = [f for f in found if f]
    if not found:
        refuse("%s holds no check" % path)
    return found


def here(cmd):
    """A line of cloonix of the file, by this client: (exit, said)."""
    try:
        r = subprocess.run(CL.own_client() + shlex.split(cmd),
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=WAIT_S)
    except subprocess.TimeoutExpired:
        return None, "not ended after %d s" % WAIT_S
    return r.returncode, r.stdout.decode("utf-8", "replace")


def wrong(code, said, want):
    """Why a line does not hold, "" when it does."""
    if code is None:
        return said or "no answer"
    if code == 127:
        return "exit 127, a command not found"
    if bool(want.get("fails")) != (code != 0):
        return "exit %d" % code
    if "says" in want and not want["says"].search(said):
        return "it does not say %s" % want["says"].pattern
    if "never" in want and want["never"].search(said):
        return "it says %s" % want["never"].pattern
    return ""


def asks_why(guest, cmd):
    """The why of a ping or of a page that did not come, or whom its name
    is, "" for another."""
    name = re.search(r"\bping .*?\s([a-z][\w-]*(?:\.[\w-]+)*)\s*$", cmd)
    if name:
        return line("ssh", guest, "getent hosts " + name[1])
    m = re.search(r"\bping .*?([\da-fA-F]*[.:][\da-fA-F.:]+)\s*$|"
                  r"http(s?)://([\d.]+)(?::(\d+))?", cmd)
    return line("why", guest, m[1] or m[3], *[] if m[1] else [
        m[4] or ("443" if m[2] else "80")]) if m else ""


def do_test(words):
    if len(words) != 1:
        refuse("test takes a lab.yml, or a file with a check a line:",
               "pc ping -c 1 -W 1 10.0.0.2 within 30", line("test", "lab.txt"))
    return play(checks_of(words[0]))


def play(todo):
    """Each check played, its result in the form of TAP."""
    bad = 0
    print("1..%d" % len(todo), flush=True)
    for nb, (raw, guest, cmd, want) in enumerate(todo, 1):
        end = time.time() + want.get("within", 0)
        while True:
            if guest == "cloonix":
                code, said = here(cmd)
            else:
                code, out, err = ask(guest, cmd, max(LINE_S,
                                                     want.get("within", 0)))
                said = out + err
            why = wrong(code, said, want)
            if not why or time.time() >= end:
                break
            time.sleep(1)
        print("%s %d - %s" % ("not ok" if why else "ok", nb, raw))
        if why:
            bad += 1
            print("# " + why.strip().replace("\n", "\n# "))
            for one in said.strip().splitlines()[-4:] if code is not None \
                    else ():
                print("#   " + one)
            if guest != "cloonix" and not want.get("fails") and \
               asks_why(guest, cmd):
                print("# where it stops: " + asks_why(guest, cmd))
        sys.stdout.flush()
    print("# %d of %d hold" % (len(todo) - bad, len(todo)))
    return 1 if bad else 0


# --- sniff all ---

ALL_MAX = 64
# frames wait that long, the later ones of another cable put before them
HOLD_S = 0.1
QUEUE_MAX = 2000
IP_NAMES = {2: "igmp", 4: "ipip", 47: "gre", 50: "esp", 89: "ospf",
            112: "vrrp", 132: "sctp"}
ICMP = {0: "echo reply", 3: "unreachable", 5: "redirect", 8: "echo request",
        11: "time exceeded", 128: "echo request", 129: "echo reply",
        133: "router solicitation", 134: "router advertisement",
        135: "neighbour solicitation", 136: "neighbour advertisement"}


def of_ip(proto, data):
    """(source port, destination port, what) above ip."""
    if proto in (6, 17):
        ports = tuple(".%d" % p for p in struct.unpack_from("!HH", data))
        if proto == 17:
            return ports + ("udp",)
        flags = "".join(c for i, c in enumerate("FSRPAU")
                        if data[13] >> i & 1)
        return ports + ("tcp " + flags,)
    if proto in (1, 58):
        what = "icmp " + ICMP.get(data[0], "type %d" % data[0])
        if data[0] in (0, 8, 128, 129):
            what += " seq %d" % struct.unpack_from("!H", data, 6)
        return "", "", what
    return "", "", IP_NAMES.get(proto, "ip proto %d" % proto)


def frame_line(data):
    """An ethernet frame in a few words."""
    kind, at, tag = struct.unpack_from("!H", data, 12)[0], 14, ""
    while kind in (0x8100, 0x88a8):
        tag += "vlan %d " % (struct.unpack_from("!H", data, at)[0] & 0xfff)
        kind, at = struct.unpack_from("!H", data, at + 2)[0], at + 4
    if kind == 0x0806:
        mac = ":".join("%02x" % b for b in data[at + 8:at + 14])
        a, b = (socket.inet_ntoa(data[at + i:at + i + 4]) for i in (14, 24))
        return tag + ("arp who has %s, says %s" % (b, a)
                      if data[at + 7] == 1 else "arp %s is at %s" % (a, mac))
    if kind == 0x0800:
        a, b = (socket.inet_ntoa(data[at + i:at + i + 4]) for i in (12, 16))
        proto, up = data[at + 9], at + (data[at] & 15) * 4
        if struct.unpack_from("!H", data, at + 6)[0] & 0x1fff:
            return "%s%s > %s fragment" % (tag, a, b)
    elif kind == 0x86dd:
        a, b = (socket.inet_ntop(socket.AF_INET6, data[at + i:at + i + 16])
                for i in (8, 24))
        proto, up = data[at + 6], at + 40
    elif kind < 0x600:
        return tag + ("spanning tree" if data[at:at + 2] == b"\x42\x42"
                      else "llc")
    else:
        return "%sethertype 0x%04x" % (tag, kind)
    pa, pb, what = of_ip(proto, data[up:])
    return "%s%s%s > %s%s %s" % (tag, a, pa, b, pb, what)


def block(kind, body):
    n = struct.pack("<I", len(body) + 12)
    return struct.pack("<I", kind) + n + body + n


def pad(data):
    return data + b"\0" * (-len(data) % 4)


class Lines:
    """One line a frame: the time from the first, the interface, the frame."""

    def __init__(self, names):
        self.wide, self.t0 = max(map(len, names)), None

    def interface(self, name, link):
        pass

    def frame(self, name, link, sec, usec, wire, data):
        t = sec + usec / 1e6
        self.t0 = t if self.t0 is None else self.t0
        try:
            text = frame_line(data) if link == 1 else ""
        except (struct.error, IndexError, ValueError, OSError):
            text = ""
        print("%10.6f  %-*s  %s  %d bytes" % (
            t - self.t0, self.wide, name,
            text or "802.11" if link == 127 else text or "frame", wire))


class Pcapng:
    """A capture file, the interfaces named in it."""

    def __init__(self, names):
        self.out, self.nb = sys.stdout.buffer, {}
        self.out.write(block(0x0a0d0d0a, struct.pack("<IHHq", 0x1a2b3c4d, 1,
                                                     0, -1)))

    def interface(self, name, link):
        self.nb[name] = len(self.nb)
        word = name.encode()
        self.out.write(block(1, struct.pack("<HHIHH", link, 0, 0, 2, len(word))
                             + pad(word) + bytes(4)))

    def frame(self, name, link, sec, usec, wire, data):
        t = sec * 1000000 + usec
        self.out.write(block(6, struct.pack(
            "<5I", self.nb[name], t >> 32, t & 0xffffffff, len(data), wire) +
            pad(data)))


def captured(lines):
    """[(what is shown, name, number)] of what is captured, then of the
    cables of the guests that are not."""
    on = [(w[4], "".join(w[5:-1])) for w in lines
          if w[3] == "cnf" and w[-1] == "sniff=on"]
    off = [(w[4], w[5]) for w in lines if w[3] == "plug" and len(w) == 7 and
           w[5].startswith("eth") and (w[4], w[5]) not in on]
    return [[((n + " " + i).strip(), n, CL.sniff_num(lines, n, i))
             for n, i in some] for some in (on, off)]


def sniff_all(words):
    rest = [w for w in words[1:] if w != "--pcap"]
    if any(w.startswith("--") for w in rest):
        refuse("sniff all gives a line a frame, or --pcap", "",
               line("sniff", "all", "icmp"), line("sniff", "all", "--pcap"))
    as_pcap = "--pcap" in words
    if as_pcap and sys.stdout.isatty():
        return CL.pcap_nowhere(words, NET)
    on, off = captured([x.split() for x in commands()])
    if not on + off:
        failed("no cable of this net is captured, none of a guest is on a "
               "lan", "", line("plug", "cnt1", "eth0", "lan1"))
    some = (on + off)[:ALL_MAX]
    left, off = (on + off)[ALL_MAX:], some[len(on):]
    with door() as d:
        for name, *item in off:
            why = CL.sniff_arm(d, *item)
            if why:
                failed("cnf %s sniff=on refused" % name, why)
        if off:
            sys.stderr.write("cloonix: not sniffed, sniff=on done now: %s\n"
                             % ", ".join(x[0] for x in off))
        if left:
            sys.stderr.write("WARNING %d interfaces, the first %d taken, "
                             "without: %s\n" % (
                                 len(some + left), ALL_MAX,
                                 ", ".join(x[0] for x in left)))
        try:
            return relay(d, some, " ".join(rest), as_pcap)
        except KeyboardInterrupt:
            return 0


def relay(d, some, filt, as_pcap):
    """The frames of every capture, in the order of their time."""
    names = [x[0] for x in some]
    out = (Pcapng if as_pcap else Lines)(names)

    def ask_for(i):
        d.send_json({"fctident": "pcap_open", "tid": i + 1,
                     "name": some[i][1], "num": some[i][2], "filter": filt,
                     "batch": 1})

    def show(until):
        """The frames that came before until, in the order of their time."""
        while held and held[0][3] < until:
            sec, usec, _, _, i, wire, data = heapq.heappop(held)
            out.frame(names[i], links.get(i, 1), sec, usec, wire, data)

    # the others once the first is taken, a bad filter refused once
    ask_for(0)
    d.no_timeout()
    came = queue.Queue(QUEUE_MAX)

    def read():
        try:
            for got in iter(d.recv_json, None):
                came.put((time.monotonic(), got))
        except (OSError, ValueError):
            pass
        came.put((0, None))

    threading.Thread(target=read, daemon=True).start()
    by = dict((x[1:], i) for i, x in enumerate(some))
    ends, links, last = dict(enumerate(names)), {}, {}
    closed, held, order, lost, told = set(ends), [], 0, 0, 0
    try:
        while ends:
            try:
                at, got = came.get(timeout=HOLD_S / 2)
            except queue.Empty:
                at, got = 0, {}
            if got is None:
                failed("the server closed the connection")
            ident = got.get("fctident")
            i = got.get("tid", 0) - 1
            if ident == "status_ko" and i in ends:
                why = CL.reason(got)
                if why.startswith("bad filter"):
                    failed("refused by the cloonix server", why + "\n" +
                           CL.FILTERS)
                sys.stderr.write("cloonix: the capture of %s ends: %s\n"
                                 % (ends.pop(i), why))
            if ident in ("status_ok", "status_ko") and i in closed:
                closed.discard(i)
                for more in range(1, len(some)) if i == 0 else ():
                    ask_for(more)
                if not closed:
                    sys.stderr.write("# waiting on %d interfaces, ctrl-c to "
                                     "stop: %s\n" % (len(some),
                                                     ", ".join(names)))
            elif ident == "pcap_traffic":
                i = by.get((got.get("name"), got.get("num")), 0)
                if got.get("type") == 0:
                    links[i] = CL.pcap_link_type(base64.b64decode(
                        got.get("data", "")))
                    out.interface(names[i], links[i])
                else:
                    for nb, sec, usec, _, wire, data in \
                            CL.sniffed_packets(got):
                        lost += max(nb - last.get(i, nb - 1) - 1, 0)
                        last[i] = nb
                        order += 1
                        heapq.heappush(held, (sec, usec, order, at, i, wire,
                                              data))
            now = time.monotonic()
            show(now - HOLD_S)
            sys.stdout.flush()
            if lost and now > told + 5:
                sys.stderr.write("WARNING %d frames dropped by the server, "
                                 "this client is behind\n" % lost)
                lost, told = 0, now
        return 1
    finally:
        show(math.inf)
        sys.stdout.flush()


# --- outage <guest> <address> [cut <item> eth<i>] ---

STEP_S = 0.02
# shorter, a gap between two answers is no hole
HOLE_S = 3 * STEP_S
BACK_S = 120
ANSWER = re.compile(rb"seq=\d+ .*time")


class Pings:
    """A ping each STEP_S from a guest, the time of each answer."""

    def __init__(self, guest, address):
        self.came, self.said, self.rest = queue.Queue(), bytearray(), b""
        self.last, self.guest = None, guest
        self.leg = leg(guest)()
        self.leg.no_timeout()
        self.cxp = CL.Cxp(self.leg)
        self.cxp.send(CL.OP_EXEC, {"cmd": "exec < /dev/null; exec ping -n -i "
                                   "%g %s" % (STEP_S, shlex.quote(address))})
        threading.Thread(target=self.read, daemon=True).start()

    def out(self, data):
        now = time.monotonic()
        lines = (self.rest + data).split(b"\n")
        self.rest = lines.pop()
        for one in lines:
            if ANSWER.search(one):
                self.came.put(now)
            elif len(self.said) < 500:
                self.said += one + b"\n"

    def read(self):
        try:
            self.cxp.pump(self.out, lambda b: self.out(b + b"\n"))
        except (OSError, ValueError):
            pass
        self.came.put(None)

    def why(self):
        """The last line it said that is no answer."""
        return self.said.decode("utf-8", "replace").strip().split("\n")[-1]

    def follow(self, calm, limit):
        """The holes until answers came for calm seconds with none; None when
        none comes for limit seconds."""
        holes, told, since = [], False, time.monotonic()
        self.last = self.last or since
        while time.monotonic() < since + calm or self.came.qsize():
            try:
                now = self.came.get(timeout=0.5)
            except queue.Empty:
                quiet = time.monotonic() - self.last
                if quiet > limit:
                    return None
                if quiet > 10 and not told:
                    told = True
                    sys.stderr.write("cloonix: still no answer, %d s at most, "
                                     "ctrl-c ends it\n" % limit)
                since = time.monotonic()
                continue
            if now is None:
                failed("the ping of %s has ended" % self.guest, self.why())
            if now - self.last > HOLE_S:
                holes.append(now - self.last)
                since = now
            self.last = now
        return holes


def the_target(word):
    """An address, or the first one of the guest of that name."""
    if word not in guests_of(commands()):
        return word
    has = REACH.addresses(must(word, "ip -o addr show",
                               "the address of %s is not known" % word))
    if not has:
        failed("%s has no address" % word, "",
               line("cnf", word, "eth0", "ip=10.0.0.1/24"))
    sys.stderr.write("cloonix: %s is %s\n" % (word, has[0][1]))
    return has[0][1]


def holes_said(holes, limit):
    if holes is None:
        return "no answer for %d s, still none" % limit
    if not holes:
        return "no ping lost"
    return "no answer for " + ", then ".join("%.2f s" % h for h in holes)


def do_outage(words, limit):
    rest = [w for i, w in enumerate(words) if i != 2 or w != "cut"]
    if len(rest) not in (2, 4) or len(rest) == 4 and \
            not re.match(r"eth\d+$", rest[3]):
        refuse("outage takes a guest, an address, and the cable to cut", "",
               line("outage", "pc", "10.0.4.2"),
               line("outage", "pc", "10.0.4.2", "cut", "r1", "eth1"))
    guest, to = rest[0], the_target(rest[1])
    try:
        pings = Pings(guest, to)
    except OSError as err:
        failed("%s cannot ping" % guest, err)
    with contextlib.closing(pings.leg):
        if pings.follow(1, 5) is None or pings.follow(1, 5) is None:
            failed("%s does not reach %s now" % (guest, to), pings.why(),
                   line("why", guest, to))
        print("%s reaches %s" % (guest, to), flush=True)
        return cut_cable(pings, limit, *rest[2:]) if rest[2:] else \
            watch(pings, limit)


def signals(act):
    for nb in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(nb, act)


def cut_cable(pings, limit, name, itf):
    """The holes once it is cut, then once it is mended. The signals wait
    while the server is asked: none leaves it cut."""
    def link(up, *hints):
        return obey({"fctident": "link_cnf", "tid": 0, "name": name,
                     "num": CL.iface_num(itf), "up": up}, *hints)

    def ended(nb, _):
        sys.exit(128 + nb)

    mend = line("cnf", name, itf, "link=up")
    signals(signal.SIG_IGN)
    if link(0).startswith("ok, "):
        failed("the cable of %s %s is cut already" % (name, itf), "", mend)
    try:
        signals(ended)
        print("the cable of %s %s cut" % (name, itf), flush=True)
        holes = pings.follow(3, limit)
        print("  " + holes_said(holes, limit), flush=True)
    finally:
        signals(signal.SIG_IGN)
        mended = time.monotonic()
        link(1, mend)
        print("the cable mended", flush=True)
    signals(ended)
    if holes is None:
        pings.last = mended
    after = pings.follow(5, limit)
    print("  " + ("answers again, %.2f s after" % sum(after[:1])
                  if holes is None and after is not None else
                  holes_said(after, limit)))
    return 1 if holes is None or after is None else 0


def watch(pings, limit):
    """Each hole as it ends, until ctrl-c."""
    holes = []
    try:
        while holes is not None:
            holes = pings.follow(0.5, limit)
            if holes != []:
                print("%s  %s" % (time.strftime("%H:%M:%S"),
                                  holes_said(holes, limit)), flush=True)
    except KeyboardInterrupt:
        return 0
    return 1


# --- cnf <machine> map path=<file>.gpx ---

# so many points of 30 characters go in MAX_SAT_FILE_LEN; MAP_MAX_M of
# map_move.h
POINTS_MAX = 1300
MAP_M = 100000


def track_of(path):
    """[(seconds, latitude, longitude)] of the track points of a gpx."""
    try:
        with open(path, "rb") as f:
            raw = f.read()
        # an entity grows without a bound
        if b"<!DOCTYPE" in raw or b"<!ENTITY" in raw:
            refuse("%s holds a DOCTYPE, not read" % path)
        found, t0 = [], None
        for p in ET.fromstring(raw).iter():
            if p.tag.rsplit("}", 1)[-1] != "trkpt":
                continue
            when = "".join(c.text or "" for c in p if c.tag.endswith("time"))
            if not when:
                refuse("%s: a point of the track has no time" % path)
            t = datetime.datetime.fromisoformat(
                re.sub(r"\.\d+", "", when.strip()).replace("Z", "+00:00"))
            t0 = t0 or t
            s = (t - t0).total_seconds()
            if not found or s > found[-1][0]:
                found.append((s, float(p.get("lat")), float(p.get("lon"))))
    except OSError as err:
        refuse("%s cannot be read" % path, err.strerror)
    except (ET.ParseError, TypeError, ValueError) as err:
        refuse("%s is not a gpx" % path, err)
    if not found:
        refuse("%s has no track, its points are trkpt with a time" % path)
    return found


def metres(track, lat0, lon0):
    """The track from that place, None when it leaves the map."""
    wide = 111320 * math.cos(math.radians(lat0))
    points = [(s, (lon - lon0) * wide, (lat - lat0) * 111320)
              for s, lat, lon in track]
    return None if any(max(abs(x), abs(y)) > MAP_M
                       for _, x, y in points) else points


def map_track(words):
    """The track in metres from x=0 y=0 of the map, moved to its start when
    the map is empty and elsewhere."""
    word = next(w for w in words if w.startswith("path="))
    name, path = words[0], os.path.abspath(os.path.expanduser(word[5:]))
    if " " in path:
        refuse("%s: a space in the name of the file" % path)
    track = track_of(path)
    ask_map = {"fctident": "map_cnf", "tid": 0, "name": ""}
    now = obey(dict(ask_map, cmd="show"))
    lat, lon = map(float, re.search(r"lat=(\S+) lon=(\S+)", now).groups())
    points = metres(track, lat, lon)
    if not points:
        lat, lon = track[0][1:]
        there = "lat=%.5f lon=%.5f" % (lat, lon)
        others = [l.split()[0] for l in now.splitlines()
                  if re.match(r"\s*(?!%s )\S+\s+x=" % re.escape(name), l)]
        points = metres(track, lat, lon)
        if not points:
            refuse("%s goes more than %d km away from its start"
                   % (path, MAP_M // 1000))
        if others:
            refuse("%s is more than %d km from x=0 y=0 of the map, where %s "
                   "are" % (path, MAP_M // 1000, " ".join(others[:5])), "",
                   line("cnf", "map", *there.split()))
        obey(dict(ask_map, cmd=there))
        sys.stderr.write("cloonix: the map begins where the track does: cnf "
                         "map %s\n" % there)
    step = -(-len(points) // POINTS_MAX)
    text = "\n".join("%.1f %.1f %.1f" % p for p in points[::step] +
                     points[-1:] * ((len(points) - 1) % step > 0))
    obey(dict(ask_map, name=name, cmd="%s\n%s\n" % (
        " ".join(w if w != word else "path=" + path for w in words[2:]),
        text)))
    return 0


def speak_to(client, server):
    """The client module and the server the lines here are for; gives
    cloonix_reach.py."""
    global CL, REACH, IP, PORT, PASSWD, NET
    CL, REACH = client, client.needed("cloonix_reach", "this line")
    IP, PORT, PASSWD, NET = server
    return REACH


def run(client, server, wait, verb, words):
    speak_to(client, server)
    if verb == "cnf":
        return map_track(words) if words[1] == "map" else cnf_address(words)
    if verb == "dump":
        return dump_addresses()
    if verb == "wait":
        return do_wait(words, wait or WAIT_S)
    if verb == "outage":
        return do_outage(words, wait or BACK_S)
    return {"open": do_open, "save": do_save, "test": do_test, "sniff": sniff_all,
            "ssh": ssh_all}[verb](words)
