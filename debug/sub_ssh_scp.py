#!/usr/bin/env python3
r"""sub_ssh_scp - ssh with a command and scp, their corners, in a container.

    ./sub_ssh_scp.py [net] [peer]          defaults: nemo mito

  ssh       the exit code of the command, 127 of one that is not there, 137
            of one killed; its two outputs apart, its input given, bytes that
            are no text, 3 MB whole, words that keep their spaces; a guest
            that is not there, or no guest: exit 2 and why
  script    no command and no terminal, a script on the input or nothing: a
            shell that ends with them, its output alone, its exit code
  home      a path with no / in front, or none: from the home of the guest,
            up, down and by -r
  names     a file up then down under each odd name: a space, an accent,
            quotes, a dollar, a line break, a star, a backslash, a dash in
            front, a colon, 255 characters, bytes that are no utf-8, a face of
            four bytes: the same bytes, the place it landed told
  kinds     a file of size zero, a file of /proc of no size, the mode kept;
            a directory with a space, all these names, an empty one, a link to
            nowhere and a fifo in it, up and down by -r; a setuid bit of the
            guest left there; what cannot be read said, the rest copied
  ways      8 MB up and down by the socket of the net, then in tls by its
            port as a distant client, the way told by the test points
  wrong     a name with a colon taken as a guest, a guest on both sides, a
            directory with no -r, a file or a directory that is not there on
            either side: exit code, sentence, and no file left
  full      no space left, in the guest and here: told, the next one goes
  deleted   the guest deleted under a ssh, the same by cloonix-cxp-cli, a scp
            up, a scp down and a sniff: each ends, not with 0, and the name
            is free
"""
import hashlib
import os
import shutil
import tempfile
import flowprof
from sublib import *

C, L = "tisubSc", "tisubSl"
CXP = "/usr/libexec/cloonix/cloonfs/bin/cloonix-cxp-cli"
NAMES = ("a b", "\u00e9t\u00e9 \u00e0", "q'uote", 'dq"uote', "do$HOME`id`",
         "new\nline", "star*?", "back\\slash", "-dash", ".hidden", "se;mi",
         "12:30.log", "tab\there", "n" * 255, os.fsdecode(b"caf\xe9"),
         "\U0001f600 \u4e16")


def client(*args, data=None, out=None):
    """(exit code, stdout, stderr) of cloonix cli <net> args, as bytes"""
    show("cloonix cli %s %s" % (NET, " ".join(
        ascii(a)[1:-1][:60] if a.isprintable() or len(a) > 60 else ascii(a)
        for a in args)))
    r = subprocess.run(CLOONIX + ["cli", NET] + list(args), input=data,
                       stdin=subprocess.DEVNULL if data is None else None,
                       stdout=out or subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=120)
    return r.returncode, r.stdout, r.stderr


def refused(rc, words, *args):
    code, out, err = client(*args)
    said = ((out or b"") + err).decode(errors="replace").strip()
    if code != rc or words not in said:
        raise Fail("%s: exit %d and '%s' wanted, exit %d: %s"
                   % (" ".join(args)[:100], rc, words, code, said))


def t_ssh():
    for cmd, rc, out, err in (
            ("exit 3", 3, b"", b""),
            ("tisub_no_such_program", 127, b"", None),
            ("kill -9 $$", 137, b"", b""),
            ("echo one; echo two >&2; exit 9", 9, b"one\n", b"two\n"),
            ("printf '\\377\\000\\r\\n\\001'", 0, b"\xff\0\r\n\1", b""),
            ("printf '\u00e9\u4e16\U0001f600'", 0,
             "\u00e9\u4e16\U0001f600".encode(), b"")):
        got = client("ssh", C, cmd)
        if got[:2] != (rc, out) or (err is not None and got[2] != err):
            raise Fail("ssh \"%s\": exit %d, %r and %r wanted, got %r"
                       % (cmd, rc, out, err, got))
    got = client("ssh", C, "printf", "%s|", "a  b", "it's", "$HOME", "*", "")
    if got[1] != b"a  b|it's|$HOME|*||":
        raise Fail("ssh of several words: each kept as it is wanted, got %r"
                   % (got,))
    data = os.urandom(300000)
    got = client("ssh", C, "md5sum; exit 4", data=data)
    if got[0] != 4 or got[1].split()[:1] != [
            hashlib.md5(data).hexdigest().encode()]:
        raise Fail("ssh of a command that reads 300 KB: %r" % (got,))
    got = client("ssh", C, "head -c 3000000 /dev/zero | tr '\\0' A")
    if got[0] or got[1] != b"A" * 3000000:
        raise Fail("ssh of a command that writes 3 MB: exit %d, %d bytes"
                   % (got[0], len(got[1])))
    refused(2, "no machine of that name in the net", "ssh", "tisubNo", "true")
    refused(2, "no machine of that name in the net", "ssh", "", "true")
    refused(2, "ssh wants a guest name", "ssh")


