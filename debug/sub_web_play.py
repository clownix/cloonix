#!/usr/bin/env python3
"""sub_web_play - the demo panel of the web gui on its own routes.

/files/list of the demos 200, of a directory that is not there 404, of a
directory with a quote 400; /files/get of a demo 200, of a directory 404.
/play of a name going up, of a directory going up, of a file that is not
there, of a directory, of a file with no shebang, of nothing named: each a
[KO with its reason, [DONE ok=0 ko=1] and a KERR of the gui server; /play
with no upgrade 400. /play of cloonix/cnt.py: its first line, its output,
[DONE ok=1 ko=0]. cloonix/a2b.py stopped by /ctl/rma: [KO stopped,
everything deleted], [DONE ok=0 ko=1], no process of it left, nothing in
the net, no KERR of its exit; then a del all, answered with the one of the
stop, so the next test meets no del all. A lab dropped on the canvas, a tar in
base64 to /play: said by dry, made by apply with the files of its machine and
its tests, given back by dump, the same; its tests played alone, one that
does not hold; a ping followed by why, from its machine to an address that is
nowhere, lost; the table of who reaches whom has the row of the machine; a lab
or a name that is a line for the shell refused. The plays are skipped where the
share directory holds no cloonix/cnt.py, all of it where it holds no demos, as
in a toy.
"""
import base64
import io
import json
import subprocess
import tarfile
import time
from sublib import *

DEMOS = "demos"


def play(w, dir_, name, secs, stop=None, hdr=""):
    """The text frames of /play of name in dir_, or of what hdr asks, up to
    [DONE within secs; stop(lines), when given, is asked each second and True
    stops the demo by /ctl/rma."""
    ws = w.ws("/play")
    try:
        if name is not None:
            hdr = "#!cloonix-play-dir %s\n#!cloonix-play-name %s\n" % (dir_,
                                                                       name)
        ws.send(hdr.encode())
        lines, end, stopped = [], time.time() + secs, False
        while time.time() < end and not ws.closed:
            for op, payload in ws.frames(1):
                if op == 1:
                    lines.append(payload.decode(errors="replace")
                                 .rstrip("\n"))
            if any(l.startswith("[DONE") for l in lines):
                return lines
            if stop and not stopped and stop(lines):
                st, _ = w.request("POST", "/ctl/rma", "",
                                  "https://" + w.host)
                if st != 200:
                    raise Fail("POST /ctl/rma: %d" % st)
                stopped = True
        raise Fail("/play of %s/%s: no [DONE in %d s, the last lines:\n  %s"
                   % (dir_, name, secs, "\n  ".join(lines[-10:])))
    finally:
        ws.close()


def gui_kerr(mark, what, words):
    kerr(mark, what, words, ("cloonix-gui-server",), timeout=5)


def area(dirs):
    """the directory refused as a file: cloonix, the one area always there,
    so that its refusal reads the same whatever areas come"""
    return "cloonix" if "cloonix" in dirs else dirs[0]


def t_files(w, origin):
    st, body = w.request("GET", "/files/list?dir=%s" % DEMOS, None, origin)
    if st == 404 and TOY:
        print("      (no %s in the share directory of the toy, its demo "
              "panel is empty: skipped)" % DEMOS)
        return None
    if st != 200:
        raise Fail("/files/list of %s: %d" % (DEMOS, st))
    try:
        listed = json.loads(body)
    except ValueError:
        raise Fail("/files/list of %s is no json: %.200s" % (DEMOS, body))
    cases = [("/files/list?dir=%s/tisub_nosuch" % DEMOS, 404, "files/list"),
             ("/files/list?dir=%s%%22x" % DEMOS, 400, "bad directory")]
    if listed["dirs"]:
        cases.append(("/files/get?dir=%s&name=%s" % (DEMOS,
                                                      area(listed["dirs"])),
                      404, "not a file"))
    for path, want, words in cases:
        mark = ti.syslog_mark()
        st, _ = w.request("GET", path, None, origin)
        if st != want:
            raise Fail("GET %s: %d, %d wanted" % (path, st, want))
        gui_kerr(mark, "GET %s" % path, words)
    print("      /files/list of %s: %d directories, %d files; a missing "
          "directory 404, a quote 400%s" % (DEMOS, len(listed["dirs"]),
          len(listed["files"]), ", a directory got 404" if listed["dirs"]
          else ""))
    return listed


