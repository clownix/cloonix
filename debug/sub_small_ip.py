#!/usr/bin/env python3
"""sub_small_ip - what the agent of a container does for an image of docker,
which has no ip and names the uid of its program:

  ip     the agent called by a link named ip in /tmp of the guest: each show
         gives the text of the ip of the image, each change made by it is
         read back by the ip of the image, each refusal has the words and the
         exit code of the ip of the image; what it does not know says so
  as     as 65534:65534 id prints that uid, a program not found gives 127, a
         file that is no program 126, a wrong uid 1; /dev/stdout is opened
         again by that uid on a pipe
  own    a list of "<uid> <gid> <mode> <path>": owners and modes read back,
         the setuid bit kept, a space in a path, a link and not its target,
         a path missing passed over; a wrong line and a path refused counted,
         exit code 1
  start  /etc/cloonix_start started by pid 1 with the variables of
         startup_env=, its output and its exit code in
         /var/log/cloonix_start.log; not started with CLOONIX_START=0. The
         /etc of this container is a copy of the one of the image, put on it
         by vmount=
"""
import os
import shutil
import subprocess
import tempfile
import time
from sublib import *

C, S = "tisubSip", "tisubSipS"
AGENT = "/cloonixmnt/cnf_fs/cloonix-agent"
IP = "/tmp/tisubSip/ip"
START = """#!/bin/sh
echo "TI_A=$TI_A oom=$(cat /proc/self/oom_score_adj)"
echo "on stderr" >&2
%s as 65534:65534 sh -c 'echo "uid $(id -u)" > /dev/stdout'
exit 7
""" % AGENT

SHOWS = ("-br addr", "-br link", "-o addr show", "-o link show", "addr",
         "link", "route", "-6 route", "-4 -br addr show eth0", "a s dev eth0",
         "-6 -o addr show", "route show default", "addr show scope global")
# the change, how it is read by the ip of the image, what must be there or,
# after a !, must not
CHANGES = (
    ("link set eth0 up", "-br link show eth0", "UP"),
    ("link set dev eth0 mtu 1400", "link show eth0", "mtu 1400"),
    ("addr add 10.61.0.1/24 dev eth0", "-o addr show eth0", "10.61.0.1/24 sc"),
    ("a a 10.62.0.1/24 brd + dev eth0", "addr show eth0", "brd 10.62.0.255"),
    ("addr add 10.63.0.1 dev eth0", "-br addr show eth0", "10.63.0.1/32"),
    ("addr del 10.63.0.1/32 dev eth0", "-br addr show eth0", "!10.63.0.1"),
    ("route add default via 10.61.0.254", "route", "default via 10.61.0.254"),
    ("route replace default via 10.61.0.253", "route", "via 10.61.0.253"),
    ("route add 10.64.0.0/16 dev eth0", "route", "10.64.0.0/16 dev eth0"),
    ("r del 10.64.0.0/16", "route", "!10.64.0.0/16"),
    ("addr add fd61::1/64 dev eth0", "-6 -br addr", "fd61::1/64"),
    ("-6 route add default via fd61::2", "-6 route", "default via fd61::2"),
    ("-6 route del default", "-6 route", "!default"),
    ("addr flush dev eth0", "-br addr show eth0", "!10.6"),
    ("link set dev eth0 down", "-br link show eth0", "DOWN"))
REFUSED = ("link set eth9 up", "addr show eth9", "addr add 10.61.0.1/24",
           "addr add 10.61.0.300/24 dev eth0", "addr add 127.0.0.1/8 dev lo",
           "addr del 10.61.0.77/24 dev eth0", "route del 10.65.0.0/16",
           "route add 10.65.0.0/16 via 10.66.0.1")
UNKNOWN = ("link add tisub0 type dummy", "rule", "-j addr", "route get 1.1.1.1")


def said(ip, words):
    return ssh(C, "%s %s 2>&1; echo rc $?" % (ip, words), quiet=True)


def t_ip():
    bad = []
    ssh(C, "mkdir -p %s && ln -sf %s %s" % (os.path.dirname(IP), AGENT, IP))
    v6 = "yes" in ssh(C, "test -e /proc/net/if_inet6 && echo yes", check=False)

    def shows(when):
        # no address still tested for a double between the two answers
        until(lambda: "tentative" not in ssh(C, "ip addr", quiet=True), 10)
        for words in SHOWS:
            real, small = said("ip", words), said(IP, words)
            if real != small:
                bad.append("%s, ip %s:\n%s  the small one:\n%s"
                           % (when, words, real, small))

    shows("nothing set")
    for words, read, want in CHANGES:
        if not v6 and ("-6" in words or "::" in words):
            continue
        got = said(IP, words)
        if got != "rc 0\n":
            bad.append("ip %s: %s" % (words, got.strip()))
        there = want.strip("!") in ssh(C, "ip " + read, quiet=True)
        if there == want.startswith("!"):
            bad.append("ip %s: not seen by ip %s, wanted %s"
                       % (words, read, want))
        if words.startswith("route replace"):
            shows("addresses and routes set")
    for words in REFUSED:
        real, small = said("ip", words), said(IP, words)
        if real != small or "rc 0" in small:
            bad.append("ip %s:\n%s  the small one:\n%s" % (words, real, small))
    for words in UNKNOWN:
        small = said(IP, words)
        if "not known by the small ip" not in small or "rc 1\n" not in small:
            bad.append("ip %s: %s" % (words, small.strip()))
    print("      ip: %d shows twice, %d changes, %d refusals, ipv6 %s"
          % (len(SHOWS), len(CHANGES), len(REFUSED) + len(UNKNOWN),
             "too" if v6 else "not in this kernel"))
    if bad:
        raise Fail("\n  ".join(bad))


