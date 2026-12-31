#!/usr/bin/env python3
"""check_get - cloonix get against a site of this test: a container and a
machine fetched, a download cut and one begun on an older image taken up, a
sha256 that is not the one said, a list missing, a damaged gzip, an image that
is not there, a site that does not take up, a site in files; what an add
refused for want of its image fetches, and what it leaves refused; no room, a
disk that fills, ctrl-c, two at once; in a terminal the progress, and the
question of cloonix try before its image is fetched. No net, no network."""
import collections
import fcntl
import gzip
import hashlib
import http.server
import io
import os
import pty
import random
import re
import select
import sys
import tempfile
import threading
from contextlib import redirect_stderr, redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "cloonix"))
import cloonix_client as client                               # noqa: E402
import cloonix_get as cg                                      # noqa: E402
import cloonix_try as first                                   # noqa: E402

FILES = {}
ASKED = []
CUT = {}
NO_RANGE = [False]


class Site(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        path = self.path.lstrip("/")
        body = FILES.get(path)
        ASKED.append((path, self.headers.get("Range")))
        if body is None:
            self.send_error(404)
            return
        start = 0
        rng = self.headers.get("Range")
        if rng and not NO_RANGE[0]:
            start = int(rng[len("bytes="):-1])
            if start >= len(body):
                self.send_error(416)
                return
        self.send_response(206 if start else 200)
        self.send_header("Content-Length", str(len(body) - start))
        self.end_headers()
        end = CUT.pop(path, len(body))
        try:
            self.wfile.write(body[start:end])
        except ConnectionError:         # its size only was wanted
            self.close_connection = True
        if end < len(body):
            self.close_connection = True

    def log_message(self, *args):
        pass


def say_sums(where):
    FILES[where + "/SHA256SUMS"] = "".join(
        "%s  %s\n" % (hashlib.sha256(FILES[f]).hexdigest(), f.split("/")[1])
        for f in sorted(FILES) if f.startswith(where + "/")
        and not f.endswith("SHA256SUMS")).encode()


def get(bulk, *args):
    del ASKED[:]
    out = io.StringIO()
    with redirect_stdout(out), redirect_stderr(out):
        rc = cg.run(list(args), bulk)
    return rc, out.getvalue()


def add(kind, image, ip="127.0.0.1"):
    """What an add does when the server says that the image is not there."""
    del ASKED[:]
    out = io.StringIO()
    with redirect_stdout(out), redirect_stderr(out):
        code, why = client.get_image(None, ip, kind, "%s is not in /var/lib/"
                                     "cloonix/bulk: cloonix get %s fetches it, "
                                     "%s.sh builds it" % ((image,) * 3))
    return code, why + "\n" + out.getvalue()


def in_terminal(fn, *args, typed=b""):
    """(what fn returned, the screen) in a terminal, typed at its question."""
    pid, fd = pty.fork()
    if pid == 0:
        code = 99
        try:
            code = fn(*args)
            sys.stdout.flush()
        finally:
            os._exit(98 if code is None else code if type(code) is int else 0)
    said = b""
    while True:
        if typed and b"[Y/n] " in said:
            os.write(fd, typed)
            typed = b""
        try:
            some = os.read(fd, 65536) if select.select(
                [fd], [], [], 60)[0] else os.kill(pid, 9)
        except OSError:
            some = b""
        if not some:
            break
        said += some
    os.close(fd)
    return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), said.decode()