def t_script():
    for data, want in ((b"hostname\nexit 3\n", (3, C.encode() + b"\n")),
                       (b"hostname\n", (0, C.encode() + b"\n")),
                       (None, (0, b""))):
        got = client("ssh", C, data=data)[:2]
        if got != want:
            raise Fail("ssh %s < %s: %s wanted, %s" % (C, data, want, got))


def t_names():
    here, back = os.path.join(TMP, "up"), os.path.join(TMP, "down")
    os.mkdir(here)
    os.mkdir(back)

    def there_and_back(name):
        data = os.urandom(500)
        with open(os.path.join(here, name), "wb") as f:
            f.write(data)
        rc, _, err = client("scp", os.path.join(here, name), "%s:/tmp" % C)
        # its place comes in json, which has no byte but of utf-8
        told = b"" if "\udce9" in name else ("/tmp/%s\n" % name).encode()
        if rc or err != told:
            raise Fail("scp up of %a: exit %d, %a wanted, said: %a"
                       % (name, rc, told, err))
        rc, _, err = client("scp", "%s:/tmp/%s" % (C, name), back)
        if rc or open(os.path.join(back, name), "rb").read() != data:
            raise Fail("scp down of %a: exit %d %a" % (name, rc, err))
    each("names", NAMES, there_and_back)
    print("      %d odd names up and down, the same bytes" % len(NAMES))


def tree(top):
    """what is under top: the kind of each, the target of a link, the bytes
    of a file"""
    got = {}
    for root, dirs, files in os.walk(top):
        for n in dirs + files:
            p = os.path.join(root, n)
            got[os.path.relpath(p, top)] = (
                "link " + os.readlink(p) if os.path.islink(p) else
                "dir" if os.path.isdir(p) else open(p, "rb").read())
    return got


def t_kinds():
    path = os.path.join(TMP, "empty")
    open(path, "w").close()
    os.chmod(path, 0o750)
    must(cli("scp", path, C + ":/tmp/empty"), "scp of an empty file")
    if ssh(C, "stat -c '%s %a' /tmp/empty").split() != ["0", "750"]:
        raise Fail("an empty file of mode 750 arrived as %s"
                   % ssh(C, "stat -c '%s %a' /tmp/empty"))
    back = os.path.join(TMP, "empty.back")
    must(cli("scp", C + ":/tmp/empty", back), "scp of an empty file")
    st = os.stat(back)
    if (st.st_size, st.st_mode & 0o777) != (0, 0o750):
        raise Fail("an empty file of mode 750 came back of %d bytes, mode %o"
                   % (st.st_size, st.st_mode & 0o777))
    ssh(C, "chmod 4755 /tmp/empty")
    must(cli("scp", C + ":/tmp/empty", back), "scp of a setuid file")
    if os.stat(back).st_mode & 0o7777 != 0o755:
        raise Fail("a setuid file of the guest came of mode %o, 755 wanted"
                   % (os.stat(back).st_mode & 0o7777))
    must(cli("scp", C + ":/proc/version", back), "scp of a file of /proc")
    if open(back).read() != ssh(C, "cat /proc/version"):
        raise Fail("/proc/version came as %r" % open(back).read())

    top = os.path.join(TMP, "the dir")
    os.makedirs(os.path.join(top, "sub", "nothing in it"))
    for name in NAMES + (os.path.join("sub", "\u00e9"),):
        with open(os.path.join(top, name), "wb") as f:
            f.write(os.fsencode(name))
    os.symlink("nowhere", os.path.join(top, "link"))
    want = tree(top)
    os.mkfifo(os.path.join(top, "fifo"))
    must(cli("scp", "-r", top, C + ":/tmp"), "scp -r up")
    down = os.path.join(TMP, "tree")
    os.mkdir(down)
    must(cli("scp", "-r", C + ":/tmp/the dir", down), "scp -r down")
    got = tree(os.path.join(down, "the dir"))
    if got != want:
        raise Fail("a directory up then down by -r:\n%s\nwanted:\n%s"
                   % (got, want))
    print("      an empty file, a file of /proc, a tree of %d entries: the "
          "same" % len(want))
    if os.getuid() == 0:
        return
    shut = os.path.join(TMP, "shut")
    os.makedirs(os.path.join(shut, "d"))
    for name in "amz":
        open(os.path.join(shut, name), "w").close()
    for name in "dm":
        os.chmod(os.path.join(shut, name), 0)
    rc, _, err = client("scp", "-r", shut, C + ":/tmp")
    os.chmod(os.path.join(shut, "d"), 0o700)
    there = ssh(C, "ls /tmp/shut").split()
    if rc != 1 or err.count(b"not copied") != 2 or there != ["a", "d", "z"]:
        raise Fail("scp -r of a directory with two entries closed to us: exit "
                   "%d, %s in the guest, said: %a" % (rc, there, err))


