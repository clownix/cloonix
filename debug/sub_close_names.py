#!/usr/bin/env python3
"""sub_close_names - a net whose name begins that of another, or goes on with a
_1, both on this machine, their containers of the same names. The config of
this machine is copied, three nets are added to it. Skipped in a toy.

  start      the net of the short name started while the two others run
  apart      a container pc1 in each, then the del all of the short one: those
             of the two others still answer
  stop       the short one stopped, the two others still answer, take one more
             container, and end whole
"""
import os
import shutil
import subprocess
import tempfile
from sublib import *

SHORT, OTHERS = "tisubcn", ("tisubcn2", "tisubcn_1")
SERVER = "/usr/libexec/cloonix/cloonfs/bin/cloonix-main-server"
BLOCK = """
CLOONIX_NET: %s {
  cloonix_ip       127.0.0.1
  cloonix_port     %d
  cloonix_passwd   tisubcnpass
  c2c_udp_ip       127.0.0.1
  c2c_udp_port_low %d
}
"""


def on(cfg, *args):
    """cloonix with that config: its exit and what it says"""
    show("cloonix --cfg %s %s" % (cfg, " ".join(args)))
    r = subprocess.run(CLOONIX + ["--cfg", cfg] + list(args), text=True,
                       capture_output=True, stdin=subprocess.DEVNULL)
    return r.returncode, (r.stdout + r.stderr).strip()


def done(cfg, *args):
    rc, out = on(cfg, *args)
    if rc:
        raise Fail("cloonix %s: exit %d\n%s" % (" ".join(args), rc,
                                                out[-600:]))
    return out


def start(cfg, net):
    show("%s %s %s" % (SERVER, cfg, net))
    r = subprocess.run([SERVER, cfg, net], capture_output=True, text=True,
                       stdin=subprocess.DEVNULL)
    if r.returncode:
        raise Fail("%s does not start: exit %d\n%s" % (
            net, r.returncode, (r.stdout + r.stderr).strip()[-400:]))


def alive(cfg, when):
    for net in OTHERS:
        if "TI42" not in done(cfg, "cli", net, "ssh", "pc1",
                              "echo TI$((6*7))"):
            raise Fail("pc1 of %s does not answer %s" % (net, when))


def sub_close_names():
    if TOY:
        raise Skip("a toy is one net, started by its own command")
    need_bulk()
    with tempfile.TemporaryDirectory() as where:
        cfg = os.path.join(where, "cloonix.cfg")
        shutil.copy(os.path.join(os.path.dirname(SERVER),
                                 "../etc/cloonix.cfg"), cfg)
        with open(cfg, "a") as fd:
            for i, net in enumerate((SHORT,) + OTHERS):
                fd.write(BLOCK % (net, host_port_free(), 61100 + 100 * i))
        try:
            for net in OTHERS + (SHORT,):
                start(cfg, net)
            for net in OTHERS + (SHORT,):
                done(cfg, "cli", net, "add", "cnt", "pc1", CNT_ROOTFS)
            done(cfg, "cli", SHORT, "del", "all")
            alive(cfg, "after the del all of " + SHORT)
            done(cfg, "stop", SHORT)
            alive(cfg, "after the stop of " + SHORT)
            for net in OTHERS:
                done(cfg, "cli", net, "add", "cnt", "pc2", CNT_ROOTFS)
        finally:
            for net in (SHORT,) + OTHERS:
                on(cfg, "stop", net)
                # the commands of its last run, kept for its user
                last = "/var/lib/cloonix/%s.last" % net
                if os.path.exists(last):
                    os.remove(last)
        left = [n for d in ("/run/netns", "/var/lib/cloonix", "/dev/shm",
                            "/sys/fs/cgroup") for n in os.listdir(d)
                if SHORT in n]
        if left:
            raise Fail("left once the three are stopped: %s" % left)


if __name__ == "__main__":
    run("close_names", sub_close_names)
