#!/usr/bin/env python3
"""sub_client_exits - how the client ends when the line or its reader is
wrong: a reader that closes the pipe early ends it quietly with status 0,
an unknown verb, an unknown net, a wrong word and a wrong option before the
verb end it with a status and a sentence, never a python traceback. Whole
lines typed in a terminal run, none waits for one more word; a line cut short
does; the mistakes of a first day are answered by what to type.

  items     the same with a machine there: a word in the place of another
  all_of    del of a name with a star; cloonix - , the lines of its stdin, a
            wrong one that stops no other, those of a shell refused whole
  others    another program on the port of a net: one that closes, one that
            speaks http, one that says nothing; a config that lacks a word
"""
import contextlib
import os
import pty
import select
import subprocess

from sublib import *


def client(argv, closed=False):
    """(status of the client, its stderr); closed: its stdout is a pipe
    whose reader has already gone, so its first write meets EPIPE."""
    cmd = list(CLOONIX) + argv
    show(" ".join(["cloonix"] + argv) + (" > a closed pipe" if closed else ""))
    if not closed:
        r = subprocess.run(cmd, capture_output=True, text=True,
                           stdin=subprocess.DEVNULL)
        return r.returncode, r.stderr
    rfd, wfd = os.pipe()
    os.close(rfd)
    try:
        r = subprocess.run(cmd, stdout=wfd, stderr=subprocess.PIPE, text=True,
                           stdin=subprocess.DEVNULL, timeout=60)
    finally:
        os.close(wfd)
    return r.returncode, r.stderr


def typed(argv, wait=20):
    """(what is on the screen, its status) of a line typed in a terminal and
    nothing more, None when it still waits for a word."""
    show(" ".join(["cloonix"] + argv) + "      in a terminal")
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp(CLOONIX[0], list(CLOONIX) + argv)
    out, end = b"", time.time() + wait
    while time.time() < end:
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        try:
            some = os.read(fd, 65536)
        except OSError:
            some = b""
        if not some:
            os.close(fd)
            return out.decode("utf-8", "replace"), \
                os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
        out += some
    os.kill(pid, 9)
    os.waitpid(pid, 0)
    os.close(fd)
    return out.decode("utf-8", "replace"), None


def in_terminal(case):
    line, status, text = case
    said, code = typed(line.split(), 20 if status is not None else 3)
    if code != status or text not in " ".join(said.split()):
        raise Fail("cloonix %s in a terminal: status %s and '%s' wanted, "
                   "status %s: %s" % (line, status, text, code, said[-400:]))