def t_ways():
    """The user of this machine goes to doorways by its socket, a distant one
    by proxymous in tls, as CLOONIX_REQUIRE_TLS=1 does: the same bytes, and
    the test points say which way they took."""
    def by_proxymous():
        time.sleep(2.2)
        return flowprof.relays().get("proxymous of %s" % NET, {}).get(
            "doors_in", {}).get("bytes", 0)

    blob = os.urandom(8000000)
    path = os.path.join(TMP, "big")
    with open(path, "wb") as f:
        f.write(blob)
    for env, least, most in ((None, 0, 1000000), ("1", 8000000, 9000000)):
        before = by_proxymous()
        if env:
            os.environ["CLOONIX_REQUIRE_TLS"] = env
        try:
            must(cli("scp", path, C + ":/tmp/big"), "scp of 8 MB up")
            must(cli("scp", C + ":/tmp/big", path + ".back"), "and down")
        finally:
            os.environ.pop("CLOONIX_REQUIRE_TLS", None)
        with open(path + ".back", "rb") as f:
            if f.read() != blob:
                raise Fail("8 MB up and down, tls %s: other bytes"
                           % (env or "not asked"))
        went = by_proxymous() - before
        if not least <= went <= most:
            raise Fail("8 MB up, tls %s: %d bytes by proxymous, %d to %d "
                       "wanted" % (env or "not asked", went, least, most))
    print("      8 MB by the socket of the net, then in tls by its port")


def t_home():
    os.chdir(TMP)
    with open("homely", "w") as f:
        f.write("home")
    must(cli("scp", "homely", C + ":"), "scp homely %s:" % C)
    must(cli("scp", "homely", C + ":homely2"), "scp homely %s:homely2" % C)
    if ssh(C, "cat homely homely2 && mkdir homedir && mv homely homedir") \
       != "homehome":
        raise Fail("scp to %s: and %s:homely2 is not in its home" % (C, C))
    os.mkdir("from_home")
    must(cli("scp", C + ":homely2", "from_home"), "scp %s:homely2" % C)
    must(cli("scp", "-r", C + ":homedir", "from_home"), "scp -r %s:homedir"
         % C)
    for name in ("homely2", "homedir/homely"):
        with open(os.path.join("from_home", name)) as f:
            if f.read() != "home":
                raise Fail("scp %s:%s: not its bytes" % (C, name))
    print("      a path with no / in front: from the home of the guest")


def t_wrong():
    os.chdir(TMP)
    with open("12:30.log", "w") as f:
        f.write("late")
    must(cli("scp", "./12:30.log", C + ":/tmp/t"), "scp ./12:30.log")
    if ssh(C, "cat /tmp/t") != "late":
        raise Fail("scp ./12:30.log did not carry the file")
    here = set(os.listdir("."))
    for case in (
            (2, "./a:b for a name with a colon", "12:30.log", C + ":/tmp/"),
            (2, "files <vm> <vm>", C + ":/etc/passwd", C + ":/tmp/h"),
            (2, "one of the two paths must be", "empty", "copy"),
            (2, "scp wants a source and a destination", C + ":/etc/passwd"),
            (2, "is a directory, add -r", "the dir", C + ":/tmp"),
            (2, "is not a directory", "-r", "empty", C + ":/tmp"),
            (2, "No such file or directory", "no_such", C + ":/tmp"),
            (255, "No such file or directory", "empty", C + ":/no/such/f"),
            (255, "no such directory", "empty", C + ":/no_such/"),
            (1, "/etc is a directory", C + ":/etc", "copy"),
            (1, "/no_such: No such file or directory", C + ":/no_such",
             "copy"),
            (1, "/no_such: No such file or directory", "-r", C + ":/no_such",
             "."),
            (2, "must be an existing directory", "-r", C + ":/etc", "copy"),
            (2, "No such file or directory", C + ":/etc/passwd",
             "no/such/f"),
            (2, "no machine of that name in the net", "empty", "tisubNo:/")):
        refused(case[0], case[1], "scp", *case[2:])
    more = set(os.listdir(".")) - here
    if more:
        raise Fail("files left here by a scp refused: %s" % sorted(more))


