#!/usr/bin/env python3
"""sub_guest_kerr - a warning inside a guest reaches the syslog of the net.
A put the guest cannot write makes its cloonix-cxp-srv warn: in a cnt the
line is a KERR of the guest's own syslog, and in a cnt and a kvm alike it
reaches the syslog of the net through cloonix-agent as

    KERR: <net> guest <name>: cloonix-cxp-srv: WARNING put <path>: ...

The two agents do not take the same way to the host (unix socket, virtio
port), so both are tried.
"""
import subprocess
import testitall as ti
from sublib import *

C, K = "tisubKc", "tisubKk"
BAD = "/tisub_nosuch_dir/kerr"


def refused_put(name):
    """The put refused, and its warning in the syslog of the net."""
    mark = ti.syslog_mark()
    show("cloonix cli %s scp /etc/hostname %s:%s" % (NET, name, BAD))
    r = subprocess.run(CLOONIX + ["cli", NET, "scp", "/etc/hostname",
                                  "%s:%s" % (name, BAD)],
                       capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=120)
    if r.returncode == 0:
        raise Fail("scp to %s:%s, in a directory that does not exist, was "
                   "reported ok" % (name, BAD))
    want = ("guest %s: cloonix-cxp-srv: WARNING put %s" % (name, BAD)).encode()
    found = lambda: [l for l in ti.syslog_after(mark).splitlines()
                     if want in l and b"KERR: " in l]
    if not until(found, 15):
        raise Fail("%s: no \"%s\" in %s 15 s after the refused put (the "
                   "client said: %s)" % (name, want.decode(), ti.SYSLOG,
                   (r.stderr + r.stdout).strip()))
    print("      %s" % found()[-1].decode("utf-8", "replace")[-160:])


def sub_guest_kerr():
    clean(C, K)
    try:
        add_cnt(C, "s")
        wait_answer(C)
        if not until(lambda: "yes" in ssh(C, "test -S /dev/log && echo yes",
                                         check=False), 30):
            raise Fail("%s: no /dev/log after 30 s, rsyslogd is not up" % C)
        refused_put(C)
        local = "cloonix-cxp-srv: KERR: WARNING put %s" % BAD
        if not until(lambda: local in ssh(C, "cat /var/log/syslog",
                                          check=False), 15):
            raise Fail("%s: no \"%s\" in its own /var/log/syslog:\n%s"
                       % (C, local, ssh(C, "tail -n 5 /var/log/syslog",
                                        check=False)))
        print("      %s: the same line in its own syslog" % C)
        delete(C)
        if no_kvm("the same from a kvm"):
            return
        kvm(K)
        refused_put(K)
        delete(K)
    finally:
        clean(C, K)


if __name__ == "__main__":
    run("a guest warning in the syslog of the net", sub_guest_kerr)
