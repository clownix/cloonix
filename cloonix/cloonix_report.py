# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_report.py - cloonix report [<net>]: what one who looks for a fault
asks first, in one text file: the version, the machine, cloonix check, the
lines that rebuild the net, the last messages of its log. The passwords, the
values of startup_env=, the name of the machine and the directory of its user
are taken out."""
import collections
import os
import re
import socket
import subprocess
import time

LOGS = ("/var/log/syslog", "/var/log/messages")
KEPT = 400                                  # messages, the last ones
READ = 64 << 20                             # of the end of a log
ISSUES = "https://github.com/clownix/cloonix/issues"


def word_out(path, head):
    """The value of the first line of a file that starts so."""
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return next((ln[len(head):].strip(' \t:="\n') for ln in f
                         if ln.startswith(head)), "?")
    except OSError:
        return "?"


def machine():
    un = os.uname()
    return "\n".join((
        word_out("/etc/os-release", "PRETTY_NAME"),
        "%s %s %s" % (un.sysname, un.release, un.machine),
        "%s cpus, %s" % (os.cpu_count(),
                         word_out("/proc/cpuinfo", "model name")),
        "memory %s, free %s" % (word_out("/proc/meminfo", "MemTotal"),
                                word_out("/proc/meminfo", "MemAvailable"))))


def hidden(text, passwords, home):
    """The text without what is of its author alone."""
    for one in sorted((p for p in passwords if p), key=len, reverse=True):
        text = text.replace(one, "<password>")
    # what a user gives to the programs of a container may be a secret
    text = re.sub(r"""startup_env=("[^"]*"|'[^']*'|\S+)""",
                  lambda m: re.sub(r"\b(?!CLOONIX_|startup_env)(\w+)=[^\s\"']+",
                                   r"\1=<value>", m.group(0)), text)
    if home and home != "/":
        text = re.sub(re.escape(home) + r"(?![\w.-])", "~", text)
    return text


def last_of(lines, net):
    """The last messages of this net, without the name of the machine."""
    mark, host = "KERR: %s " % net, " %s " % socket.gethostname()
    return [ln.rstrip("\n").replace(host, " ", 1) for ln in
            collections.deque((ln for ln in lines if mark in ln), KEPT)]


def of_file(path, net):
    with open(path, "rb") as f:
        f.seek(max(os.fstat(f.fileno()).st_size - READ, 0))
        return last_of((ln.decode("utf-8", "replace") for ln in f), net)


def of_journal(net):
    with subprocess.Popen(["journalctl", "-b", "-q", "--no-pager"],
                          stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL, errors="replace") as p:
        return last_of(p.stdout, net)


def messages(net, toy, name):
    """(where they were read, the messages, the line that adds them when this
    user may not read them)."""
    files = [os.path.expanduser("~/cloonix_kerr/%s.log" % net)] if toy else \
        [p for p in LOGS if os.path.exists(p)]
    for path in files:
        try:
            return path, of_file(path, net), ""
        except OSError:
            if not toy:
                return path, [], "sudo grep 'KERR: %s ' %s | tail -%d >> %s" \
                    % (net, path, KEPT, name)
    if not toy:
        try:
            got = of_journal(net)
            return "journalctl -b", got, "" if got else \
                "sudo journalctl -b | grep 'KERR: %s ' | tail -%d >> %s" \
                % (net, KEPT, name)
        except OSError:
            pass
    return "no log was found", [], ""


def said(cl, *words):
    """What a line of cloonix prints."""
    try:
        r = subprocess.run(cl.own_client() + list(words), timeout=60,
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, errors="replace")
    except subprocess.TimeoutExpired:
        return "no end after 60 s"
    return r.stdout.strip("\n") or "(nothing)"


def run(cl, nets, argv):
    toy = os.path.exists(cl.TOY_CNF) and cl.needed("cloonix_get",
                                                   "report").toy()
    if len(argv) > 1 or argv and argv[0] not in nets:
        return cl.fault("report takes one net%s" % (
            cl.near(argv[0], nets) if len(argv) == 1 else ""),
            "those of the config: " + " ".join(sorted(nets)))
    net = argv[0] if argv else toy[0] if toy else cl.one_net(nets)
    if net not in nets:
        return cl.fault("the config has no net")
    name = "cloonix_report_%s.txt" % net
    here = cl.of_this_machine(nets[net].get("cloonix_ip", ""))
    log, got, line = messages(net, toy, name) if here else (
        "the net runs on another machine, its log is there", [], "")
    parts = [("cloonix report %s%s, %s" % (net, " of a toy" if toy else "",
                                           time.strftime("%Y-%m-%d %H:%M")),
              machine()),
             ("cloonix check", said(cl, "check"))]
    up = cl.probe_net(nets[net], 5)
    if up[0]:
        parts += [("version %s, cloonix cli %s %s" % (up[0], net, " ".join(w)),
                   said(cl, "cli", net, *w))
                  for w in (("dump", "commands"), ("dump", "topo"))]
    else:
        parts.append(("the net %s does not answer" % net, up[2] or
                      "it is not started, or it stopped"))
    parts.append(("%s, the last %d messages of %s" % (log, len(got), net),
                  "\n".join(got) or "(none)"))
    text = hidden("\n\n".join("==== %s\n%s" % p for p in parts) + "\n",
                  [e.get("cloonix_passwd") for e in nets.values()],
                  os.path.expanduser("~"))
    try:
        with open(name, "w", encoding="utf-8") as f:
            f.write(text)
    except OSError as err:
        return cl.fault("%s not written" % name, err.strerror,
                        ("cd; cloonix report %s" % net,))
    print("%s: the machine, %s, %d messages of its log" % (
        name, "the net and its lines" if up[0] else "the net does not answer",
        len(got)))
    if line:
        print("The log is not for this user. This line adds it:\n" + line)
    print("Read it before it leaves: it has the names and the addresses of "
          "your network, no\npassword. A new issue takes it, with what you "
          "typed and what you expected:\n" + ISSUES)
    return 0