def t_full():
    big = os.path.join(TMP, "big")
    with open(big, "wb") as f:
        f.write(os.urandom(3000000))
    mark = ti.syslog_mark()
    refused(255, "write failed: No space left on device", "scp", big,
            C + ":/dev/full")
    kerr(mark, "scp to a full disk of the guest",
         "guest %s: cloonix-cxp-srv: WARNING put write failed: No space" % C,
         timeout=15)
    must(cli("scp", big, C + ":/tmp/big"), "scp after one with no space left")
    refused(2, "No space left on device", "scp", C + ":/tmp/big",
            "/dev/full")
    must(cli("scp", C + ":/tmp/big", big + ".back"),
         "scp after one with no space left here")
    if open(big, "rb").read() != open(big + ".back", "rb").read():
        raise Fail("3 MB up and down after the failures differ")


def t_deleted():
    """each client at work in the guest, seen so, when it is deleted"""
    must(cli("plug", C, "eth0", L), "plug")
    s = Sniff(C, 0, "")
    if not s.ready():
        raise Fail("sniff %s: %s" % (C, s.err))
    jobs = {}
    for what, args, out in (
            ("a ssh", ("ssh", C, "echo here; sleep 1000"), subprocess.PIPE),
            ("a scp up", ("scp", "/dev/zero", C + ":/dev/null"),
             subprocess.DEVNULL),
            ("a scp down", ("scp", C + ":/dev/zero", "/dev/null"),
             subprocess.DEVNULL)):
        show("cloonix cli %s %s &" % (NET, " ".join(args)))
        jobs[what] = subprocess.Popen(CLOONIX + ["cli", NET] + list(args),
                                      stdout=out, stderr=subprocess.PIPE,
                                      stdin=subprocess.DEVNULL, text=True)
    conf, = client_modules("client")
    ip, port, passwd = conf.resolve(NET, conf.load_config()[0])
    if os.path.exists(CXP):
        # a toy has it inside, for no program of this host
        jobs["the C client"] = subprocess.Popen(
            [CXP, "%s:%s" % (ip, port), "-", C, "sleep 1000"],
            env=dict(os.environ, CLOONIX_PASSWD=passwd), text=True,
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE)
    try:
        if jobs["a ssh"].stdout.readline() != "here\n":
            raise Fail("the ssh did not begin")
        end = time.time() + 20
        # one server for each, and the one that counts them
        while int(ssh(C, "pgrep -c cloonix-cxp-srv", check=False,
                      quiet=True)) < len(jobs) + 1:
            if time.time() > end:
                raise Fail("the copies did not begin: %s"
                           % ssh(C, "ps ax | grep cxp", check=False))
            time.sleep(0.2)
        delete(C)
        for what, p in jobs.items():
            try:
                p.wait(30)
            except subprocess.TimeoutExpired:
                raise Fail("%s still there 30 s after the del of its guest"
                           % what)
            said = p.stderr.read().strip()
            if p.returncode == 0 or "Traceback" in said or "broke" in said:
                raise Fail("%s, its guest deleted: exit %d: %s"
                           % (what, p.returncode, said))
        if s.proc.wait(30) != 1 or "the cloonix server ended the capture" \
                not in s.proc.stderr.read():
            raise Fail("a sniff, its guest deleted: exit %d"
                       % s.proc.returncode)
    finally:
        for p in list(jobs.values()) + [s.proc]:
            p.kill()
    add_cnt(C)
    wait_answer(C)
    print("      a ssh, a scp up, a scp down and a sniff ended by the del")


def sub_ssh_scp():
    global TMP
    TMP = tempfile.mkdtemp(prefix="tisub_scp_")
    clean(C)
    try:
        add_cnt(C)
        wait_answer(C)
        steps(t_ssh, t_script, t_names, t_kinds, t_ways, t_home, t_wrong, t_full, t_deleted)
        delete(C)
    finally:
        os.chdir("/")
        clean(C)
        shutil.rmtree(TMP, ignore_errors=True)


if __name__ == "__main__":
    run("ssh with a command, scp", sub_ssh_scp)