# what is typed wrong, and what the answer proposes
MISTAKES = (
    ("pulg tisubNo eth0 lan1", "try : cloonix cli %s plug tisubNo eth0 lan1"),
    ("ls", "cloonix cli %s dump topo"),
    ("topo", "try : cloonix cli %s dump topo"),
    ("ping tisubNo tisubNp", "try : cloonix cli %s why tisubNo tisubNp"),
    ("exec tisubNo ls", "try : cloonix cli %s ssh tisubNo ls"),
    ("plug tisubNo 0 lan1", "asked : plug tisubNo eth0 lan1"),
    ("dump", "as : cloonix cli %s dump topo"),
    ("open tisubNo", "try : cloonix cli %s open tisubNo 80"),
    ("apply tisubNoLab", "it is no file and no lab"),
    ("add tisubNo eth=1 trixie", "try : cloonix cli %s add cnt tisubNo"),
    ("add cnt tisubNo eth=1", "as : cloonix cli %s add cnt cnt1 eth=1"),
    ("add cnt tisubNo eth=1 trixie.qcow2", "add kvm tisubNo"),
    ("cnf tisubNo eth0 10.0.0.1/24", "cnf tisubNo eth0 ip=10.0.0.1/24"),
    ("cnf tisubNo 0 ip 10.0.0.1/24", "cnf tisubNo 0 ip=10.0.0.1/24"),
    ("plug tisubNo:eth0 lan1", "plug tisubNo eth0 lan1"),
    ("add cnt tisubNo tisubNp trixie", "add cnt tisubNo eth=1 trixie"),
    ("add cnt tisubNo eth 1 image=tisubNoImage", "add cnt tisubNo eth=1 "
                                                 "tisubNoImage"),
    ("scp tisubNoFile tisubNo:", "tisubNoFile: No such file or directory"),
    ("apply tisubNoLab -tests", "apply tisubNoLab --test"),
    ("plug tisubNo eth0", "the lan is missing"),
    ("plug tisubNo eth0 lan1", "nothing has that name"),
    ("scp notes tisubNo", "scp notes tisubNo:"),
    ("tisubNo add cnt", "try : cloonix cli %s add cnt tisubNo"),
    ("tisubNo why tisubNp", "try : cloonix cli %s why tisubNo tisubNp"),
    ("--wait 3 dump topo", "try : cloonix --wait 3 cli %s dump topo"),
    ("cnf tisubNo eth0 up", "cnf tisubNo eth0 link=up"),
    ("cnf tisubNo eth0 10.0.0.1 255.255.255.0",
     "cnf tisubNo eth0 ip=10.0.0.1/255.255.255.0"),
    ("ssh tisubNo -it bash", "ssh tisubNo bash"),
    ("add cnt tisubNo eth=1 tisub:24.04", "one of Docker Hub: "
     "docker:tisub:24.04"),
    ("sniff tisubNo eth0 -w x.pcap", "try : cloonix cli %s sniff tisubNo eth0 "
     "--pcap > x.pcap"),
    ("d", "'d' fits demo, dump, del"),
    ("add switch tisubNo", "'switch' is none of them"),
    ("add a2b tisubNo delay=20", "sets it: cloonix cli %s cnf tisubNo "
     "delay=20"),
    ("add" + " lan tisubNo", "try : cloonix cli %s plug <name> eth0 tisubNo"),
    ("add nat tisubNo publish=80", "publish=8080:80"),
    ("add nat tisubNo publish=80:70000", "70000 is not a port"),
    ("add nat tisubNo publish=80:80/sctp", "the protocol is tcp or udp"),
    ("add nat tisubNo publish=none publish=80:80", "cannot be given beside"),
    ("add nat tisubNo publish=10.0.0.300:80:80", "is not an ipv4 address of"),
    ("add sat tisubNo gateways=x", "are whole numbers"),
    ("dump lab /proc/x.yml", "/proc/x.yml cannot be written"),
    ("dump lab a.yml b.yml", "dump lab takes one file, or nothing"),
    ("apply a.yml b.yml", "apply takes a file, --dry"),
    ("wait", "try : cloonix cli %s wait all"),
    ("trace", "trace wants one kind"),
    ("trace probe", "trace probe wants a guest name"),
    ("rpc", "rpc wants one json argument"), ("rpc x", "is not valid json"),
    ("demo two_sites", "cloonix cli %s apply two_sites --only --test"),
    ("demo tisubNo", "no demo called 'tisubNo'"))


def mistake(case):
    line, text = case
    if "%s" in text:
        text %= NET
    rc, err = client(["cli", NET] + line.split())
    no_traceback(err, line)
    if rc == 0 or text not in " ".join(err.split()):
        raise Fail("cli %s: '%s' wanted, status %d: %s" % (line, text, rc,
                                                           err[:500]))


# at the place of the first verb, and what they are answered by, alone
MEANT = (("ssh tisubNo ls", r"cloonix cli \S+ ssh tisubNo ls"),
         (NET + " dump topo", "cloonix cli %s dump topo" % NET),
         (NET + " cli dump topo", "cloonix cli %s dump topo" % NET),
         ("statr " + NET, "cloonix start " + NET),
         ("labs", r"cloonix cli \S+ demo"), ("cli", r"cloonix cli \S+"),
         # the client of a toy stops its net then
         *(() if TOY else (("stop", r"cloonix stop \S+"),)))


