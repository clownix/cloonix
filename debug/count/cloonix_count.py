"""cloonix_count - the lines of the client that run: a file for each of its
modules in /dev/shm/cloonix_count/py, its byte n is a 1 when the line n ran.
In a bundle that counts alone (COUNT=1 ./doitall.sh of build_tools/vmbuild)."""
import atexit
import os
import sys

DIR = "/dev/shm/cloonix_count/py"
SEEN = {}


def line(code, number):
    name = os.path.basename(code.co_filename)
    if name.startswith("cloonix"):
        SEEN.setdefault(name, set()).add(number)
    return sys.monitoring.DISABLE


def write():
    mask = os.umask(0)
    try:
        os.makedirs(DIR, 0o777, exist_ok=True)
        for name, numbers in list(SEEN.items()):
            fd = os.open("%s/%s" % (DIR, name), os.O_WRONLY | os.O_CREAT, 0o666)
            for number in list(numbers):
                os.pwrite(fd, b"1", number)
            os.close(fd)
    except OSError:
        pass
    os.umask(mask)


def before(fn):
    def then(*args):
        write()
        return fn(*args)
    return then


if hasattr(sys, "monitoring"):
    M = sys.monitoring
    M.use_tool_id(M.COVERAGE_ID, "cloonix")
    M.register_callback(M.COVERAGE_ID, M.events.LINE, line)
    M.set_events(M.COVERAGE_ID, M.events.LINE)
    atexit.register(write)
    for call in ("_exit", "execv", "execvp", "execve"):
        setattr(os, call, before(getattr(os, call)))