def t_refusals(w, origin, dirs):
    cases = [("%s/cloonix" % DEMOS, "../x.py", "is not one"),
             ("%s/../../etc" % DEMOS, "passwd", "is not one"),
             ("%s/cloonix" % DEMOS, "tisub_nosuch.py", "No such file"),
             (None, None, "is not one")]
    if dirs:
        cases.append((DEMOS, area(dirs), "not a file"))
    if "lib" in dirs:
        cases.append(("%s/lib" % DEMOS, "demolib.py", "is not a demo"))
    for dir_, name, words in cases:
        mark = ti.syslog_mark()
        lines = play(w, dir_, name, 10)
        ko = [l for l in lines if l.startswith("[KO")]
        if lines[-1] != "[DONE ok=0 ko=1]" or not ko or words not in ko[0]:
            raise Fail("/play of %s in %s: %s, a [KO with \"%s\" and "
                       "[DONE ok=0 ko=1] wanted" % (name, dir_, lines, words))
        gui_kerr(mark, "/play of %s in %s" % (name, dir_),
                 "play refused: ")
    mark = ti.syslog_mark()
    st, _ = w.request("GET", "/play", None, origin)
    if st != 400:
        raise Fail("GET /play with no upgrade: %d, 400 wanted" % st)
    gui_kerr(mark, "GET /play", "upgrade")
    print("      %d plays refused, each with its reason, a [DONE ok=0 ko=1] "
          "and a KERR; /play with no upgrade 400" % len(cases))


def demo_procs():
    out = subprocess.run(["pgrep", "-af", "cloonix_demo_"],
                         capture_output=True, text=True).stdout
    return [l for l in out.splitlines() if l.endswith(" " + NET)]


def t_plays(w):
    lines = play(w, "%s/cloonix" % DEMOS, "cnt.py", 300)
    if not lines[0].startswith(">>> cnt.py %s" % NET):
        raise Fail("/play of cnt.py: its first line is %r" % lines[0])
    if lines[-1] != "[DONE ok=1 ko=0]" or len(lines) < 5:
        raise Fail("/play of cnt.py: %d lines, the last %r, its output and "
                   "[DONE ok=1 ko=0] wanted:\n  %s"
                   % (len(lines), lines[-1], "\n  ".join(lines[-10:])))
    print("      cnt.py played: %d lines, [DONE ok=1 ko=0]" % len(lines))
    mark = ti.syslog_mark()
    t0 = time.time()
    lines = play(w, "%s/cloonix" % DEMOS, "a2b.py", 120,
                 stop=lambda l: time.time() - t0 > 8 and len(l) > 3)
    if lines[-2:] != ["[KO stopped, everything deleted]",
                      "[DONE ok=0 ko=1]"]:
        raise Fail("a2b.py stopped by /ctl/rma: it ended with %s"
                   % lines[-3:])
    end = time.time() + 60
    while demo_procs() or "(no objects)" not in topo():
        if time.time() > end:
            raise Fail("60 s after the stop of a2b.py: its processes %s, "
                       "the net:\n%s" % (demo_procs(), topo()))
        time.sleep(0.2)
    if b"demo exited" in ti.syslog_after(mark):
        raise Fail("a2b.py stopped by /ctl/rma: a KERR of its exit")
    # the del all of /ctl/rma goes on past the empty topology: a del all of
    # ours is answered with it, the next test then asks of a free net
    must(cli("del", "all", quiet=True), "del all after /ctl/rma")
    print("      a2b.py stopped by /ctl/rma after %d lines: no process of it "
          "left, nothing in the net, no KERR of its exit" % (len(lines) - 2))


LAB = """\
name: dropped
nodes:
  %s: {image: %s, run: sh /etc/lab_run}
links:
  tisubWl: [%s 10.43.0.1/24]
tests:
  - %s cat /tmp/lab_ran says "yes"
"""


def lab(w, what, body=""):
    """The lines a lab gives the page, those of the frame of the run off."""
    lines = play(w, None, None, 120, hdr="#!cloonix-play-lab %s\n%s"
                 % (what, body))
    return [l for l in lines if not l.startswith(">>> ")]


