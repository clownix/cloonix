# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix check: what this machine gives a net, a line for each thing, and
under a line that is not ok the command that repairs it, ready to paste. It
changes nothing and asks for no right.

  ok   as it must be
  ko   an item, or the net itself, does not work without it
  --   wanted by some uses only, said in the line
"""
import ctypes
import os
import re
import socket
import sys

import cloonix_get as GET

LINUX = sys.platform.startswith("linux")
if LINUX:
    import grp
DEVICES = (("/dev/kvm", None), ("/dev/vhost-net", "vhost_net"),
           ("/dev/net/tun", "tun"))
# what systemd takes in a container, the room under which an image does not fit
INOTIFY_EACH, INOTIFY_GOOD = 5, 1024
BULK_GB, SHM_MB = 3, 256
CLONE_NEWUSER, CLONE_NEWNET = 0x10000000, 0x40000000


class Host:
    """This machine, asked by the checks; a test gives another."""

    def read(self, path):
        try:
            with open(path) as f:
                return f.read()
        except (OSError, UnicodeDecodeError):
            return None

    def exists(self, path):
        return os.path.exists(path)

    def rw(self, path):
        return os.access(path, os.R_OK | os.W_OK)

    def stat(self, path):
        try:
            return os.stat(path)
        except OSError:
            return None

    def vfs(self, path):
        try:
            return os.statvfs(path)
        except OSError:
            return None

    def listdir(self, path):
        try:
            return sorted(os.listdir(path))
        except OSError:
            return []

    def groups(self):
        return set(os.getgroups()) | {os.getgid(), os.getegid()}

    def group_name(self, gid):
        try:
            return grp.getgrgid(gid).gr_name
        except KeyError:
            return ""

    def user(self):
        return os.environ.get("USER") or str(os.getuid())

    def release(self):
        return os.uname().release

    def bound(self, ip, port):
        """1 when a program listens there, 0 when not, None when the address
        is not of this machine."""
        with socket.socket() as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                s.bind((ip, port))
            except OSError as err:
                return 1 if err.errno == 98 else None
        return 0

    def userns(self):
        """'' when a user namespace can be made and used, else why not."""
        r, w = os.pipe()
        pid = os.fork()
        if pid == 0:
            said = b""
            try:
                libc = ctypes.CDLL(None, use_errno=True)
                for flag in (CLONE_NEWUSER, CLONE_NEWNET):
                    if libc.unshare(flag):
                        said = os.strerror(ctypes.get_errno()).encode()
                        break
            finally:
                os.write(w, said)
                os._exit(0)
        os.close(w)
        with os.fdopen(r) as f:
            said = f.read()
        os.waitpid(pid, 0)
        return said


def number(h, path):
    try:
        return int((h.read(path) or "").split()[0])
    except (IndexError, ValueError):
        return None


def module_there(h, name):
    """Loaded, built in or to be loaded by the kernel; None when unknown."""
    if h.exists("/sys/module/" + name):
        return True
    known = False
    for f in ("modules.builtin", "modules.dep"):
        text = h.read("/lib/modules/%s/%s" % (h.release(), f))
        if text is not None:
            known = True
            if re.search(r"/%s\.ko" % name.replace("_", "[-_]"), text):
                return True
    return False if known else None


# the directory of the toy this client is of, set up or not
TOP = os.path.dirname(GET.HERE)


def is_toy(h):
    # its template until setup.sh, what is made of it after
    return any(h.exists(os.path.join(TOP, "config", "box.cnf" + end))
               for end in ("", ".template"))


def no_kvm(h):
    """True in a toy that has containers alone."""
    return is_toy(h) and not h.exists(os.path.join(
        TOP, "rootfs/cloonix/cloonfs/bin/cloonix-kvm"))


def check_cpu(h):
    cpu = h.read("/proc/cpuinfo") or ""
    flag = re.search(r"\b(vmx|svm)\b", cpu)
    if h.exists("/dev/kvm") or no_kvm(h) or not re.search(
            r"^flags\s*:", cpu, re.M):
        return
    if not flag:
        yield ("ko", "processor", "no vmx nor svm: hardware virtualisation is "
               "off in the bios, or this machine is a guest that was not given "
               "it; no kvm item, the containers work", ())


def check_devices(h):
    cpu = h.read("/proc/cpuinfo") or ""
    for path, module in DEVICES[2 * no_kvm(h):]:
        if not h.exists(path):
            if path == "/dev/kvm":
                if not re.search(r"\b(vmx|svm)\b", cpu):
                    continue
                module = "kvm_amd" if re.search(r"\bsvm\b", cpu) \
                    else "kvm_intel"
            yield ("ko", path, "not there, the %s need it" % (
                "kvm, the nat and the a2b" if module == "tun" else "kvm"),
                   ("sudo modprobe %s" % module,))
        elif not h.rw(path):
            # the group of the device lasts, from the next session on; the acl
            # is for now
            st = h.stat(path)
            group = h.group_name(st.st_gid) if st and \
                st.st_mode & 0o060 == 0o060 else ""
            cmds = ["sudo setfacl -m u:%s:rw %s" % (h.user(), path)]
            if group and group != "root":
                cmds.append("sudo usermod -a -G %s %s" % (group, h.user()))
            yield ("ko", path, "not readable and writable by %s%s"
                   % (h.user(), ": the first command for now, the second from "
                      "your next session on" if len(cmds) > 1 else ""),
                   tuple(cmds))
        else:
            yield ("ok", path, "", ())


def check_kernel(h, root):
    """The image of a container is an idmapped mount under an overlay, but in
    a toy."""
    has = re.match(r"(\d+)\.?(\d*)", h.release())
    if root and has and (int(has[1]), int(has[2] or 0)) < (5, 19):
        yield ("--", "linux " + h.release(), "the containers want 5.19 or "
               "later, unless the distribution has added it to this one; the "
               "kvm and the toy do without", ())


def check_userns(h, root):
    """root makes those of the containers of an install, a user those of a
    toy."""
    why = h.userns()
    if not why:
        yield ("ok", "user namespaces", "", ())
        return
    cmds = []
    for name, bad, good in (
            ("user.max_user_namespaces", 0, 15000),
            ("kernel.unprivileged_userns_clone", 0, 1),
            ("kernel.apparmor_restrict_unprivileged_userns", 1, 0)):
        if number(h, "/proc/sys/" + name.replace(".", "/")) == bad:
            cmds.append("sudo sysctl -w %s=%d" % (name, good))
    if root and number(h, "/proc/sys/user/max_user_namespaces") != 0:
        yield ("--", "user namespaces", "refused to a user (%s): the toy is made "
               "in one" % why, tuple(cmds))
    else:
        yield ("ko", "user namespaces", "refused to a user (%s): the containers "
               "and the toy are made in one" % why, tuple(cmds))


def check_modules(h):
    for name in ("bridge", "veth"):
        if module_there(h, name) is False:
            yield ("ko", "module " + name, "not in this kernel, the lans are "
                   "made of it", ())
        else:
            yield ("ok", "module " + name, "", ())
    if h.exists("/sys/module/mac80211_hwsim"):
        yield ("ok", "module mac80211_hwsim", "", ())
    else:
        yield ("--", "module mac80211_hwsim", "not loaded: no wlan for the "
               "containers" + ("" if no_kvm(h) else
                               ", those of the kvm need nothing here"),
               ("sudo modprobe mac80211_hwsim radios=0",)
               if module_there(h, "mac80211_hwsim") is not False else ())


def check_limits(h):
    nb = number(h, "/proc/sys/fs/inotify/max_user_instances")
    if nb is not None and nb < INOTIFY_GOOD:
        yield ("--", "inotify", "%d instances for each user: some %d containers "
               "with systemd, the next ones die at birth"
               % (nb, max(nb // INOTIFY_EACH - 1, 0)),
               ("sudo sysctl -w fs.inotify.max_user_instances=8192",))
    elif nb is not None:
        yield ("ok", "inotify", "%d instances for each user" % nb, ())
    text = h.read("/proc/sys/net/ipv4/ping_group_range")
    if text:
        low, high = (int(x) for x in text.split()[:2])
        if any(low <= g <= high for g in h.groups()):
            yield ("ok", "ping sockets", "", ())
        else:
            yield ("--", "ping sockets", "not for %s: through a nat the guests "
                   "ping nothing but the nat" % h.user(),
                   ('sudo sysctl -w net.ipv4.ping_group_range="0 2147483647"',))
    if not h.exists("/dev/log"):
        yield ("--", "syslog", "no /dev/log: the warnings and errors of cloonix "
               "are lost", ())


def check_install(h, root):
    if not root:
        toy = GET.toy()
        yield ("ok", "the server", "this toy itself, the net %s: %s start"
               % toy[:2], ()) if toy else (
                   "--", "the server", "this toy itself, not set up yet",
                   ("%s/bin/cloonix try" % TOP,)) if is_toy(h) else (
                   "--", "the server", "not installed here: this client "
                   "reaches the nets of other machines", ())
        return
    path = os.path.join(root, "bin", "cloonix-suid-power")
    st = h.stat(path)
    if not st:
        yield ("ko", "cloonix-suid-power", "%s is not there: install cloonix "
               "again" % path, ())
        return
    if st.st_uid or not st.st_mode & 0o4000:
        yield ("ko", "cloonix-suid-power", "not setuid root, no net can start",
               ("sudo chown root %s" % path, "sudo chmod 4755 %s" % path))
    else:
        vfs = h.vfs(path)
        if vfs and vfs.f_flag & os.ST_NOSUID:
            yield ("ko", "cloonix-suid-power", "on a filesystem mounted nosuid, "
                   "no net can start: remount it with suid", ())
        else:
            yield ("ok", "cloonix-suid-power", "", ())


def check_places(h, root):
    if not root and not GET.toy():
        return
    work, bulk = "/var/lib/cloonix", GET.BULK
    if not h.exists(bulk):
        yield ("ko", bulk, "not there: the images go in it",
               ("mkdir -p %s" % bulk,) if GET.toy() else
               ("sudo mkdir -p -m 1777 %s" % work,
                "sudo mkdir -m 1777 %s" % bulk))
    elif not h.rw(bulk):
        yield ("ko", bulk, "not writable by %s: no image can be fetched"
               % h.user(), ("sudo chmod 1777 %s" % bulk,))
    else:
        found = [n for n in h.listdir(bulk) if not n.startswith(".") and
                 (n.endswith((".qcow2", ".tar.gz")) or
                  h.exists(os.path.join(bulk, n, "bin")))]
        if found:
            yield ("ok", bulk, "%d image(s): %s%s"
                   % (len(found), " ".join(found[:4]),
                      " ..." if len(found) > 4 else ""), ())
        elif no_kvm(h):
            yield ("ok", bulk, "no image, none is needed: the machines are "
                   "made of the files of the toy", ())
        else:
            yield ("--", bulk, "no image in it: the first for the containers, "
                   "the second for the kvm",
                   ("cloonix get trixie", "cloonix get trixie.qcow2"))
        vfs = h.vfs(bulk)
        free = vfs.f_bavail * vfs.f_frsize if vfs else None
        if free is not None and free < BULK_GB << 30:
            yield ("--", "room in bulk", "%.1f GB left: a guest writes there "
                   "what it changes" % (free / (1 << 30)), ())
    vfs = h.vfs("/dev/shm")
    if vfs and vfs.f_bavail * vfs.f_frsize < SHM_MB << 20:
        yield ("ko", "/dev/shm", "%d MB left: the sockets and the logs of a net "
               "are there" % (vfs.f_bavail * vfs.f_frsize >> 20), ())


def check_ports(h, nets, answers):
    """The ports of the nets of the config that are of this machine: free, or
    of a cloonix that answers."""
    free, up = [], []
    for name in sorted(nets):
        e = nets[name]
        for key in ("cloonix_port", "cloonix_web"):
            port = str(e.get(key) or "")
            if not port.isdigit():
                continue
            state = h.bound(e.get("cloonix_ip", ""), int(port))
            if state is None:
                break
            if not state:
                free.append(name)
            elif answers(name):
                up.append(name)
            else:
                yield ("ko", "port %s" % port, "taken by another program: the "
                       "net %s cannot start" % name,
                       ("sudo ss -ltnp 'sport = :%s'" % port,))
    free = sorted(set(free) - set(up))
    if free or up:
        yield ("ok", "ports", "; ".join(
            x for x in ("up: " + " ".join(sorted(set(up))) if up else "",
                        "free: " + " ".join(free) if free else "") if x), ())


def checks(h, root, nets, answers):
    # a toy is the same beside an installed cloonix; what stops all comes first
    if is_toy(h):
        root = None
    for part in (check_kernel(h, root), check_userns(h, root), check_cpu(h),
                 check_devices(h), check_modules(h), check_limits(h),
                 check_install(h, root), check_places(h, root),
                 check_ports(h, nets, answers)):
        yield from part


def run(root, nets, answers):
    if not LINUX:
        print("ok   this machine runs the client only: a net runs on linux")
        return 0
    bad = some = 0
    for state, what, said, cmds in checks(Host(), root, nets, answers):
        print(("%-4s %-24s %s" % (state, what, said)).rstrip())
        for c in cmds:
            print(c)
        bad += state == "ko"
        some += state == "--"
    print()
    print("%s%s" % ("%d to repair" % bad if bad else "nothing to repair",
                    ", %d wanted by some uses only" % some if some else ""))
    return 1 if bad else 0