# with the machine tisubEc, eth0 and eth1, there
ON_ITEM = (
    ("plug tisubEl tisubEc eth0", "try : cloonix cli %s plug tisubEc eth0 "
     "tisubEl"),
    ("plug tisubEc eth0 eth1", "eth1 is the word of an interface"),
    ("plug tisubEc eth5 tisubEl", "has no eth5, 2 eth in all"),
    ("plug tisubEc wlan0 tisubEl", "has no wlan0"),
    ("plug tisubEc eth0 tisubEc eth0", "a cable has two ends"),
    ("cnf tisubEc eth0 cpu=10", "only: cloonix cli %s cnf tisubEc cpu=10"),
    ("cnf tisubEc eth0 note=here", "name: cloonix cli %s cnf tisubEc "
     "note=here"),
    ("cnf tisubEc delay=20", "an a2b on the cable, cloonix cli %s cnf <a2b> "
     "delay=20"),
    ("cnf tisubEc x=4", "x= and y= together"),
    ("cnf tisubEc eth0 ip=10.0.0.1", "try : cloonix cli %s cnf tisubEc eth0 "
     "ip=10.0.0.1/24"),
    ("cnf tisubEc eth0 ip=10.0.0.0/24", "is the network, not a machine"),
    ("cnf tisubEc eth0 ip=10.0.0.300/24", "is not an address with its mask"),
    ("cnf tisubEc eth0 ip=10.0.0.1/24 gw=10.0.9.1", "is on no network of"),
    ("cnf tisubEc name=x", "not a setting cloonix knows"),
    ("cnf tisubEc bw=5", "a setting of enb1 or gnb1, that comes before it:"),
    ("add cnt tisubEc eth=1 " + CNT_ROOTFS, "cloonix cli %s del tisubEc"),
    ("why tisubEc tisubNo", "tisubNo is no machine of the net"),
    ("why tisubEc tisubEc http", "a machine or an address, and a port"),
    ("open tisubEc", "try : cloonix cli %s open tisubEc 80"),
    ("open tisubEc http", "http is not a port"),
    ("outage tisubEc", "outage takes a guest, an address"),
    ("wait tisubNo", "no machine is called tisubNo"),
    ("ssh tisubNo", "there : tisubEc"),
    ("scp /etc tisubEc:/tmp", "add -r to copy it whole"),
    ("scp tisubEc:/etc /tmp", "add -r to copy it whole"),
    ("scp tisubEc:/a tisubEc:/b", "from a guest to another"),
    ("scp /etc/hosts tisubEc:/no/where/", "/no/where/: No such file"),
    ("sniff tisubEc eth9", "has no eth9"),
    ("ssh tisubEc tisubprog", "tisubprog: command not found"),
    ("save tisubEc tisubNo.tar.gz", "is not the name of an image"),
    ("dump ip tisubEc", "dump ip <nat> <guest>"))


def t_items():
    must(cli("plug", "tisubEc", "eth1", "tisubEl"), "plug")
    before = dump_list()
    each("mistakes on an item", ON_ITEM, mistake)
    # a sniff refused has set nothing, an address refused neither
    if dump_list() != before:
        raise Fail("a line refused has changed the net:\n%s\nit was\n%s"
                   % (dump_list(), before))


def piped(text):
    show("cloonix -        with on its stdin:\n" + text.rstrip())
    r = subprocess.run(CLOONIX + ["-"], input=text, capture_output=True,
                       text=True)
    no_traceback(r.stderr, "cloonix -")
    return r.returncode, r.stderr


def t_all_of():
    tap = "cloonix cli %s add tap tisubEt%%s\n" % NET
    code, err = piped("# two taps\n" + tap % 1 + "cloonix cli %s nosuch\n\n"
                      % NET + tap % 2)
    if code != 2 or "no verb called 'nosuch'" not in err or \
       not in_topo("tisubEt1") or not in_topo("tisubEt2"):
        raise Fail("a wrong line between two: exit %d, %s\n%s"
                   % (code, err, topo()))
    for line, text in (("for i in 1 2; do", "line 2 is for a shell"),
                       ("ls /tmp", "line 2 is for a shell"),
                       ("cloonix cli %s dump topo > x" % NET, "line 2 is for"),
                       ("cloonix cli %s del $X" % NET, "line 2 is for a shell"),
                       ("cloonix cli %s cnf a note='b" % NET, "line 2: ")):
        code, err = piped(tap % 3 + line + "\n")
        if code != 2 or text not in err or in_topo("tisubEt3"):
            raise Fail("%s on the stdin: exit %d, %s" % (line, code, err))
    r = cli("del", "tisubEt*")
    if r.returncode or in_topo("tisubEt1") or in_topo("tisubEt2") or \
       "cloonix: del " not in r.stderr or not in_topo("tisubEc"):
        raise Fail("del tisubEt*: exit %d, %s\n%s" % (r.returncode, r.stderr,
                                                     topo()))


