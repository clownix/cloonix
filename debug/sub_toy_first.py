#!/usr/bin/env python3
"""sub_toy_first - the first minutes of a beginner with a toy, on a net of its
own: ~/cloonix-toy.tar.xz extracted, skipped without it.

  spaces    a space in its path: refused with the line that moves it
  closed    the user namespaces closed, by apparmor as ubuntu does, by their
            number elsewhere: cloonix try says the line that opens them
  try       cloonix try from another directory, with no ./setup.sh typed, the
            name one that the config has not: the net made, the first network,
            its tests, the canvas; start again says it runs, stop needs no net
  moved     the directory moved after its setup: the next start sets it to its
            new place
  ports     the port of its canvas held by another program: started, said, the
            canvas there once it is free; that of its doors held: not started,
            said
  sudo      a sudo typed by habit: done as the user behind it
  images    extracted by somebody with no cloonix installed: the lines of the
            README, the image fetched by the first add into ~/cloonix_bulk,
            from ~/cloonix_site, laid out as the site; skipped without it
  learn     cloonix learn, the net not started: the first exercise made of the
            files of the toy, repaired, the next one told
  taken     a second toy, while nemo runs: a name near one of its config
            refused, nothing set; with no name, it takes the first net that is
            free, says it, and its first network holds
  names     two nets asked to setup.sh: refused, nothing set; a user of a
            windows domain, DOM\\jdoe: its toy finds what starts it
  alike     two toys that run, the name of one the start of the other's: its
            stop leaves the other
"""
import contextlib
from sublib import *
from sub_net_stop import held, port_free

TARXZ = os.path.expanduser("~/cloonix-toy.tar.xz")
TOP = os.path.expanduser("~/tisub_toy_first")
SITE = os.path.expanduser("~/cloonix_site")
OWN_BULK = os.path.expanduser("~/cloonix_bulk")
AT = [""]
Z = "tisub_own"


