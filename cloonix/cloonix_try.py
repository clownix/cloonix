# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix_try.py - cloonix try [<net>]: from the installation to a first
network that works. The net started when it is not, the image fetched after a
question when bulk has it not, a lab made and its tests played, the canvas
opened when there is a desktop. A toy of one subject has no lab: its first demo
is played. A net that holds something else is left as it is."""
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import time

LAB, IMAGE = "two_sites", "trixie"


def yes(question):
    """A yes typed in a terminal; nobody to ask is a no."""
    if not (sys.stdin.isatty() and sys.stdout.isatty()):
        return False
    try:
        return input(question + " [Y/n] ").strip().lower() in ("", "y", "yes",
                                                               "o", "oui")
    except EOFError:
        return False


def owner(net):
    """Who runs this net on this machine, None when nobody."""
    try:
        return os.stat("/dev/shm/cloonix_" + net).st_uid
    except OSError:
        return None


def is_free(net, entry):
    """The two ports of a net are to be taken, its sockets not of another."""
    if owner(net) not in (None, os.getuid()):
        return False
    for key in ("cloonix_port", "cloonix_web"):
        with socket.socket() as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                s.bind(("", int(entry.get(key) or 0)))
            except (OSError, ValueError):
                return False
    return True


def local(cl, nets):
    """The nets of this machine in the config, nemo first."""
    return [n for n in sorted(nets, key=lambda n: n != "nemo")
            if cl.of_this_machine(nets[n].get("cloonix_ip", ""))]


def one_more(cl, top, name, nets):
    """A net more in the config of a toy, its ports free."""
    path = os.path.join(top, "rootfs/cloonix/cloonfs/etc/cloonix.cfg")
    for i in range(1, 50):
        entry = {"cloonix_ip": "127.0.0.1", "cloonix_port": str(45220 + i),
                 "cloonix_passwd": name + "clown",
                 "cloonix_web": str(4520 + i), "c2c_udp_ip": "127.0.0.1",
                 "c2c_udp_port_low": str(10713 + 100 * i)}
        if is_free(name, entry):
            break
    with open(path, encoding="utf-8") as f:
        text = f.read()
    at = text.rindex('"""')
    with open(path, "w", encoding="utf-8") as f:
        f.write("%sCLOONIX_NET: %s {\n%s}\n\n%s" % (text[:at], name, "".join(
            "  %-16s %s\n" % one for one in entry.items()), text[at:]))
    nets[name] = entry


