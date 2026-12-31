#!/usr/bin/env python3
"""sub_docker_image - an image of docker from the registry to its container,
with no docker. The registry is this test (oci_lab.py), the image a base of
a few programs taken out of the usual one, with no ip, and a layer over it.

  get    add cnt <name> docker:<registry>/lab/tisub_dk fetches it and starts
         it: the bulk has it, its program says who it is, its variables, its
         directory, the owners of its files, in /var/log/cloonix_start.log
  ip     an address is given by the words of every other guest, though the
         image has no ip; a ping passes from the usual image
  add    startup_env= wins over the variables of the image; with
         CLOONIX_START=0 its program is not started
  script get start=<script>: that script runs in place of the program, as
         root, with the variables of the image; get init=<script>: it is the
         first program of the container, and the agent answers
  owner  the same tree given to root, as a sudo tar leaves one: its container
         reads it, writes in it, the image as it was; --persistent writes in
         the image, in a toy it is refused with what to do
"""
import http.server
import os
import tempfile
from sublib import *
import oci_lab as reg

C, D, E, L = "tisubDkC", "tisubDkD", "tisubDkE", "tisubDkL"
IMAGE, OWN = "tisub_dk", "tisub_dk_own"
PARTS = ("/usr/bin/sleep /usr/bin/cat /usr/bin/id /usr/bin/ls "
         "/usr/bin/mkdir /usr/bin/mv /usr/bin/ln /usr/bin/chmod "
         "/usr/bin/stat /usr/bin/uname")
ENTRY = b"""#!/bin/sh
echo "id $(id -u):$(id -g) in $PWD, HOME $HOME"
echo "MSG=$MSG OTHER=$OTHER args $*"
echo "to its log" > /dev/stdout
echo mine > /srv/data/written && echo "wrote $(cat /srv/data/written)"
exec sleep 100000
"""
CONF = {"config": {
    "Entrypoint": ["/entry.sh"], "Cmd": ["one", "two words"], "User": "web",
    "WorkingDir": "/srv/data", "ExposedPorts": {"8080/tcp": {}},
    "Env": ["PATH=/usr/bin", "MSG=of the image", "OTHER=o"]}}


def base_layer():
    """The programs of PARTS, a shell and their libraries, from a running
    guest."""
    sh = "dash" if has(C, "dash") else "bash"
    ssh(C, "for f in %s /usr/bin/%s; do echo $f; ldd $f | "
           "grep -o '/[^ ]*'; done | sort -u > /tmp/l; "
           "tar -C / -chzf /tmp/b.tgz -T /tmp/l 2>/dev/null; true"
        % (PARTS, sh), quiet=True)
    with tempfile.TemporaryDirectory(prefix="tisub_dk_") as top:
        here = os.path.join(top, "b.tgz")
        must(cli("scp", C + ":/tmp/b.tgz", here), "scp of the programs")
        with open(here, "rb") as f:
            raw = reg.gzip.decompress(f.read())
    more = reg.layer(
        reg.link("bin", "usr/bin"),
        reg.link("usr/bin/sh", sh), ("etc/", None, {}),
        ("etc/passwd", reg.PASSWD, {}), ("etc/group", reg.GROUP, {}))
    return raw, more


def started(name, word):
    """What its program said, once it has said word, or ended."""
    text = [""]

    def seen():
        text[0] = ssh(name, "cat /var/log/cloonix_start.log", check=False,
                      quiet=True)
        return word in text[0] or "ended" in text[0]
    until(seen, 20)
    return text[0]


def t_get(at):
    must(cli("add", "cnt", D, "eth=1", "docker:%s/lab/%s" % (at, IMAGE),
             ack=120), "add cnt %s of docker:" % D)
    wait_answer(D)
    if IMAGE + ".tar.gz" not in os.listdir(BULK):
        raise Fail("%s.tar.gz is not in %s" % (IMAGE, BULK))
    want = ("id 101:102 in /srv/data, HOME /srv\n"
            "MSG=of the image OTHER=o args one two words\n"
            "to its log\nwrote mine\n")
    got = started(D, "wrote")
    if got != want:
        raise Fail("cloonix_start.log: %r, wanted %r" % (got, want))
    got = ssh(D, "stat -c '%u:%g %a' /srv/data /entry.sh")
    if got != "101:102 750\n0:0 755\n":
        raise Fail("the owners: %r" % got)


def t_ip():
    must(cli("plug", C, "eth0", L), "plug " + C)
    must(cli("plug", D, "eth0", L), "plug " + D)
    ssh(C, "ip addr add 10.67.0.1/24 dev eth0 && ip link set eth0 up")
    ssh(D, "ip addr add 10.67.0.2/24 dev eth0 && ip link set eth0 up")
    ssh(C, "ping -c 3 -i 0.2 -W 5 10.67.0.2")
    got = ssh(D, "ip -br addr show eth0")
    if "10.67.0.2/24" not in got or "UP" not in got:
        raise Fail("ip -br addr show eth0 of %s: %r" % (D, got))


