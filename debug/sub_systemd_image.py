#!/usr/bin/env python3
"""sub_systemd_image - the systemd container image (TESTITALL_SYSTEMD, default
trixie_systemd) started with startup_env=CLOONIX_WITH_SYSTEMD=1, the
opt-in cloonixsbininit reads: pid 1 is systemd, the system reaches running
or degraded (no kernel config, debug or tracing mount among the failed
units, masked by cloonixsbininit), ssh and scp work in it, a service can
be started, and del leaves nothing; without the opt-in pid 1 stays
cloonixsbininit on the same image. Skipped when the image is not in bulk.
"""
import os
import subprocess
import tempfile
import time
from sublib import *

C = "tisubSd"
IMG = os.environ.get("TESTITALL_SYSTEMD", "trixie_systemd")


def sub_systemd_image():
    need_bulk()
    clean(C)
    if not in_bulk(IMG, images()):
        print("      (%s not in dump images: not checked)" % IMG)
        return
    tmp = tempfile.mkdtemp(prefix="testitall_")
    try:
        add_cnt(C, "s", rootfs=IMG)
        wait_answer(C)
        comm = ssh(C, "cat /proc/1/comm").strip()
        if comm != "cloonixsbininit":
            raise Fail("pid 1 of %s without the opt-in is %s" % (IMG, comm))
        delete(C)
        add_cnt(C, "s", ("startup_env=CLOONIX_WITH_SYSTEMD=1",),
                rootfs=IMG)
        wait_answer(C)
        # the name systemd gives itself, then its bus, come some
        # moments after its start
        for _ in range(40):
            comm = ssh(C, "cat /proc/1/comm").strip()
            why = ssh(C, "cat /run/cloonix_no_systemd 2>/dev/null; true"
                      ).strip()
            if comm == "systemd" or why:
                break
            time.sleep(0.5)
        if comm == "cloonixsbininit" and why:
            # a toy with no cgroup of its own: the starter fell back, saying so
            print("      (%s)" % why)
            delete(C)
            return
        if comm != "systemd":
            raise Fail("pid 1 of %s with the opt-in is %s" % (IMG, comm))
        for _ in range(40):
            state = ssh(C, "systemctl is-system-running --wait; true",
                        timeout=180).strip()
            if state:
                break
            time.sleep(0.5)
        if state not in ("running", "degraded"):
            raise Fail("systemd is %r in %s:\n%s"
                       % (state, IMG, ssh(C, "systemctl --failed --no-pager")))
        failed = ""
        if state == "degraded":
            # the units that make it so, named in the run
            units = [l.split()[0] for l in ssh(
                C, "systemctl --failed --no-legend --plain --no-pager; true"
            ).splitlines() if l.strip()]
            failed = ": %s failed" % ", ".join(units) if units else ""
            kernel = [u for u in units if u.startswith("sys-kernel-")]
            if kernel:
                raise Fail("%s failed in %s: cloonixsbininit masks them in a "
                           "user namespace" % (", ".join(kernel), IMG))
        print("      systemd is %s%s" % (state, failed))
        ssh(C, "systemctl is-active rsyslog || systemctl start rsyslog")
        if ssh(C, "systemctl is-active rsyslog; true").strip() != "active":
            raise Fail("rsyslog is not active in %s" % IMG)
        src = os.path.join(tmp, "put.txt")
        open(src, "w").write("systemd image\n")
        must(cli("scp", src, "%s:/tmp/" % C), "scp")
        if ssh(C, "cat /tmp/put.txt").strip() != "systemd image":
            raise Fail("scp into the systemd image lost the file")
        delete(C)
        r = subprocess.run(["pgrep", "-af", "cloonix-box.*/%s/" % C],
                           capture_output=True, text=True)
        if r.stdout.strip():
            raise Fail("a box left for %s:\n%s" % (C, r.stdout))
    finally:
        clean(C)
        subprocess.run(["rm", "-rf", tmp])


if __name__ == "__main__":
    run("systemd image", sub_systemd_image)
