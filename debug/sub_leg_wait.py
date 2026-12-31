#!/usr/bin/env python3
"""sub_leg_wait - a leg into a guest whose agent does not answer waits for
it: an ssh to a container right after its add goes through, no wait_answer
before it, its agent alive at the first ping it was sent, its exec server
started before that agent; an ssh to a name of no guest is refused at once;
once the agent of the container is stopped and the server sees it silent, an ssh is
refused after the 12 s of the wait, KO_ping_to_agent, with a KERR of
doorways.
"""
import subprocess
import time
from sublib import *

C = "tisubLwc"
# stopped, not killed: the keep-alive of the container starts no other
FREEZE = ("(sleep 2; for p in /proc/[0-9]*; do "
          "[ \"$(cat $p/comm 2>/dev/null)\" = cloonix-agent ] && "
          "kill -STOP ${p#/proc/}; done) </dev/null >/dev/null 2>&1 &")


# stopped for 2 s, then on again
PAUSE = ("(sleep 1; for p in /proc/[0-9]*; do "
         "[ \"$(cat $p/comm 2>/dev/null)\" = cloonix-agent ] && "
         "a=${p#/proc/}; done; kill -STOP $a; sleep 2; kill -CONT $a) "
         "</dev/null >/dev/null 2>&1 &")


def next_session():
    """A session ended and the next one begun while the agent is late: it
    finds both at once, the second on the fd of the first."""
    ssh(C, PAUSE)
    time.sleep(0.3)
    show('cloonix cli %s ssh %s "sleep 1.2" & killed after 2 s' % (NET, C))
    p = subprocess.Popen(CLOONIX + ["cli", NET, "ssh", C, "sleep 1.2"],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    time.sleep(2)
    p.kill()
    p.wait()
    secs, rc, out = timed_ssh(C, "sleep 1; echo whole")
    if rc or "whole" not in out:
        raise Fail("the session after one ended under a late agent: exit %d "
                   "in %.1f s, %s" % (rc, secs, out))


def first_ping(mark):
    """The agent heard the ping sent as soon as its socket was there: one
    lost is 50 ms more for each container."""
    for pid in ti.pids_of("cloonix-doorways", " %s " % NET):
        ti.urg_send(pid)
    told = re.compile(r"%s: the agent answered ping (\d+), it is alive"
                      .encode() % C.encode())
    if not until(lambda: told.search(ti.syslog_after(mark, recorders=True)),
                 20):
        raise Fail("doorways, sent a SIGURG, does not trace the first answer "
                   "of the agent of %s" % C)
    nb = int(told.search(ti.syslog_after(mark, recorders=True)).group(1))
    if nb != 1:
        raise Fail("the agent of %s answers from the ping %d on, what was "
                   "sent before is lost" % (C, nb))


def exec_server_first():
    """The agent tells that the machine is there: what it hands an ssh to
    listens before, else an ssh between the two is refused."""
    pids = dict(l.split()[::-1] for l in reversed(ssh(
        C, "for p in $(ls /proc | grep '^[0-9]' | sort -n); do echo $p $(cat "
        "/proc/$p/comm 2>/dev/null) -; done | grep cloonix- | cut -d' ' -f1,2")
        .splitlines()))
    if int(pids["cloonix-cxp-srv"]) > int(pids["cloonix-agent"]):
        raise Fail("the agent of %s, pid %s, was started before its exec "
                   "server, pid %s: an ssh between the two is refused" % (
                       C, pids["cloonix-agent"], pids["cloonix-cxp-srv"]))


def timed_ssh(node, cmd):
    """(seconds, returncode, out and err) of one ssh."""
    show('cloonix cli %s ssh %s "%s"' % (NET, node, cmd))
    t = time.time()
    r = subprocess.run(CLOONIX + ["cli", NET, "ssh", node, cmd],
                       capture_output=True, text=True, timeout=60,
                       stdin=subprocess.DEVNULL)
    return time.time() - t, r.returncode, r.stdout + r.stderr


def sub_leg_wait():
    try:
        mark = ti.syslog_mark()
        must(cli("add", "cnt", C, "eth=1", CNT_ROOTFS), "add cnt")
        secs, rc, out = timed_ssh(C, "echo yes")
        if rc or "yes" not in out:
            raise Fail("ssh %s right after its add: %d, %s" % (C, rc, out))
        print("      ssh %s right after its add: answered in %.1f s" % (C, secs))
        exec_server_first()
        first_ping(mark)
        secs, rc, out = timed_ssh("tisubLwnone", "echo yes")
        if not rc or "KO_name_not_found" not in out or secs > 5:
            raise Fail("ssh to no guest: %d in %.1f s, %s; KO_name_not_found "
                       "at once wanted" % (rc, secs, out))
        print("      ssh to a name of no guest: KO_name_not_found in %.1f s"
              % secs)
        next_session()
        ssh(C, FREEZE)
        ti.wait_agent_gone(C, timeout=40)
        mark = ti.syslog_mark()
        secs, rc, out = timed_ssh(C, "echo yes")
        if not rc or "KO_ping_to_agent" not in out or not 11 <= secs < 15:
            raise Fail("ssh %s, its agent stopped: %d in %.1f s, %s; "
                       "KO_ping_to_agent after 12 s wanted"
                       % (C, rc, secs, out))
        kerr(mark, "the leg to %s" % C, "a leg refused after 12 s",
             ("cloonix-doorways",), timeout=5)
        print("      ssh %s, its agent stopped: KO_ping_to_agent after %.1f s, "
              "a KERR" % (C, secs))
    finally:
        clean(C)


if __name__ == "__main__":
    run("a leg waits for its agent", sub_leg_wait)
