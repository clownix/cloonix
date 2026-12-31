"""trace_tail - a trace subscription kept in the background by a test, so
that a fault prints the steps of the objects it names.

    t = TraceTail(CLOONIX, "nemo", "c2c").start()
    t.naming("nemo2mito", since=t0)   [(time, line)] of the lines naming it
    t.count("no udp probe answered")  lines holding these words
    t.numbers("after ([0-9]+) ms")     the ints the pattern finds
    t.stop()

A line is kept as the client prints it, the net before it; 20000 at most
per trace, the oldest go first. Standard library only.
"""
import collections
import re
import subprocess
import threading
import time


class TraceTail:
    KEEP = 20000

    def __init__(self, cloonix, net, kind):
        self.cmd = list(cloonix) + ["cli", net, "trace", kind]
        self.net, self.kind = net, kind
        self.lines = collections.deque(maxlen=self.KEEP)
        self.lock = threading.Lock()
        self.live = threading.Event()
        self.proc = None

    def start(self, wait=15):
        # its own session: the ctrl-c of a test ends the test, the test
        # ends the trace
        self.proc = subprocess.Popen(self.cmd, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT,
                                     stdin=subprocess.DEVNULL, text=True,
                                     start_new_session=True)
        threading.Thread(target=self._drain, daemon=True).start()
        self.live.wait(wait)
        return self

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live.set()
            if line and not line.startswith("#"):
                with self.lock:
                    self.lines.append((time.time(),
                                       "%s %s" % (self.net, line)))
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            pass
        self.live.set()

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def naming(self, word, since=0.0, until=None, most=12):
        """The last lines naming word as a whole word, between two times."""
        pat = re.compile(r"(?<![\w.-])%s(?![\w.-])" % re.escape(word))
        with self.lock:
            hit = [(t, l) for t, l in self.lines
                   if t >= since and (until is None or t <= until)
                   and pat.search(l)]
        return hit[-most:]

    def count(self, words):
        with self.lock:
            return sum(1 for _, l in self.lines if words in l)

    def numbers(self, pattern):
        """The first group, an int, of every line pattern finds."""
        pat = re.compile(pattern)
        with self.lock:
            found = [pat.search(l) for _, l in self.lines]
        return [int(m.group(1)) for m in found if m]

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def merged(tails, word, since=0.0, until=None, most=12):
    """The lines naming word in several traces, in time order."""
    lines = []
    for t in tails:
        lines += t.naming(word, since, until, most)
    return [l for _, l in sorted(lines)][-most:]
