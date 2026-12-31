#!/usr/bin/env python3
"""check_host_check - cloonix check on machines that are not this one: each
thing missing in its turn gives its line, ko or --, and the command that
repairs it, with no space before it; a sound machine gives none. Offline, run
by check_tree.sh."""
import os
import sys
from types import SimpleNamespace as NS

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "cloonix"))
sys.dont_write_bytecode = True
import cloonix_check as cc                                     # noqa: E402

ROOT = "/usr/libexec/cloonix/cloonfs"
SUID = ROOT + "/bin/cloonix-suid-power"
BULK = "/var/lib/cloonix/bulk"
NETS = {"nemo": {"cloonix_ip": "127.0.0.1", "cloonix_port": "45211",
                 "cloonix_web": "4444"},
        "far": {"cloonix_ip": "10.0.0.9", "cloonix_port": "45211"}}


class Fake(cc.Host):
    def __init__(self, **kw):
        self.files = {
            "/proc/cpuinfo": "flags\t\t: fpu vmx sse\n",
            "/proc/sys/fs/inotify/max_user_instances": "8192\n",
            "/proc/sys/net/ipv4/ping_group_range": "0\t2147483647\n",
            "/lib/modules/9/modules.dep": "kernel/net/bridge/bridge.ko.xz:\n"
                                          "kernel/drivers/net/veth.ko.xz:\n",
            "/dev/kvm": "", "/dev/vhost-net": "", "/dev/net/tun": "",
            "/dev/log": "", BULK: "", "/sys/module/mac80211_hwsim": "",
        }
        self.locked, self.suid, self.nosuid = set(), 0o4755, 0
        self.free, self.busy, self.why = 100 << 30, set(), ""
        self.images, self.linux = ["trixie.qcow2"], "9"
        drop = kw.pop("drop", ())
        self.files.update(kw.pop("files", {}))
        for p in drop:
            del self.files[p]
        self.__dict__.update(kw)

    def read(self, path):
        return self.files.get(path)

    def exists(self, path):
        return path in self.files

    def rw(self, path):
        return path not in self.locked

    def stat(self, path):
        if path == SUID:
            return NS(st_uid=0, st_mode=self.suid) if self.suid else None
        return NS(st_gid=992, st_mode=0o660)

    def vfs(self, path):
        return NS(f_flag=self.nosuid, f_bavail=self.free, f_frsize=1)

    def listdir(self, path):
        return self.images

    def groups(self):
        return {1000}

    def group_name(self, gid):
        return "kvm"

    def user(self):
        return "joe"

    def release(self):
        return self.linux

    def bound(self, ip, port):
        return None if ip != "127.0.0.1" else int(port in self.busy)

    def userns(self):
        return self.why


INOTIFY = "/proc/sys/fs/inotify/max_user_instances"
AA = "/proc/sys/kernel/apparmor_restrict_unprivileged_userns"
# the machine, the line it must give, a word of its command
CASES = (
    ({}, None, None),
    ({"linux": "5.15.0-130-generic"}, "-- linux 5.15.0-130-generic", None),
    ({"linux": "5.19.17"}, None, None),
    ({"drop": ["/dev/kvm"]}, "ko /dev/kvm", "modprobe kvm_intel"),
    ({"drop": ["/dev/kvm"], "files": {"/proc/cpuinfo": "flags\t: fpu svm\n"}},
     "ko /dev/kvm", "modprobe kvm_amd"),
    ({"drop": ["/dev/kvm"], "files": {"/proc/cpuinfo": "flags\t: fpu\n"}},
     "ko processor", None),
    ({"drop": ["/dev/vhost-net"]}, "ko /dev/vhost-net", "modprobe vhost_net"),
    ({"locked": {"/dev/kvm"}}, "ko /dev/kvm", "setfacl -m u:joe:rw /dev/kvm"),
    ({"locked": {"/dev/kvm"}}, "ko /dev/kvm", "usermod -a -G kvm joe"),
    ({"why": "Operation not permitted", "files": {AA: "1\n"}},
     "-- user namespaces", "kernel.apparmor_restrict_unprivileged_userns=0"),
    ({"why": "No space left on device",
      "files": {"/proc/sys/user/max_user_namespaces": "0\n"}},
     "ko user namespaces", "user.max_user_namespaces=15000"),
    ({"files": {"/lib/modules/9/modules.dep": "x/veth.ko:\n"}},
     "ko module bridge", None),
    ({"drop": ["/sys/module/mac80211_hwsim"], "files": {
        "/lib/modules/9/modules.dep": "a/bridge.ko: b/veth.ko: c/mac80211_"
                                      "hwsim.ko:\n"}},
     "-- module mac80211_hwsim", "modprobe mac80211_hwsim"),
    ({"files": {INOTIFY: "128\n"}}, "-- inotify", "max_user_instances=8192"),
    ({"files": {"/proc/sys/net/ipv4/ping_group_range": "1 0\n"}},
     "-- ping sockets", "ping_group_range"),
    ({"drop": ["/dev/log"]}, "-- syslog", None),
    ({"suid": 0o755}, "ko cloonix-suid-power", "chmod 4755"),
    ({"suid": 0}, "ko cloonix-suid-power", None),
    ({"nosuid": os.ST_NOSUID}, "ko cloonix-suid-power", None),
    ({"drop": [BULK]}, "ko " + BULK, "mkdir -m 1777 " + BULK),
    ({"locked": {BULK}}, "ko " + BULK, "chmod 1777 " + BULK),
    ({"images": []}, "-- " + BULK, None),
    ({"free": 1 << 30}, "-- room in bulk", None),
    ({"free": 1 << 20}, "ko /dev/shm", None),
    ({"busy": {4444}}, "ko port 4444", "sport = :4444"),
)