def set_up(cl, top, net, nets):
    """The ./setup.sh of a toy where nobody typed it, for the net named, else
    the first one that nobody has on this machine; a name the config has not
    is a net more."""
    if not net:
        net = next((n for n in local(cl, nets) if is_free(n, nets[n])),
                   "of_" + re.sub("[^a-z0-9]", "", os.environ.get(
                       "USER", "").lower())[:12])
        if net != "nemo":
            print("nemo is taken on this machine, this toy is the net " + net)
    if net not in nets:
        if cl.near(net, nets) or not re.match("[a-z][a-z0-9_]{1,15}$", net):
            raise SystemExit(cl.fault("%s is no name for a net of this toy%s"
                                      % (net, cl.near(net, nets)), "those of "
                                      "its config: " + " ".join(sorted(nets))))
        one_more(cl, top, net, nets)
    print("./setup.sh %s" % net, flush=True)
    r = subprocess.run(["sh", "setup.sh", net], cwd=top, text=True,
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    if r.returncode:
        raise SystemExit(r.stdout)
    why = re.search("onto 0 only, because (.*)", r.stdout)
    if why:
        print("This toy has one user id only: %s.\nThe demos whose daemons "
              "want more say so. For them: repair that, then extract the toy "
              "again\nin another directory. All else works." % why[1])


def the_net(cl, nets, asked, toy):
    """The net named, that of the toy, one that this user runs here, else the
    first that nobody runs."""
    if asked or toy:
        net = asked or toy[0]
        if net not in nets or toy and net != toy[0]:
            raise SystemExit(cl.fault("%s is not a net of this %s" % (
                net, "toy" if toy else "cloonix"), "those there are: %s"
                % (toy[0] if toy else " ".join(sorted(nets)))))
        return net
    here = local(cl, nets)
    if not here:
        raise SystemExit(cl.fault("no net of the config is of this machine"))
    net = next((n for n in here if owner(n) == os.getuid() and
                cl.probe_net(nets[n], 1.0)[0]), None)
    if not net:
        net = next((n for n in here if is_free(n, nets[n])), here[0])
        if owner(net) not in (None, os.getuid()):
            raise SystemExit(cl.fault(
                "every net of this machine is taken: " + " ".join(here),
                "one more for you is a block more in cloonix.cfg, Add a net "
                "in\nhttps://clownix.net/build-user/doc/configure.html"))
        if net != here[0]:
            print("%s is taken on this machine, yours is %s" % (here[0], net))
    return net


def image_there(cl, get, toy):
    """The words that choose the image: none for that in bulk, fetched after a
    yes; a toy without it has its own files; None when there is no image."""
    bulk = get.BULK
    if get.in_bulk(IMAGE, bulk):
        return []
    if toy:
        print("No image is there yet: the machines are made of the files of "
              "the toy.")
        return ["--image=self_rootfs"]
    size = ""
    try:
        url, _ = get.find(*get.names_of(IMAGE))
        with get.ask(url) as r:
            size = ", %s from %s" % (get.size_text(get.total_of(r, 0)), url)
    except (get.Refused, OSError, ValueError) as err:
        cl.fault("the image %s is not in %s, and the site does not give it"
                 % (IMAGE, bulk), getattr(err, "reason", err),
                 ("cloonix get %s" % IMAGE,))
        return None
    if yes("The machines are made of the image %s, once for all%s.\nFetch it "
           "in %s?" % (IMAGE, size, bulk)):
        return None if get.run([IMAGE]) else []
    cl.fault("the image %s is wanted%s" % (IMAGE, size), "",
             ("cloonix get %s" % IMAGE, "cloonix try"))
    return None


def client(cl, *words):
    """A line of cloonix, shown, then done; its exit."""
    print("cloonix " + cl.spoken(words), flush=True)
    return subprocess.run(cl.own_client() + list(words),
                          stdin=subprocess.DEVNULL)


def other_things(cl, entry, apply, demos):
    """The names a net holds, those of the lab left out."""
    ours = set()
    if not demos:
        with open(os.path.join(apply.LABS, LAB, "lab.yml"),
                  encoding="utf-8") as f:
            ours = set(re.findall(r"^    (\w+):", f.read(), re.M))
    door = cl.Doorways(entry["cloonix_ip"], int(entry["cloonix_port"]),
                       entry["cloonix_passwd"], 15)
    try:
        return sorted({w[5] for w in cl.commands_now(door)
                       if w[3:4] == ["add"]} - ours)
    finally:
        door.close()


def canvas_answers(net, port):
    """True when what answers on the port is the canvas of this net; it comes
    just after its server."""
    ctx = ssl.create_default_context()
    ctx.check_hostname, ctx.verify_mode = False, ssl.CERT_NONE
    end = time.monotonic() + 3
    while time.monotonic() < end:
        try:
            with ctx.wrap_socket(socket.create_connection(
                    ("127.0.0.1", int(port)), 1)) as s:
                s.sendall(b"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
                if ('realm="cloonix %s"' % net).encode() in s.recv(4096):
                    return True
        except (OSError, ValueError):
            pass
        time.sleep(0.1)
    return False


def run(cl, nets, words):
    if len(words) > 1:
        return cl.fault("try takes a net, or nothing", "", ("cloonix try",))
    cl.toy_set_up("".join(words), nets)
    get = cl.needed("cloonix_get", "try")
    toy = get.toy()
    if not toy and not cl.find_cloonfs():
        return cl.do_start(["nemo"], nets)
    net = the_net(cl, nets, "".join(words), toy)
    apply, demo = (cl.needed(n, "try") for n in ("cloonix_apply",
                                                 "cloonix_demo"))
    demos = [] if LAB in apply.labs() else demo.demo_course()
    image = [] if demos else image_there(cl, get, toy)
    if image is None:
        return cl.EXIT_LOCAL
    if not cl.probe_net(nets[net], 2)[0] and (
            client(cl, "start", net).returncode or
            not cl.probe_net(nets[net], 5)[0]):
        client(cl, "check")
        return cl.fault("the net %s has not started, why is above, with the "
                        "repair of each ko" % net, code=cl.EXIT_REFUSED)
    more = other_things(cl, nets[net], apply, demos)
    code = 0
    if more:
        print("%s holds a network already, left as it is: %s\nfor the first "
              "one here, after cloonix cli %s del all:\ncloonix try" % (
                  net, " ".join(more[:8]), net))
    elif demos:
        print("%s: %s" % demos[0], flush=True)
        code = client(cl, "cli", net, "demo", demos[0][0]).returncode
    else:
        code = client(cl, "cli", net, "apply", LAB, "--test",
                      *image).returncode
    port = nets[net].get("cloonix_web", "4444")
    # typed through an ssh: the address the browser of that side can reach
    far = os.environ.get("SSH_CONNECTION", "").split()[2:3]
    web = "https://%s:%s" % (far[0] if far and "." in far[0]
                             else "127.0.0.1", port)
    there = canvas_answers(net, port)
    print("\nThe canvas: %s   user %s   password %s" % (
        web, net, nets[net]["cloonix_passwd"]))
    print("The browser warns once of its certificate: accept it." if there else
          "It waits for its port: another program has %s, stop it. Which one:\n"
          "sudo ss -ltnp 'sport = :%s'" % (port, port))
    if demos or not (more or code):
        print("\nThen type:%s" % ("\nexport PATH=%s:$PATH" % cl.HERE if toy
                                  and shutil.which("cloonix") is None else ""))
        for one, what in [
                ("cli %s demo " + d[0], d[1]) for d in demos[1:4]] + [
                ("cli %s demo", "the list of its demos"),
                ("cli %s dump topo", "the machines and the lans of the last"),
                ("stop %s", "the end, nothing is left")] if demos else [
                    ("get " + IMAGE, "a Debian, for the labs, the demos "
                     "and your machines")] * bool(image) + [
                ("cli %s why pc1 srv", "the road of a ping, cable by cable"),
                ("cli %s ssh pc1", "a shell in pc1, exit leaves it"),
                ("learn", "networks to repair, one after the other"),
                # no bridge command in a toy without an image
                (" ".join(["cli %s apply", "satellite" if image else
                           "spanning_tree", *image, "--only --test"]),
                 "another lab in its place, all in the Demo button"),
                ("stop %s", "the end, nothing is left")]:
            print("cloonix %-52s # %s" % (one.replace("%s", net), what))
    opener = shutil.which("xdg-open") or shutil.which("open")
    screen = os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
    if there and sys.stdout.isatty() and opener and (
            screen or sys.platform == "darwin"):
        # the password that all know needs no typing; another shows in no ps
        if nets[net]["cloonix_passwd"] == net + "clown":
            web = web.replace("//", "//%s:%sclown@" % (net, net))
        subprocess.Popen([opener, web], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         start_new_session=True)
    return code
