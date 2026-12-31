#!/usr/bin/env python3
"""sub_cnt_syslog - the syslog of a container works: rsyslogd runs, /dev/log
is its socket, a line given to logger lands in /var/log/syslog, and rsyslogd
reported no error at its start. On the cnt image, in a toy run
self_rootfs, whose /var is an empty tmpfs that cloonixsbininit fills:
/var/spool/rsyslog, the work directory of its rsyslog.conf, is what this
guards.
"""
import os
from sublib import *

C = "tisubSyslog"


def check(rootfs):
    clean(C)
    add_cnt(C, "s", rootfs=rootfs)
    wait_answer(C)
    if not until(lambda: "yes" in ssh(C, "test -S /dev/log && echo yes",
                                     check=False), 30):
        raise Fail("%s: no /dev/log after 30 s, rsyslogd is not up:\n%s"
                   % (rootfs, ssh(C, "ps -e; tail -n 5 /cloonixmnt/tmp/"
                                     "cloonix_sbin_init.log /tmp/"
                                     "cloonix_sbin_init.log", check=False)))
    mark = "tisub-syslog-%d" % os.getpid()
    ssh(C, "logger -t tisubSyslog %s" % mark, check=False)
    if not until(lambda: mark in ssh(C, "cat /var/log/syslog", check=False),
                 15):
        raise Fail("%s: the line of logger never reached /var/log/syslog:\n%s"
                   % (rootfs, ssh(C, "tail -n 5 /var/log/syslog", check=False)))
    bad = ssh(C, "grep -E 'rsyslogd.*(error|can not|cannot|could not)' "
                 "/var/log/syslog", check=False).strip()
    if bad:
        raise Fail("%s: rsyslogd reported at its start:\n%s" % (rootfs, bad))
    print("      %-12s rsyslogd up, /dev/log, the line of logger in "
          "/var/log/syslog, no error" % rootfs)
    delete(C)


def sub_cnt_syslog():
    try:
        check(CNT_ROOTFS)
    finally:
        clean(C)


if __name__ == "__main__":
    run("container syslog", sub_cnt_syslog)