def t_lab(w):
    node = "tisubWa"
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as tar:
        for name, text in (("lab.yml", LAB % (node, CNT_ROOTFS, node, node)),
                           (node + "/etc/lab_run", "echo yes > /tmp/lab_ran")):
            one = tarfile.TarInfo("room/" + name)
            one.size = len(text)
            tar.addfile(one, io.BytesIO(text.encode()))
    body = base64.encodebytes(out.getvalue()).decode()
    try:
        for what, done, words in (("dry", False, "nothing done"),
                                  ("apply", True, "# %s is the file" % NET),
                                  ("apply", True, "# nothing to do"),
                                  ("dry --only", True, "# nothing to do"),
                                  ("apply --only", True, "# nothing to do")):
            lines = lab(w, what, body)
            if lines[-1] != "[DONE ok=1 ko=0]" or \
               words not in "\n".join(lines) or in_topo(node) != done or \
               what[:5] == "apply" and \
               not any(l.startswith("ok 1 ") for l in lines):
                raise Fail("%s of a lab dropped: %s wanted, the net:\n%s\n"
                           "what it said:\n  %s" % (what, words, topo(),
                                                   "\n  ".join(lines)))
        lines = lab(w, "dump")
        text = "".join(l for l in lines if re.fullmatch(r"[\w+/]+=*", l))
        with tarfile.open(fileobj=io.BytesIO(base64.b64decode(text))) as tar:
            names = tar.getnames()
        if "%s/%s/etc/lab_run" % (NET, node) not in names or \
           "%s/lab.yml" % NET not in names:
            raise Fail("Save lab gives a tar of %s" % names)
        two = "%s true\n%s false\n" % (node, node)
        lines = lab(w, "test", base64.encodebytes(two.encode()).decode())
        if "ok 1 - %s true" % node not in lines or \
           "not ok 2 - %s false" % node not in lines or \
           lines[-1] != "[DONE ok=1 ko=0]":
            raise Fail("two tests of a lab, one that fails: %s" % lines)
        lines = lab(w, "why", "%s 10.43.0.77" % node)
        if not any(l.startswith("end lost %s " % node) for l in lines) or \
           lines[-1] != "[DONE ok=1 ko=0]":
            raise Fail("a ping followed to nobody: %s" % lines)
        lines = lab(w, "reach")
        if not any(re.fullmatch(r"%s +(\S+ +)*\.( +\S+)*" % node, l)
                   for l in lines) or lines[-1] != "[DONE ok=1 ko=0]":
            raise Fail("the table of who reaches whom has no row of %s: %s"
                       % (node, lines))
        for what, more in (("apply", "_END_\ntouch /tmp/tisub_lab_out\n"),
                           ("apply", "$(touch /tmp/tisub_lab_out)"),
                           ("why", node + " x;touch /tmp/tisub_lab_out"),
                           ("why", node + " x\ntouch /tmp/tisub_lab_out"),
                           ("why", node + " --cfg"), ("why", "-h"),
                           ("reach", "--x"),
                           ("take", "two_sites\ntouch /tmp/tisub_lab_out"),
                           ("nosuch", "")):
            mark = ti.syslog_mark()
            lines = lab(w, what, (body if what == "apply" else "") + more)
            if lines[-1] != "[DONE ok=0 ko=1]" or "in base64" not in lines[0]:
                raise Fail("a lab %s with %r is not refused: %s"
                           % (what, more, lines))
            gui_kerr(mark, "a lab with %r" % more, "play refused: ")
        if os.path.exists("/tmp/tisub_lab_out"):
            os.unlink("/tmp/tisub_lab_out")
            raise Fail("a line for the shell in a lab was run on the host")
        if not ti.TOY:
            lines = lab(w, "take", "two_sites")
            if lines[-1] != "[DONE ok=1 ko=0]" or in_topo(node) or \
               not in_topo("srv"):
                raise Fail("two_sites taken from the list: the net:\n%s\n"
                           "what it said:\n  %s" % (topo(),
                                                   "\n  ".join(lines)))
    finally:
        must(cli("del", "all", quiet=True), "del all after the labs")
    print("      a lab dropped: said, made, its test ok, applied again with "
          "nothing to do, saved with its file; its tests alone, a ping "
          "followed; 8 that are for a shell refused; one of the list taken")


def sub_web_play():
    w = Web()
    origin = "https://" + w.host
    # a KERR site logs 10 lines in 10 s at most: windows of their own
    time.sleep(10)
    t_lab(w)
    time.sleep(10)
    listed = t_files(w, origin)
    if listed is None:
        return
    t_refusals(w, origin, listed["dirs"])
    st, body = w.request("GET", "/files/list?dir=%s/cloonix" % DEMOS, None,
                         origin, quiet=True)
    if st != 200 or "cnt.py" not in json.loads(body)["files"]:
        print("      (no cloonix/cnt.py in the share directory, the plays "
              "skipped)")
        return
    st, body = w.request("GET", "/files/get?dir=%s/cloonix&name=cnt.py"
                         % DEMOS, None, origin)
    if st != 200 or not body.startswith("#!"):
        raise Fail("/files/get of cnt.py: %d, %.60r" % (st, body))
    if TOY:
        raise Skip("the plays of cnt.py and a2b.py: %s" % ti.NO_BULK)
    try:
        t_plays(w)
    finally:
        if "(no objects)" not in topo():
            must(cli("del", "all", quiet=True), "del all")


if __name__ == "__main__":
    run("web demo panel", sub_web_play)