@contextlib.contextmanager
def another(answer):
    """(its port) a program that gives answer to whoever connects, None for
    nothing at all"""
    with socket.create_server(("127.0.0.1", 0)) as s:
        def serve():
            held = []
            while True:
                try:
                    c, _ = s.accept()
                    held.append(c)
                    if answer is not None:
                        c.recv(4096)
                        c.sendall(answer)
                        c.close()
                except OSError:
                    if s.fileno() < 0:
                        return
        threading.Thread(target=serve, daemon=True).start()
        yield s.getsockname()[1]


def t_others():
    for answer, what in ((b"", "that closes"), (None, "that says nothing"),
                         (b"HTTP/1.1 400 Bad Request\r\n\r\n", "of http")):
        with another(answer) as port:
            t = time.time()
            rc, err = client(["--wait", "3", "-s", "127.0.0.1:%d:x" % port,
                              "cli", "dump", "topo"])
        no_traceback(err, "a program " + what)
        if rc != 2 or "cannot reach the cloonix server" not in err or \
           time.time() - t > 20:
            raise Fail("a program %s on the port: status %d after %d s: %s"
                       % (what, rc, time.time() - t, err))
    with tempfile.NamedTemporaryFile("w") as f:
        f.write("CLOONIX_NET: here {\n  cloonix_ip 127.0.0.1\n}\n")
        f.flush()
        wrong_option((("--cfg", f.name, "cli", "here", "dump", "topo"),
                      "net 'here' is missing ip, port or passwd"))


def the_line(case):
    line, want = case
    rc, err = client(line.split())
    if rc == 0 or not re.fullmatch(r".*\n%s\n" % want, err):
        raise Fail("cloonix %s: a line '%s' wanted, status %d: %s" % (
            line, want, rc, err[:500]))


def no_traceback(err, what):
    if "Traceback" in err or "the client itself broke" in err:
        raise Fail("%s: the client broke: %s" % (what, err.strip()[:300]))


def wrong_option(case):
    argv, words = case
    rc, err = client(list(argv))
    no_traceback(err, " ".join(argv))
    if rc != 2 or words not in err:
        raise Fail("cloonix %s: status 2 and '%s' wanted, status %d: %s"
                   % (" ".join(argv), words, rc, err[:300]))