def main():
    bad = 0
    for kw, want, word in CASES:
        got = list(cc.checks(Fake(**kw), ROOT, NETS, lambda n: None))
        lines = {"%s %s" % (st, what): cmds for st, what, _, cmds in got
                 if st != "ok"}
        cmds = [c for cs in lines.values() for c in cs]
        fault = ""
        if want is None and lines:
            fault = "a sound machine: %s" % sorted(lines)
        elif want is not None and want not in lines:
            fault = "no line %r in %s" % (want, sorted(lines))
        elif word and not any(word in c for c in lines[want]):
            fault = "%r not in its commands %s" % (word, lines[want])
        elif any(c != c.strip() for c in cmds):
            fault = "a space before a command: %s" % cmds
        if fault:
            bad += 1
            print("check_host_check: %s: %s" % (kw, fault))
    up = [said for st, what, said, _ in
          cc.checks(Fake(busy={45211, 4444}), ROOT, NETS, lambda n: "102")
          if what == "ports"]
    if up != ["up: nemo"]:
        bad += 1
        print("check_host_check: a net that answers: %s" % up)
    # a toy with no cloonix-kvm: nothing of a kvm, no image wanted; before its
    # setup.sh, what to type
    machine = Fake(images=[])
    machine.exists = lambda path, there=machine.exists: there(path) and \
        path != "/dev/kvm" or path.endswith("box.cnf.template")
    for toy, want in ((("nemo", "/toy/nemocmd", BULK), []), (None, [
            "-- the server %s/bin/cloonix try" % cc.TOP])):
        cc.GET.toy, was = lambda: toy, cc.GET.toy
        got = [" ".join((st, what) + cmds) for st, what, _, cmds in cc.checks(
            machine, None, NETS, lambda n: None) if st != "ok" or
            "kvm" in what]
        cc.GET.toy = was
        if got != want:
            bad += 1
            print("check_host_check: a toy of containers alone: %s" % got)
    # a toy beside an installed cloonix, the namespaces closed by ubuntu and
    # /dev/kvm too: what stops the toy first, and to repair
    machine = Fake(why="Permission denied", files={AA: "1\n"},
                   locked={"/dev/kvm"})
    machine.exists = lambda path, there=machine.exists: there(path) or \
        path.endswith(("box.cnf.template", "cloonix-kvm"))
    cc.GET.toy, was = lambda: ("nemo", "/toy/nemocmd", BULK), cc.GET.toy
    first = next(x for x in cc.checks(machine, ROOT, NETS, lambda n: None)
                 if x[0] != "ok")
    cc.GET.toy = was
    if first[:2] != ("ko", "user namespaces"):
        bad += 1
        print("check_host_check: a toy on a closed ubuntu: %s" % (first,))
    print("check_host_check: %d machines, %d not as wanted" % (len(CASES) + 4,
                                                               bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
