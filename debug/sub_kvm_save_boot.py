#!/usr/bin/env python3
"""sub_kvm_save_boot - save writes a qcow2 that boots: a marker written before
the save is read back from a kvm started on the saved file (an absolute path
is accepted as rootfs). The kvm goes on meanwhile: a link=down and a link=up
are done during the save, and a save whose kvm is deleted is answered.
"""
import os
import subprocess
import time
from sublib import *

K, K2 = "tisubS", "tisubS2"
PATH, SEEN = shared_file("tisub_saved_%s.qcow2" % NET)
NAMED = "tisub_named.qcow2"


def save_bg():
    ti.show("cloonix cli %s save %s %s &" % (NET, K, SEEN))
    return subprocess.Popen(ti.CLOONIX + ["--wait", "600", "cli", NET,
                                          "save", K, SEEN],
                            stdin=subprocess.DEVNULL, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def sub_kvm_save_boot():
    need_kvm()
    clean(K, K2)
    if os.path.exists(PATH):
        os.unlink(PATH)
    try:
        kvm(K)
        ssh(K, "head -c 200000000 /dev/urandom > /root/tisub_big; "
               "echo saved > /root/tisub_marker; sync")
        t0 = time.time()
        bg = save_bg()
        for state in ("down", "up"):
            must(cli("cnf", K, "eth0", "link=%s" % state),
                 "link=%s during the save" % state)
        linked = time.time() - t0
        out = bg.communicate(timeout=600)[0]
        if bg.returncode:
            raise Fail("save: %s" % out.strip())
        if not os.path.exists(PATH):
            raise Fail("save answered ok and %s does not exist" % PATH)
        print("      %d MB saved in %.1fs, link=down and link=up done %.1fs "
              "after it was asked" % (os.path.getsize(PATH) >> 20,
                                      time.time() - t0, linked))
        kept = PATH + ".kept"
        os.rename(PATH, kept)
        bg = save_bg()
        delete(K)
        try:
            out = bg.communicate(timeout=60)[0].strip()
        except subprocess.TimeoutExpired:
            bg.kill()
            raise Fail("the save of a deleted kvm is not answered in 60s")
        print("      a save cut by the delete of its kvm: %s"
              % (out.splitlines()[-1].strip() if out else "ok, it was over"))
        os.rename(kept, PATH)
        kvm(K2, rootfs=SEEN)
        got = ssh(K2, "cat /root/tisub_marker").strip()
        if got != "saved":
            raise Fail("the saved qcow2 boots but the marker is %r" % got)
        must(cli("save", K2, NAMED, ack=120), "save %s %s" % (K2, NAMED))
        if not os.path.exists(os.path.join(BULK, NAMED)):
            raise Fail("save %s %s: it is not in %s" % (K2, NAMED, BULK))
        r = cli("save", K2, "here/x.qcow2")
        if r.returncode != 1 or "begins with /" not in r.stdout + r.stderr:
            raise Fail("save to here/x.qcow2: rc %d %s"
                       % (r.returncode, (r.stdout + r.stderr).strip()))
        print("      a name with no / is in bulk, a path not whole refused")
        delete(K2)
    finally:
        clean(K, K2)
        for path in (PATH, PATH + ".kept", os.path.join(BULK, NAMED)):
            if os.path.exists(path):
                os.unlink(path)


if __name__ == "__main__":
    run("save then boot the saved qcow2", sub_kvm_save_boot)
