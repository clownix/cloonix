#!/usr/bin/env python3
"""sub_cli_via_unix - the exec server of the containers run here on its own,
and the client on its socket with --via-unix, no cloonix in the path: ssh with its stdout, its stderr and its
exit code apart, a MB through its stdin and back; scp of 3 MB up and down,
the same bytes; --via-unix for another verb refused; a socket of nothing
said with its path. In a toy, not checked: its agents run inside it only.
"""
import hashlib
import os
import shlex
import subprocess
import time
from sublib import *

AGENT_DIR = [os.environ.get("TESTITALL_AGENT_CNT", ""),
             "/usr/libexec/cloonix/insider_agents/insider_agent_cnt"]
SOCK = "/tmp/tisub_cxp_%d.sock" % os.getpid()
UP = "/tmp/tisub_cxp_up_%d" % os.getpid()


def via(*words, data=None, timeout=60):
    show("cloonix --via-unix %s cli %s" % (SOCK, shlex.join(words)))
    return subprocess.run(CLOONIX + ["--via-unix", SOCK, "cli"] + list(words),
                          input=data, capture_output=True, timeout=timeout)


def sha(b):
    return hashlib.sha1(b).hexdigest()


def sub_cli_via_unix():
    if TOY:
        raise Skip("a toy run takes no binary of this host, its agents run "
                   "inside it only")
    d = next((p for p in AGENT_DIR
              if p and os.access(os.path.join(p, "cloonix-cxp-srv"), os.X_OK)),
             None)
    if not d:
        raise Fail("no cloonix-cxp-srv in %s"
                   % ", ".join(p for p in AGENT_DIR if p))
    for f in (SOCK, UP, UP + ".down"):
        if os.path.exists(f):
            os.unlink(f)
    cmd = [os.path.join(d, "cloonix-cxp-srv"), "-f", SOCK]
    show(shlex.join(cmd) + " &")
    srv = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
    try:
        end = time.time() + 10
        while not os.path.exists(SOCK):
            if srv.poll() is not None or time.time() > end:
                raise Fail("the exec server never listened on %s: %s"
                           % (SOCK, srv.communicate(timeout=5)[0]
                              if srv.poll() is not None else "no word"))
            time.sleep(0.2)
        r = via("ssh", "echo yes; echo err >&2; exit 7")
        if (r.returncode, r.stdout, r.stderr) != (7, b"yes\n", b"err\n"):
            raise Fail("ssh: exit %d, out %r, err %r; 7, 'yes', 'err' "
                       "wanted" % (r.returncode, r.stdout, r.stderr))
        blob = os.urandom(1000000)
        r = via("ssh", "cat", data=blob)
        if r.returncode or sha(r.stdout) != sha(blob):
            raise Fail("ssh cat of a MB: exit %d, %d bytes back of %d"
                       % (r.returncode, len(r.stdout), len(blob)))
        big = os.urandom(3000000)
        with open(UP + ".src", "wb") as f:
            f.write(big)
        r = via("scp", UP + ".src", "unix:%s" % UP)
        if r.returncode:
            raise Fail("scp up: %s" % (r.stdout + r.stderr).decode())
        r = via("scp", "unix:%s" % UP, UP + ".down")
        if r.returncode:
            raise Fail("scp down: %s" % (r.stdout + r.stderr).decode())
        for f in (UP, UP + ".down"):
            with open(f, "rb") as g:
                if sha(g.read()) != sha(big):
                    raise Fail("scp of 3 MB: %s not the bytes sent" % f)
        r = via("dump", "topo")
        if r.returncode != 2 or \
           b"--via-unix is for ssh, scp and files" not in r.stderr:
            raise Fail("dump topo with --via-unix: exit %d, %r"
                       % (r.returncode, r.stdout + r.stderr))
        dead = "/tmp/tisub_cxp_none_%d.sock" % os.getpid()
        show("cloonix --via-unix %s cli ssh true" % dead)
        r = subprocess.run(CLOONIX + ["--via-unix", dead, "cli", "ssh",
                                      "true"], capture_output=True, timeout=30)
        if r.returncode == 0 or dead.encode() not in r.stderr:
            raise Fail("a socket of nothing: exit %d, %r, its path wanted"
                       % (r.returncode, r.stderr))
        print("      ssh: out, err and exit apart, a MB through stdin; scp "
              "3 MB both ways; refusals said")
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=10)
        except subprocess.TimeoutExpired:
            srv.kill()
        for f in (SOCK, UP, UP + ".src", UP + ".down"):
            if os.path.exists(f):
                os.unlink(f)


if __name__ == "__main__":
    run("the exec server on its own, --via-unix", sub_cli_via_unix)