def toy(*words, before=(), rc=0, has=()):
    """A command of the toy: its exit, the words it says."""
    line = list(before) + [os.path.join(AT[0], words[0])] + list(words[1:])
    show(" ".join(line))
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("CLOONIX", "TESTITALL"))}
    env["CLOONIX_DOWNLOADS"] = "file://" + SITE
    r = subprocess.run(line, cwd="/", env=env, text=True, timeout=300,
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    if (r.returncode != 0) != (rc != 0) or \
            [w for w in has if w not in r.stdout]:
        raise Fail("exit %d and %s wanted, exit %d:\n%s" % (
            rc, list(has), r.returncode, r.stdout[-1500:]))


def port_of(key):
    with open(os.path.join(AT[0], "rootfs/cloonix/cloonfs/etc/cloonix.cfg")) as f:
        return re.search(r"NET: %s \{[^}]*\b%s +(\d+)" % (Z, key),
                         f.read()).group(1)


def moved_to(name):
    to = os.path.join(TOP, name)
    os.makedirs(os.path.dirname(to), exist_ok=True)
    os.rename(AT[0], to)
    AT[0] = to


def gone():
    toy("bin/cloonix", "stop", has=["nothing of it is left"])


def t_spaces():
    moved_to("a place/toy")
    toy("bin/cloonix", "try", Z, rc=2, has=["no space", 'mv "%s"' % AT[0]])


def t_try():
    moved_to("first")
    toy("bin/cloonix", "try", Z, has=["2 of 2 hold", "The browser warns once"])
    toy(Z + "cmd", "start", has=[Z + " runs already"])
    toy("bin/cloonix", "start", has=[Z + " runs already"])
    gone()


def t_closed():
    if not sudo_ok():
        raise Skip("no sudo without a password")
    moved_to("closed")
    for name, closed in (("kernel.apparmor_restrict_unprivileged_userns", "1"),
                         ("user.max_user_namespaces", "0")):
        path = "/proc/sys/" + name.replace(".", "/")
        if not os.path.exists(path):
            continue
        with open(path) as f:
            old = f.read().strip()
        try:
            sudo("sysctl", "-w", "%s=%s" % (name, closed))
            with open(path) as f:
                if f.read().strip() != closed:
                    raise Skip("%s cannot be changed here" % name)
            toy("bin/cloonix", "try", Z, rc=1, has=["sudo sysctl -w " + name])
        finally:
            sudo("sysctl", "-w", "%s=%s" % (name, old))


def t_moved():
    moved_to("second/place")
    toy(Z + "cmd", "start", has=["it is now set to " + AT[0]])
    toy("bin/cloonix", "cli", Z, "add", "cnt", "c1", "eth=1", "self_rootfs")
    toy("bin/cloonix", "cli", Z, "ssh", "c1", "echo in the box",
        has=["in the box"])
    gone()


def t_ports():
    with held(port_of("cloonix_web")):
        toy("bin/cloonix", "start", has=["WARNING no web gui until the port"])
    toy("bin/cloonix", "try", has=["The browser warns once"])
    gone()
    with held(port_of("cloonix_port")):
        toy(Z + "cmd", "start", rc=1, has=["another program has the port"])


def t_sudo():
    if not sudo_ok():
        raise Skip("no sudo without a password")
    toy(Z + "cmd", "start", before=["sudo", "-n"], has=["no sudo for a toy"])
    gone()


def t_images():
    if not os.path.exists(SITE):
        raise Skip("no %s" % SITE)
    if os.path.exists(OWN_BULK) or not sudo_ok():
        raise Skip("%s is there, or no sudo without a password" % OWN_BULK)
    was = AT[0]
    os.mkdir(TOP + "/new")
    subprocess.run(["tar", "xf", TARXZ, "-C", TOP + "/new"], check=True)
    AT[0] = TOP + "/new/cloonix-toy"
    sudo("mount", "-t", "tmpfs", "-o", "mode=700", "tmpfs", BULK)
    try:
        toy("bin/cloonix", "start", Z)
        toy("bin/cloonix", "cli", Z, "add", "cnt", "pc1", "eth=1", "trixie",
            has=["cloonix get trixie"])
        toy("bin/cloonix", "cli", Z, "add", "cnt", "pc2", "eth=1", "trixie")
        for k in "12":
            toy("bin/cloonix", "cli", Z, "plug", "pc" + k, "eth0", "lan1")
            toy("bin/cloonix", "cli", Z, "cnf", "pc" + k, "eth0",
                "ip=10.0.0.%s/24" % k)
        toy("bin/cloonix", "cli", Z, "ssh", "pc1", "ping", "-c", "3",
            "10.0.0.2", has=[" 0% packet loss"])
        gone()
    finally:
        for cmd in glob.glob(AT[0] + "/*cmd"):
            subprocess.run([cmd, "stop"], stdout=subprocess.DEVNULL)
        sudo("umount", BULK)
        gone_from(OWN_BULK)
        AT[0] = was


def t_learn():
    os.environ["XDG_STATE_HOME"] = TOP + "/state"
    toy("bin/cloonix", "learn", has=["fix_old_name", "Then, or for a hint"])
    toy("bin/cloonix", "cli", Z, "ssh", "pc1",
        "sed -i s/10.0.1.30/10.0.1.40/ /etc/hosts")
    toy("bin/cloonix", "learn", has=["Bravo, fix_old_name is repaired"])
    gone()


@contextlib.contextmanager
def another(place):
    """one more toy, not set, that toy() speaks to meanwhile"""
    was = AT[0]
    os.mkdir(os.path.join(TOP, place))
    subprocess.run(["tar", "xf", TARXZ, "-C", os.path.join(TOP, place)],
                   check=True)
    AT[0] = os.path.join(TOP, place, "cloonix-toy")
    try:
        yield
    finally:
        for cmd in glob.glob(AT[0] + "/*cmd"):
            subprocess.run([cmd, "stop"], stdout=subprocess.DEVNULL)
        AT[0] = was


def t_taken():
    if port_free(int(cfg_value("nemo", "cloonix_port"))):
        raise Skip("nemo does not run")
    with another("again"):
        toy("bin/cloonix", "try", "nemmo", rc=2,
            has=["nemmo is no name for a net of this toy, nemo meant?"])
        toy("bin/cloonix", "try", has=[
            "nemo is taken on this machine, this toy is the net ",
            "2 of 2 hold"])
        gone()


def t_names():
    with another("names"):
        toy("setup.sh", "nemo", "mito", rc=1, has=["one net for a toy"])
        if glob.glob(AT[0] + "/*cmd"):
            raise Fail("setup.sh nemo mito has set the toy")
        there = os.path.join(TOP, "bin")
        os.mkdir(there)
        with open(there + "/id", "w") as f:
            f.write("#!/bin/sh\n[ \"$1\" = -un ] && echo 'DOM\\jdoe' || "
                    "exec %s \"$@\"\n" % shutil.which("id"))
        os.chmod(there + "/id", 0o755)
        toy("setup.sh", before=("env", "PATH=%s:%s" % (there, os.environ[
            "PATH"])), has=["THE WEB GUI of nemo"])
        if not port_free(int(cfg_value("nemo", "cloonix_port"))):
            toy("nemocmd", "stop", has=["not of this toy: left as it is"])
            if port_free(int(cfg_value("nemo", "cloonix_port"))) or \
                    not os.path.exists("/dev/shm/cloonix_nemo"):
                raise Fail("the stop of a toy never started ended the net "
                           "nemo of another")
        with open(AT[0] + "/config/box.cnf") as f:
            init = re.search(r"^arg (/cloonix/cloonix-init-.*)$", f.read(),
                             re.M).group(1)
        if not os.path.exists(AT[0] + "/rootfs" + init):
            raise Fail("the toy of DOM\\jdoe starts %s, which is not in it"
                       % init)


def t_alike():
    toy(Z + "cmd", "start")
    with another("alike"):
        toy("bin/cloonix", "try", Z[:-1], has=["2 of 2 hold"])
        toy(Z[:-1] + "cmd", "stop", has=["nothing of it is left"])
    toy("bin/cloonix", "cli", Z, "dump", "topo", has=["net " + Z])
    gone()


def stopped():
    if os.path.exists(os.path.join(AT[0], Z + "cmd")):
        subprocess.run([os.path.join(AT[0], Z + "cmd"), "stop"],
                       stdout=subprocess.DEVNULL)


def sub_toy_first():
    if not os.path.exists(TARXZ):
        raise Skip("no %s" % TARXZ)
    erased()
    os.mkdir(TOP)
    show("tar xf %s" % TARXZ)
    subprocess.run(["tar", "xf", TARXZ, "-C", TOP], check=True)
    AT[0] = os.path.join(TOP, "cloonix-toy")
    try:
        steps(t_spaces, t_closed, t_try, t_moved, t_ports, t_sudo, t_learn,
              t_taken, t_names, t_alike, t_images, mend=stopped)
    finally:
        stopped()
        erased()


def gone_from(top):
    """What an inner container wrote belongs to subuids: erased by one that
    has them."""
    if os.path.exists(top) and subprocess.run(
            ["unshare", "--map-root-user", "--map-auto", "rm", "-rf", top],
            stderr=subprocess.DEVNULL).returncode:
        shutil.rmtree(top)


def erased():
    gone_from(TOP)


if __name__ == "__main__":
    run("the first minutes with a toy", sub_toy_first)
