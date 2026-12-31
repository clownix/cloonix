#!/usr/bin/env python3
"""many_clients - as many requests as the server takes: one process holds the
client loaded and forks for each command, some 10 ms of cpu where python and
its imports take 50, so that the storm of teststorm.py loads the server and
not the start of python.

    clients = Clients(CLOONIX)       the argv of the client, as testitall's
    r = clients.run("cli", "nemo", "add", "cnt", ...)   from any thread
    r.returncode, r.stdout, r.stderr

Run as a program it is that process: a json line in, {"id", "argv"}, a json
line out, {"id", "rc", "out", "err"}.
"""
import json
import os
import select
import shutil
import subprocess
import sys
import threading


class Clients:
    def __init__(self, client):
        self.lock = threading.Lock()
        self.nb = 0
        self.waits = {}
        self.over = False
        self.proc = subprocess.Popen(
            [sys.executable, os.path.abspath(__file__),
             shutil.which(client[-1]) or client[-1]],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        threading.Thread(target=self._answers, daemon=True).start()

    def _answers(self):
        for line in self.proc.stdout:
            got = json.loads(line)
            wait = self.waits.pop(got["id"], None)
            if wait:
                wait[1] = got
                wait[0].set()
        self.over = True
        for wait in list(self.waits.values()):
            wait[0].set()

    def run(self, *argv, timeout=300):
        wait = [threading.Event(), None]
        with self.lock:
            self.nb += 1
            nb = self.nb
            self.waits[nb] = wait
            try:
                self.proc.stdin.write(json.dumps({"id": nb, "argv": argv})
                                      + "\n")
                self.proc.stdin.flush()
            except OSError:
                self.over = True
        if not self.over:
            wait[0].wait(timeout)
        got = wait[1] or {"rc": -1, "out": "", "err":
                          "many_clients.py is gone" if self.over else
                          "no answer of the client in %d s" % timeout}
        return subprocess.CompletedProcess(argv, got["rc"], got["out"],
                                           got["err"])

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(10)


def child(module, argv, out, err):
    """The command, in a process of its own."""
    os.dup2(os.open(os.devnull, os.O_RDONLY), 0)
    os.dup2(out, 1)
    os.dup2(err, 2)
    sys.argv = ["cloonix"] + argv
    try:
        module.run()
        rc = 0
    except SystemExit as end:
        rc = end.code
        if isinstance(rc, str):
            sys.stderr.write(rc + "\n")
            rc = 1
    except BaseException as end:
        sys.stderr.write("%s: %s\n" % (type(end).__name__, end))
        rc = 1
    try:
        sys.stdout.flush()
        sys.stderr.flush()
    finally:
        os._exit(rc or 0)


def serve(client):
    sys.path.insert(0, os.path.dirname(os.path.realpath(client)))
    import cloonix_client
    runs = {}      # fd: (id, which)
    told = {}      # id: [pid, out, err, pipes left]
    pending = b""
    poll = select.poll()
    poll.register(0, select.POLLIN)
    while True:
        for fd, _ in poll.poll():
            data = os.read(fd, 65536)
            if fd != 0:
                nb, which = runs[fd]
                if data:
                    told[nb][which] += data
                    continue
                poll.unregister(fd)
                os.close(fd)
                del runs[fd]
                told[nb][3] -= 1
                if told[nb][3]:
                    continue
                pid, out, err, _ = told.pop(nb)
                rc = os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
                sys.stdout.write(json.dumps(
                    {"id": nb, "rc": rc, "out": out.decode("utf-8", "replace"),
                     "err": err.decode("utf-8", "replace")}) + "\n")
                sys.stdout.flush()
                continue
            if not data:
                return
            lines = (pending + data).split(b"\n")
            pending = lines.pop()
            for line in lines:
                ask = json.loads(line)
                out, err = os.pipe(), os.pipe()
                pid = os.fork()
                if pid == 0:
                    child(cloonix_client, ask["argv"], out[1], err[1])
                os.close(out[1])
                os.close(err[1])
                told[ask["id"]] = [pid, b"", b"", 2]
                for which, pipe in ((1, out[0]), (2, err[0])):
                    runs[pipe] = (ask["id"], which)
                    poll.register(pipe, select.POLLIN)


if __name__ == "__main__":
    serve(sys.argv[1])