def t_as():
    bad = []
    for words, want in (
            ("65534:65534 id -u", "65534\nrc 0\n"),
            ("65534:65533,65532 id -G", "65533 65532\nrc 0\n"),
            ("65534:65534 sh -c 'echo x > /dev/stdout' | cat", "x\nrc 0\n"),
            ("0:0 tisub_none", "tisub_none: No such file or directory\nrc 127\n"),
            ("0:0 /etc/passwd", "/etc/passwd: Permission denied\nrc 126\n"),
            ("nobody:0 id", "<program> [args...]\nrc 1\n")):
        got = ssh(C, "%s as %s 2>&1; echo rc $?" % (AGENT, words))
        if not got.endswith(want):
            bad.append("as %s: %r, wanted %r" % (words, got, want))
    if bad:
        raise Fail("\n  ".join(bad))


def t_own():
    d = "/tmp/tisubOwn"
    ssh(C, "mkdir %s && cd %s && touch 'a b' su t && chmod 644 t && ln -s t l && "
           "printf '%%s\\n' '33 34 0640 %s/a b' '0 5 4755 %s/su' "
           "'7 8 777 %s/l' '1 1 644 %s/none' > good && "
           "printf '%%s\\n' '1 1 644 %s/t' 'x' '1 1 644 /proc/version' > bad"
        % ((d,) * 7))
    got = ssh(C, "cd %s; %s own good 2>&1; echo rc $?; "
                 "stat -c '%%u %%g %%a %%n' 'a b' su l t" % (d, AGENT))
    want = "rc 0\n33 34 640 a b\n0 5 4755 su\n7 8 777 l\n0 0 644 t\n"
    if got != want:
        raise Fail("own: %r, wanted %r" % (got, want))
    got = ssh(C, "cd %s; %s own bad 2>&1; echo rc $?; stat -c %%u t; "
                 "%s own none 2>&1; echo rc $?" % (d, AGENT, AGENT))
    want = ("own: 2 of 3 not done, first x: Invalid argument\nrc 1\n1\n"
            "own: none: No such file or directory\nrc 1\n")
    if got != want:
        raise Fail("own, a wrong list: %r, wanted %r" % (got, want))


def t_start():
    host = tempfile.mkdtemp(prefix="tisub_sip_", dir=BULK if TOY else None)
    seen = shared_file(os.path.basename(host))[1]
    log = "cat /var/log/cloonix_start.log"
    try:
        os.chmod(host, 0o755)
        tgz = os.path.join(host, "etc.tar.gz")
        ssh(C, "tar czf /tmp/etc.tar.gz --exclude=./cloonix.cfg -C /etc .")
        must(cli("scp", "%s:/tmp/etc.tar.gz" % C, tgz), "scp of /etc")
        must(subprocess.run(["tar", "xzf", tgz, "-C", host, "--no-same-owner"],
                            capture_output=True, text=True), "tar of /etc")
        with open(os.path.join(host, "cloonix_start"), "w") as f:
            f.write(START)
        os.chmod(os.path.join(host, "cloonix_start"), 0o755)
        add_cnt(S, "s", ("startup_env=TI_A=user", "vmount=%s:/etc" % seen))
        wait_answer(S)
        want = ("TI_A=user oom=0\non stderr\nuid 65534\n"
                "cloonix: /etc/cloonix_start ended, exit code 7\n")
        got = ""
        for _ in range(20):
            got = ssh(S, log, check=False, quiet=True)
            if "ended" in got:
                break
            time.sleep(0.5)
        if got != want:
            raise Fail("cloonix_start.log is %r, wanted %r" % (got, want))
        delete(S)
        add_cnt(S, "s", ("startup_env=CLOONIX_START=0", "vmount=%s:/etc" % seen))
        wait_answer(S)
        got = ssh(S, log)
        if got != ("cloonix: CLOONIX_START=0, /etc/cloonix_start not "
                   "started\n"):
            raise Fail("CLOONIX_START=0: cloonix_start.log is %r" % got)
    finally:
        clean(S)
        shutil.rmtree(host, ignore_errors=True)


def sub_small_ip():
    clean(C, S)
    try:
        add_cnt(C, "s")
        wait_answer(C)
        steps(t_ip, t_as, t_own, t_start)
    finally:
        clean(C, S)


if __name__ == "__main__":
    run("small ip, as and cloonix_start", sub_small_ip)