def main():
    bad = []

    def want(what, ok, said=""):
        if not ok:
            bad.append("%s: %s" % (what, said.strip()))

    rnd = random.Random(5)
    raw = rnd.randbytes(3 << 20)
    tgz, disk = gzip.compress(raw, 1), gzip.compress(raw + b"disk", 1)
    FILES.update({"cnt_bulk/trixie.tar.gz": tgz, "cnt_bulk/arch.tar.gz": tgz,
                  "cnt_demo_bulk/frr_trixie.tar.gz": tgz,
                  "kvm_bulk/trixie.qcow2.gz": disk,
                  "kvm_demo_bulk/bt_trixie.qcow2.gz": disk})
    for where in cg.CNT_DIRS + cg.KVM_DIRS:
        say_sums(where)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    os.environ["CLOONIX_DOWNLOADS"] = "http://127.0.0.1:%d/" % \
        srv.server_address[1]
    os.environ["no_proxy"] = "*"
    cg.time.sleep = lambda s: None

    with tempfile.TemporaryDirectory() as bulk:
        def held(name):
            path = os.path.join(bulk, name)
            if not os.path.exists(path):
                return None
            with open(path, "rb") as f:
                return f.read()

        def left():
            return [n for n in os.listdir(bulk) if n.startswith(".")]

        rc, said = get(bulk, "trixie", "frr_trixie", "trixie.qcow2.gz")
        want("three images", rc == 0 and held("trixie.tar.gz") == tgz and
             held("frr_trixie.tar.gz") == tgz and
             held("trixie.qcow2") == raw + b"disk" and not left(), said)
        rc, said = get(bulk, "trixie.tar.gz")
        want("one that is there", rc == 0 and "already" in said and not ASKED,
             said)
        rc, said = get(bulk)
        want("the list", rc == 0 and "* trixie" in said and "  arch" in said
             and "* trixie.qcow2" in said and "  bt_trixie.qcow2" in said,
             said)

        CUT["cnt_bulk/arch.tar.gz"] = 1 << 20
        rc, said = get(bulk, "arch")
        want("a cut taken up", rc == 0 and held("arch.tar.gz") == tgz and
             ("cnt_bulk/arch.tar.gz", "bytes=%d-" % (1 << 20)) in ASKED, said)

        with open(os.path.join(bulk, ".get_arch.tar.gz"), "wb") as f:
            f.write(b"older" * 1000)
        rc, said = get(bulk, "--again", "arch")
        want("begun on an older image", rc == 0 and
             held("arch.tar.gz") == tgz and not left(), said)

        os.unlink(os.path.join(bulk, "arch.tar.gz"))
        with open(os.path.join(bulk, ".get_arch.tar.gz"), "wb") as f:
            f.write(tgz[:9999])
        NO_RANGE[0] = True
        rc, said = get(bulk, "arch")
        NO_RANGE[0] = False
        want("a site that gives the whole only", rc == 0 and
             held("arch.tar.gz") == tgz, said)

        with open(os.path.join(bulk, ".get_bt_trixie.qcow2.gz"), "wb") as f:
            f.write(disk)
        rc, said = get(bulk, "bt_trixie.qcow2")
        want("all there but its place", rc == 0 and
             held("bt_trixie.qcow2") == raw + b"disk" and not left(), said)

        # bulk is open to all: a link that another user left there
        with tempfile.NamedTemporaryFile() as mine:
            for name in ".get_arch.tar.gz", ".get_arch.tar.gz.lock":
                os.symlink(mine.name, os.path.join(bulk, name))
                rc, said = get(bulk, "--again", "arch")
                want("a link at %s" % name, held("arch.tar.gz") == tgz and
                     not os.path.getsize(mine.name), said)
            os.unlink(os.path.join(bulk, name))

        # sent elsewhere by the site, out of https or not
        for to, ok in ("https://b/x", True), ("http://b/x", False):
            try:
                cg.SafeRedirect().redirect_request(cg.urllib.request.Request(
                    "https://a/x"), None, 302, "", {}, to)
                want("sent to %s" % to, ok)
            except cg.urllib.error.HTTPError as err:
                want("sent to %s" % to, not ok, str(err))

        os.unlink(os.path.join(bulk, "arch.tar.gz"))
        FILES["cnt_bulk/arch.tar.gz"] = tgz[:-1] + b"?"
        rc, said = get(bulk, "arch")
        want("another sha256", rc == 1 and "sha256" in said and
             held("arch.tar.gz") is None and not left(), said)
        for where in cg.CNT_DIRS:
            del FILES[where + "/SHA256SUMS"]
        FILES["cnt_bulk/arch.tar.gz"] = tgz[:200000] + b"????" + tgz[200004:]
        rc, said = get(bulk, "arch")
        want("damaged, no list", rc == 1 and "damaged" in said and
             held("arch.tar.gz") is None and not left(), said)
        FILES["cnt_bulk/arch.tar.gz"] = tgz[:-3000]
        rc, said = get(bulk, "arch")
        want("short, no list", rc == 1 and held("arch.tar.gz") is None, said)
        FILES["cnt_bulk/arch.tar.gz"] = tgz
        rc, said = get(bulk, "arch")
        want("no list", rc == 0 and "WARNING" in said and
             held("arch.tar.gz") == tgz, said)

        cg.BULK = bulk
        client.answer_of = lambda *_: {"items": [
            {"kind": "cnt", "name": "trixie"}]}
        os.unlink(os.path.join(bulk, "frr_trixie.tar.gz"))
        say_sums("cnt_bulk")
        say_sums("cnt_demo_bulk")
        rc, said = add("cnt", "frr_trixie", "192.0.2.1")
        want("an add on another machine", rc is None and not ASKED and
             "cloonix get frr_trixie" in said, said)
        rc, said = add("cnt", "frr_trixie")
        want("an add with no image", rc == 0 and
             held("frr_trixie.tar.gz") == tgz and
             "cloonix get frr_trixie\n" in said and not left(), said)
        rc, said = add("cnt", "frr_trixie")
        want("a bulk that is not that of the net", rc is None and not ASKED,
             said)
        rc, said = add("cnt", "trixi")
        want("an add of a name near one", rc is None and not ASKED and
             "trixie meant?" in said, said)
        rc, said = add("cnt", "trixie_none")
        want("an add of what the site has not", rc is None and ASKED and
             "in it: trixie" in said and "fetches" not in said, said)
        rc, said = add("cnt", "trixie.tar.gz")
        want("an add with the end of a file", rc is None and
             "trixie meant?" in said and "in it: trixie" in said, said)
        rc, said = add("kvm", "arch")
        want("an add kvm of a container", rc is None and not ASKED, said)

        rc, said = get(bulk, "nothere")
        want("one the site has not", rc == 1 and "has no nothere.tar.gz" in
             said and not left(), said)
        rc, said = get(bulk, "--force", "arch")
        want("an unknown option", rc == 2, said)

        # the first command of a beginner, with no image yet
        cg.run.__defaults__ = (bulk,)
        os.unlink(os.path.join(bulk, "trixie.tar.gz"))
        for typed, code, there in ((b"n\n", 98, False), (b"\x04", 98, False),
                                   (b"\n", 0, True)):
            rc, said = in_terminal(first.image_there, client, cg, None,
                                   typed=typed)
            want("try asks for its image, %r typed" % typed, rc == code and
                 "once for all, " in said and "from http://127" in said and
                 "[Y/n]" in said and
                 os.path.exists(os.path.join(bulk, "trixie.tar.gz")) == there
                 and ("try   : cloonix get trixie" in said) != there,
                 "%s %s" % (rc, said))
        rc, said = in_terminal(first.image_there, client, cg, None)
        want("try with its image there", (rc, said) == (0, ""), said)
        rc, said = in_terminal(cg.run, ["--again", "trixie"], bulk)
        want("the progress in a terminal", rc == 0 and
             re.search(r"trixie  3 MB of 3 MB  [\d.]+ .B/s", said), said)

        with open(os.path.join(bulk, ".get_arch.tar.gz.lock"), "w") as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            rc, said = get(bulk, "--again", "arch")
            want("two at once", rc == 1 and
                 "another cloonix get fetches arch" in said, said)
        os.unlink(f.name)
        usage = cg.shutil.disk_usage
        cg.shutil.disk_usage = lambda _: collections.namedtuple(
            "du", "free")(5 << 20)
        rc, said = get(bulk, "--again", "trixie.qcow2")
        want("no room for a disk unzipped", rc == 1 and "asks for some 12 MB"
             in said and "has 5 MB free" in said, said)
        cg.shutil.disk_usage = usage

        class Full:
            headers, status = {}, 200
            why = OSError(28, "No space left on device")

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

            def read(self, _):
                raise self.why

        cg.download.__defaults__ = (lambda url, start=0: Full(),)
        rc, said = get(bulk, "--again", "arch")
        want("a disk that fills", rc == 1 and said.endswith(
            "%s is full\n" % bulk), said)
        Full.why = KeyboardInterrupt()
        rc, said = get(bulk, "--again", "arch")
        want("ctrl-c", rc == 1 and "the same command goes on" in said and
             held("arch.tar.gz") == tgz, said)
        cg.download.__defaults__ = (cg.ask,)
        kept = {f: FILES.pop(f) for f in list(FILES) if "SHA256SUMS" in f}
        rc, said = get(bulk)
        want("a site with no list", rc == 1 and "gives no list" in said, said)
        FILES.update(kept)
        if os.getuid():
            os.chmod(bulk, 0o555)
            rc, said = get(bulk, "bt_trixie")
            want("a bulk of somebody else", rc == 1 and "cannot be written" in
                 said and "\ncloonix check\n" in said, said)
            os.chmod(bulk, 0o755)

        with tempfile.TemporaryDirectory() as key:
            for path, body in FILES.items():
                os.makedirs(os.path.dirname(os.path.join(key, path)),
                            exist_ok=True)
                with open(os.path.join(key, path), "wb") as f:
                    f.write(body)
            os.environ["CLOONIX_DOWNLOADS"] = "file://" + key
            os.unlink(os.path.join(bulk, "arch.tar.gz"))
            rc, said = get(bulk, "arch", "nothere")
            want("a site in files", rc == 1 and held("arch.tar.gz") == tgz and
                 "has no nothere.tar.gz" in said, said)
        srv.shutdown()
        srv.server_close()
        os.environ["CLOONIX_DOWNLOADS"] = "http://127.0.0.1:%d" % \
            srv.server_address[1]
        rc, said = get(bulk, "--again", "arch")
        want("no site", rc == 1 and held("arch.tar.gz") == tgz and not left(),
             said)
        rc, said = in_terminal(first.image_there, client, cg, None)
        want("try and no site, its image there", (rc, said) == (0, ""), said)
        os.unlink(os.path.join(bulk, "trixie.tar.gz"))
        rc, said = in_terminal(first.image_there, client, cg, None)
        want("try and no site", rc == 98 and "the site does not give it" in
             said and "cloonix get trixie" in said, said)
        rc, said = add("cnt", "bt_trixie")
        want("an add and no site", rc is None and "cloonix get bt_trixie" in
             said and "refused" in said, said)
    for line in bad:
        print("check_get: " + line)
    if bad:
        return 1
    print("check_get: cloonix get right in all its cases")
    return 0


if __name__ == "__main__":
    sys.exit(main())