def sub_client_exits():
    # An answer into a reader that has gone, as after head: quiet, status 0.
    for argv in (["help"], ["cli", NET, "dump", "commands"],
                 ["cli", NET, "dump", "topo"]):
        rc, err = client(argv, closed=True)
        no_traceback(err, " ".join(argv))
        if rc != 0 or err.strip():
            raise Fail("%s > closed pipe: status %d, stderr %r -- a closed pipe must "
                       "end the client quietly" % (" ".join(argv), rc,
                                                   err.strip()[:200]))
    rc, err = client(["nosuchverb"])
    no_traceback(err, "unknown verb")
    if rc == 0 or "unknown verb" not in err:
        raise Fail("unknown verb: status %d, stderr %r" % (rc, err[:200]))
    rc, err = client(["cli", "nosuchnet", "dump", "commands"])
    no_traceback(err, "unknown net")
    if rc == 0 or "not a net of the config" not in err:
        raise Fail("unknown net: status %d, stderr %r" % (rc, err[:200]))
    rc, err = client(["cli", NET, "titi"])
    no_traceback(err, "wrong word")
    if rc == 0 or "no verb called 'titi'" not in err:
        raise Fail("wrong word: status %d, stderr %r" % (rc, err[:200]))
    each("options", (
        (("--wait",), "--wait wants a value"),
        (("--wait", "long", "list"), "--wait wants a number"),
        (("--nosuch", "list"), "unknown option --nosuch"),
        (("-s", "127.0.0.1:45211", "cli", "dump", "topo"),
         "wants host:port:passwd"),
        (("-s", "127.0.0.1:port:pw", "cli", "dump", "topo"),
         "wants host:port:passwd"),
        (("--cfg", "/no/such/file", "list", "0"), "no such config file"),
        (("--cfg", "/etc/passwd", "list", "0"), "/etc/passwd holds no net"),
        (("cli",), "cli wants a net name"),
        (("cli", "dump", "topo"), "try   : cloonix cli %s dump topo" % NET),
        (("check", "all"), "check takes nothing"),
        (("--via-unix", "/x", "cli", "dump", "topo"),
         "--via-unix is for ssh, scp and files"),
        (("--via-unix", "/x", "cli", "files", "a", "b"),
         "files takes one name with it"),
        (("-s", "127.0.0.1:9:x", "cli", "demo"), "a demo names its net"),
        (("-s", "127.0.0.1:9:x", "cli", "add", "c2c", "x", PEER),
         "add c2c needs the net name"),
        (("start", NET, PEER), "this toy is the net " + NET if TOY else
         "cloonix start %s\ncloonix start %s\n" % (NET, PEER)),
        (("stop", NET, "now"), "cloonix stop " + NET),
        (("list", "soon"), "list takes a number of seconds"),
        (("get", CNT_ROOTFS, "name=x"), "goes with one image of a registry"),
        (("get", CNT_ROOTFS, "start=/etc/hosts"), "go with one image of a"),
        (("get", "--nosuch"), "not --nosuch")), wrong_option)
    each("mistakes", MISTAKES, mistake)
    each("the first verb", MEANT, the_line)
    # nothing listens on the port of a net that is not started
    for words in (["ssh", "tisubNo"], ["scp", "tisubNo:/etc/hosts", "."],
                  ["files", "tisubNo"],
                  ["cnf", "tisubNo", "eth0", "ip=10.0.0.1/24"]):
        rc, err = client(["-s", "127.0.0.1:9:x", "cli", *words])
        if rc != 2 or "is not started" not in err or "try   : cloonix start" \
           not in err:
            raise Fail("%s in a net not started: status %d, %s" % (
                words[0], rc, err[:300]))
    each("lines in a terminal", (
        ("get " + CNT_ROOTFS, 0, "is in"), ("get --help", 0, "[<image>...]"),
        ("cli %s help why" % NET, 0, "why <guest>"), ("list 0", 0, NET),
        ("cli %s dump commands" % NET, 0, ""),
        ("cli %s apply two_sites --dry" % NET, 0, "lines, nothing done"),
        ("cli %s test tisubNoFile.txt" % NET, 2, "cannot be read"),
        ("cli %s open tisubNo 80" % NET, 1, "KO_name_not_found"),
        ("cli %s why tisubNo" % NET, 1, "named tisubNo"),
        ("cli %s why tisubNo 10.0.0.1" % NET, 1, "no machine is called"),
        ("cli %s save tisubNo tisubNo" % NET, 1,
         "no kvm and no container has that name"),
        ("cli %s plug tisubNo eth0 tisubNp eth0" % NET, 1, "no item is"),
        ("cli %s add cnt" % NET, None, "<name>"),
        ("ssh tisubNo ls", None, "ssh tisubNo ls this line? [Y/n]")),
         in_terminal)
    try:
        clean("tisubEc")
        add_cnt("tisubEc", "vv")
        wait_answer("tisubEc")
        steps(t_items, t_all_of, t_others)
        delete("tisubEc")
    finally:
        clean("tisubEc", "tisubEt1", "tisubEt2", "tisubEt3")
    print("      a closed pipe ends it quietly; a wrong verb, net, word or "
          "option ends it with a status and a sentence")


if __name__ == "__main__":
    run("client_exits", sub_client_exits)
