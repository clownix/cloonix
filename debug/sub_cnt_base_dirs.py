#!/usr/bin/env python3
"""sub_cnt_base_dirs - a container has the directories of a normal system,
whatever its root: /root, the home of root, mode 700; /var/log; /var/tmp,
mode 1777; /var/run, a directory or a link to one. On the cnt image, in a
toy run self_rootfs, a root with no /root and an empty tmpfs on /var, both
completed by cloonixsbininit.
"""
from sublib import *

C = "tisubBase"
# what is checked, the command, what it must print
CHECKS = (("/root, mode 700", "stat -c %a /root", "700"),
          ("/var/log", "test -d /var/log && echo yes", "yes"),
          ("/var/tmp, mode 1777", "stat -c %a /var/tmp", "1777"),
          ("/var/run", "test -d /var/run/ && echo yes", "yes"))


def check(rootfs):
    clean(C)
    add_cnt(C, "s", rootfs=rootfs)
    wait_answer(C)
    bad = []
    for what, cmd, want in CHECKS:
        got = ssh(C, cmd + " 2>&1", check=False).strip()
        if got != want:
            bad.append("%s: %s gave '%s'" % (what, cmd, got))
    if bad:
        raise Fail("%s:\n  %s" % (rootfs, "\n  ".join(bad)))
    print("      %-12s %s" % (rootfs, ", ".join(w for w, _, _ in CHECKS)))
    delete(C)


def sub_cnt_base_dirs():
    try:
        check(CNT_ROOTFS)
    finally:
        clean(C)


if __name__ == "__main__":
    run("container base directories", sub_cnt_base_dirs)