def t_add():
    must(cli("add", "cnt", E, "eth=1", IMAGE, "startup_env=MSG=mine"),
         "add cnt " + E)
    wait_answer(E)
    got = started(E, "MSG")
    if "MSG=mine OTHER=o" not in got:
        raise Fail("startup_env= over the image: %r" % got)
    delete(E)
    must(cli("add", "cnt", E, "eth=1", IMAGE, "startup_env=CLOONIX_START=0"),
         "add cnt " + E)
    wait_answer(E)
    got = ssh(E, "cat /var/log/cloonix_start.log")
    if "not started" not in got or "MSG" in got:
        raise Fail("CLOONIX_START=0: %r" % got)


def t_script(at):
    delete(E)
    for key, text, seen in (
            ("start", "echo mine $MSG $(id -u) $$; exec sleep 100000",
             "cat /var/log/cloonix_start.log"),
            ("init", "echo mine $MSG $(id -u) $$ > /said; exec sleep 100000",
             "cat /said; cat /proc/1/comm")):
        name = IMAGE + "_" + key
        with tempfile.TemporaryDirectory(prefix="tisub_dk_") as top:
            path = os.path.join(top, "mine.sh")
            with open(path, "w") as f:
                f.write("#!/bin/sh\n%s\n" % text)
            line = ["get", "docker:%s/lab/%s" % (at, IMAGE), "name=" + name,
                    "%s=%s" % (key, path)]
            show("cloonix " + " ".join(line))
            r = subprocess.run(CLOONIX + line, capture_output=True, text=True)
            must(r, "cloonix get %s=" % key)
        must(cli("add", "cnt", E, "eth=1", name), "add cnt " + E)
        wait_answer(E)
        if "cloonix_no_systemd" in ssh(E, "ls /run", quiet=True) and \
                key == "init":
            print("      no cgroup in this toy, init= is not played")
            delete(E)
            return
        got = [""]

        def said():
            got[0] = ssh(E, seen, check=False, quiet=True)
            return "mine" in got[0]
        until(said, 20)
        words = got[0].split()
        if words[:4] != ["mine", "of", "the", "image"] or words[4] != "0" or \
                (key == "init" and words[5:7] != ["1", "sleep"]):
            raise Fail("%s=: %r" % (key, got[0]))
        delete(E)


def t_owner():
    """The tree of another user, as a sudo tar leaves it: root of the host."""
    if not sudo_ok():
        raise Skip("no passwordless sudo to give an image to root")
    own = os.path.join(BULK, OWN)
    must(sudo("cp", "-a", os.path.join(BULK, IMAGE + "_targz"), own), "cp")
    must(sudo("sh", "-c", "cd %s && mkdir etc/part && echo here > etc/part/f "
              "&& ln -s part/f etc/link && echo secret > etc/closed && chown "
              "-Rh 0:0 . && chmod 600 etc/closed" % own), "an image of root")
    clean(E)
    must(cli("add", "cnt", E, "eth=1", OWN), "add cnt of an image of root")
    wait_answer(E)
    got = ssh(E, "cat /etc/link; echo new > /etc/link && cat /etc/part/f; "
                 "mkdir /etc/made && ls -d /etc/made; stat -c '%u %a' "
                 "/etc/closed; cat /etc/closed; true")
    # a toy, one user of the host, cannot read what is closed to him
    want = "here\nnew\n/etc/made\n0 600\n" + ("" if TOY else "secret\n")
    if got != want:
        raise Fail("in a container of an image of root: %r, wanted %r"
                   % (got, want))
    with open(os.path.join(own, "etc/part/f")) as f:
        if f.read() != "here\n":
            raise Fail("the image itself was written")
    clean(E)
    r = cli("add", "cnt", E, "eth=1", "--persistent", OWN)
    said = r.stdout + r.stderr
    if TOY:
        if r.returncode == 0 or "owned by another user" not in said:
            raise Fail("--persistent on an image of root in a toy: exit %d %s"
                       % (r.returncode, said.strip()))
        return
    must(r, "add cnt --persistent of an image of root")
    wait_answer(E)
    ssh(E, "echo kept > /etc/link")
    clean(E)
    with open(os.path.join(own, "etc/part/f")) as f:
        if f.read() != "kept\n":
            raise Fail("--persistent on an image of root kept nothing")


def forget():
    own = os.path.join(BULK, OWN)
    if os.path.isdir(own):
        sudo("rm", "-rf", "--one-file-system", own)
    for name in os.listdir(BULK):
        if name.startswith((IMAGE, ".get_docker")):
            path = os.path.join(BULK, name)
            shutil.rmtree(path, ignore_errors=True) if os.path.isdir(path) \
                else os.unlink(path)


def sub_docker_image():
    clean(C, D, E)
    forget()
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), reg.Lab)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        add_cnt(C)
        base, more = base_layer()
        web = reg.image(CONF, base, more, reg.layer(
            ("entry.sh", ENTRY, {"mode": 0o755}), ("srv/", None, {}),
            ("srv/data/", None, {"uid": 101, "gid": 102, "mode": 0o750})))
        reg.MANIFESTS["lab/%s/manifests/latest" % IMAGE] = web
        at = "127.0.0.1:%d" % srv.server_port
        steps(("get", lambda: t_get(at)), ("ip", t_ip), ("add", t_add),
              ("script", lambda: t_script(at)), ("owner", t_owner))
    finally:
        srv.shutdown()
        clean(C, D, E)
        forget()


if __name__ == "__main__":
    run("an image of docker, with no docker", sub_docker_image)
