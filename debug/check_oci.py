#!/usr/bin/env python3
"""check_oci - cloonix get docker:... against a registry of this test: the
token, the index of several cpus, a blob redirected, a download cut taken up,
the layers one on the other (a file replaced, taken away, a directory emptied,
a hard link whose file goes, a directory behind a link, owners, setuid), the
start script; then the files of docker save and podman save, a plain root
file-system; and what is refused with its words. No net, no network."""
import http.server
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
import threading
from contextlib import redirect_stderr, redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "cloonix"))
import cloonix_get as cg                                      # noqa: E402
import cloonix_oci as oci                                     # noqa: E402
from oci_lab import (BLOBS, MANIFESTS, SEEN, CUT, GROUP, PASSWD,
                     Lab, blob, image, layer, link, sha)

ONE = layer(("./", None, {}), ("usr/", None, {}), ("usr/bin/", None, {}),
            link("bin", "usr/bin"), ("usr/bin/sh", b"shell", {"mode": 0o755}),
            ("usr/bin/su", b"su", {"mode": 0o4755}),
            ("etc/", None, {}), ("etc/passwd", PASSWD, {}),
            ("etc/group", GROUP, {}), ("etc/old", b"old", {}),
            ("etc/conf", b"one", {}), ("opt/a", b"a" * 70000, {}),
            link("opt/b", "opt/a", True), link("opt/c", "./opt/b", True),
            ("cache/", None, {}), ("cache/x", b"x", {}),
            ("cache/d/", None, {}), ("cache/d/y", b"y", {}),
            ("dev/null", b"", {"type": tarfile.CHRTYPE}))
TWO = layer(("etc/.wh.old", b"", {}), ("etc/conf", b"two", {}),
            ("opt/.wh.a", b"", {}), ("cache/.wh..wh..opq", b"", {}),
            ("cache/z", b"z", {}), ("bin/tool", b"tool", {"mode": 0o755}),
            ("srv/", None, {"uid": 101, "gid": 102, "mode": 0o2775}),
            ("srv/a b", b"spaced", {"uid": 101, "gid": 102}),
            ("run/", None, {}), ("run/web", None, {"uid": 101, "gid": 102}))
CONFIG = {"config": {"Entrypoint": ["/entry.sh"], "User": "web",
                     "Cmd": ["serve", "it's $HOME"], "WorkingDir": "/srv",
                     "Env": ["PATH=/opt/bin:/usr/bin", "MSG=a 'b' $c"],
                     "ExposedPorts": {"80/tcp": {}},
                     "Volumes": {"/data": {}}}}


def get(bulk, *args):
    del SEEN[:]
    out = io.StringIO()
    with redirect_stdout(out), redirect_stderr(out):
        rc = cg.run(list(args), bulk)
    return rc, out.getvalue()


def main():
    bad = []

    def want(what, ok, said=""):
        if not ok:
            bad.append("%s: %s" % (what, str(said).strip()))

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Lab)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    at = "127.0.0.1:%d" % srv.server_port
    web = image(CONFIG, ONE, TWO)
    MANIFESTS["lab/web/manifests/" + sha(web)] = web
    MANIFESTS["lab/web/manifests/latest"] = json.dumps({"manifests": [
        {"digest": "sha256:no", "platform": {"os": "linux",
                                             "architecture": "arm64"}},
        {"digest": sha(web), "platform": {"os": "linux",
                                          "architecture": "amd64"}},
    ]}).encode()
    MANIFESTS["lab/web/manifests/arm"] = json.dumps({"manifests": [
        {"digest": "sha256:no", "platform": {"os": "linux",
                                             "architecture": "arm64"}},
    ]}).encode()
    MANIFESTS["lab/bare/manifests/1.0"] = image(
        {"config": {}}, layer(("hello", b"x", {})))
    MANIFESTS["lab/shell/manifests/latest"] = image(
        {"config": {"Cmd": ["/bin/sh"]}}, ONE)
    MANIFESTS["lab/ghost/manifests/latest"] = image(
        {"config": {"Cmd": ["run"], "User": "ghost"}}, ONE)

    MANIFESTS["lab/old/manifests/latest"] = b'{"schemaVersion": 1}'
    MANIFESTS["lab/chart/manifests/latest"] = json.dumps(dict(json.loads(
        image({}, ONE)), layers=[{"mediaType": "application/vnd.cncf.helm",
                                  "digest": sha(ONE)}])).encode()
    MANIFESTS["lab/zst/manifests/latest"] = json.dumps(dict(json.loads(
        image({}, ONE)), layers=[blob(b"\x28\xb5\x2f\xfd" + ONE)])).encode()
    other = blob(b"what was asked")
    BLOBS[other["digest"]] = b"what is given."
    MANIFESTS["lab/wrong/manifests/latest"] = json.dumps(dict(json.loads(
        image({}, ONE)), layers=[other])).encode()
    MANIFESTS["lab/wrong/manifests/" + sha(b"x")] = web

    with tempfile.TemporaryDirectory() as bulk:
        first = json.loads(web)["layers"][0]["digest"]
        CUT[first] = 40
        rc, said = get(bulk, "docker:%s/lab/web" % at)
        want("the image of the registry", rc == 0 and "port 80/tcp" in said
             and "add cnt <name> eth=1 web" in said, said)
        want("a cut taken up", any(r for _, _, r in SEEN), SEEN)
        want("the token kept from the other server", not any(
            a for p, a, _ in SEEN if p.startswith("/cdn/")), SEEN)
        want("nothing left", os.listdir(bulk) == ["web.tar.gz"],
             os.listdir(bulk))
        root = os.path.join(bulk, "x")
        os.mkdir(root)
        r = subprocess.run(["tar", "-C", root, "--no-same-owner", "-xpzf",
                            os.path.join(bulk, "web.tar.gz")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        want("tar extracts it", r.returncode == 0 and not r.stdout, r.stdout)

        def text(path):
            try:
                with open(os.path.join(root, path), "rb") as f:
                    return f.read()
            except OSError as err:
                return str(err)

        def there(path):
            return os.path.lexists(os.path.join(root, path))

        want("a file replaced", text("etc/conf") == b"two", text("etc/conf"))
        want("a file taken away", not there("etc/old") and
             not there("opt/a"))
        want("no whiteout left", not [f for _, _, fs in os.walk(root)
                                      for f in fs if f.startswith(".wh.")])
        want("a directory emptied", sorted(os.listdir(root + "/cache"))
             == ["z"], os.listdir(root + "/cache"))
        want("a hard link whose file went", text("opt/b") == b"a" * 70000
             and os.stat(root + "/opt/b").st_ino ==
             os.stat(root + "/opt/c").st_ino)
        want("a file behind a link", os.path.islink(root + "/bin") and
             text("usr/bin/tool") == b"tool")
        # as in the images of cloonix: bulk is open to the users of the host
        want("no setuid program in bulk",
             os.stat(root + "/usr/bin/su").st_mode & 0o7777 == 0o755)
        want("what docker makes", there("data") and there("proc") and
             b"localhost" in text("etc/hosts"))
        want("the owners", text(oci.OWNERS) == b"101 102 755 /run/web\n"
             b"101 102 2775 /srv\n"
             b"101 102 644 /srv/a b\n", text(oci.OWNERS))
        script = text(oci.START).decode()
        want("the start script", script.endswith(
            "exec %s as 101:102,44 /entry.sh serve 'it'\"'\"'s $HOME'\n"
            % oci.AGENT) and "export HOME=/srv\n" in script and
            "export PATH=/opt/bin:/usr/bin\n" in script and
            "mkdir -p /run/web\n" in script and
            os.access(os.path.join(root, oci.START), os.X_OK), script)
        want("sh reads it", subprocess.run(
            ["sh", "-n", os.path.join(root, oci.START)]).returncode == 0)

        rc, said = get(bulk, "docker:%s/lab/web" % at)
        want("there already", rc == 0 and "already" in said and
             "name=<other>" in said, said)
        rc, said = get(bulk, "%s/lab/web" % at, "name=web2")
        want("another name", rc == 0 and
             os.path.exists(os.path.join(bulk, "web2.tar.gz")), said)
        rc, said = get(bulk, "docker:%s/lab/shell" % at)
        want("a shell alone starts nothing", rc == 0 and
             "starts by itself" not in said, said)

        ref = "docker:%s/lab/web" % at
        with redirect_stderr(io.StringIO()):
            want("add cnt with docker:", cg.ready(ref, bulk) == "web" and
                 cg.ready(ref + ":arm", bulk) is None)
        for what, args, words in (
                ("no such image", ("docker:%s/lab/none" % at,),
                 "no such image, or not a public one"),
                ("another cpu", ("docker:%s/lab/web:arm" % at,),
                 "is not made for linux/amd64, but for linux/arm64"),
                ("no shell", ("docker:%s/lab/bare:1.0" % at,),
                 "holds no /bin/sh"),
                ("a user not known", ("docker:%s/lab/ghost" % at,),
                 "runs as ghost"),
                ("too many downloads", ("docker:%s/busy/one" % at,),
                 "wait an hour or take it from another registry"),
                ("an account", ("docker:%s/private/two" % at,),
                 "the registry asks for an account"),
                ("a manifest of before", ("docker:%s/lab/old" % at,),
                 "a manifest of an old kind, schema 1"),
                ("no image of a container", ("docker:%s/lab/chart" % at,),
                 "it holds application/vnd.cncf.helm"),
                ("a layer in zstd", ("docker:%s/lab/zst" % at,),
                 "a layer cannot be read" if sys.version_info >= (3, 14) else
                 "its layers are compressed by zstd"),
                ("a layer not the one said", ("docker:%s/lab/wrong" % at,),
                 "is not what the registry said"),
                ("a manifest not the one asked", ("docker:%s/lab/wrong@%s" % (
                    at, sha(b"x")),), "what the registry gave is not"),
                ("a bad name", ("docker:Bad/NAME",), "not the name of an"),
                ("a file not there", ("./none.tar",), "No such file"),
        ):
            rc, said = get(bulk, *args)
            want(what, rc == 1 and words in said, said)
        rc, said = get(bulk, "trixie", "name=x")
        want("name= of an image of the site", rc == 2, said)
        want("nothing half made", not [f for f in os.listdir(bulk)
                                       if f.startswith(".get_")],
             os.listdir(bulk))

        def archive(name, files):
            path = os.path.join(bulk, name)
            with tarfile.open(path, "w") as t:
                for n, data in files.items():
                    m = tarfile.TarInfo(n)
                    m.size = len(data)
                    t.addfile(m, io.BytesIO(data))
            return path

        conf = json.dumps(dict(CONFIG, rootfs={
            "diff_ids": [sha(ONE), sha(TWO)]})).encode()
        path = archive("saved.tar", {
            "c.json": conf, "1/layer.tar": ONE, "2/layer.tar": TWO,
            "manifest.json": json.dumps([{
                "Config": "c.json", "RepoTags": ["my/app:2.1"],
                "Layers": ["1/layer.tar", "2/layer.tar"]}]).encode()})
        rc, said = get(bulk, path)
        want("docker save", rc == 0 and
             os.path.exists(os.path.join(bulk, "app_2.1.tar.gz")), said)
        path = archive("bad.tar", {
            "c.json": conf, "1": ONE, "2": ONE, "manifest.json": json.dumps(
                [{"Config": "c.json", "Layers": ["1", "2"]}]).encode()})
        rc, said = get(bulk, path)
        want("docker save, a layer not its own", rc == 1 and
             "bad.tar: damaged, its layer 2" in said, said)
        path = archive("short.tar", {
            "c.json": conf, "1": ONE, "manifest.json": json.dumps(
                [{"Config": "c.json", "Layers": ["1", "2"]}]).encode()})
        rc, said = get(bulk, path)
        want("docker save, a layer missing", rc == 1 and
             "its layer 2 is missing" in said, said)
        blobs = {"blobs/" + d.replace(":", "/"): b for d, b in BLOBS.items()}
        blobs["blobs/" + sha(web).replace(":", "/")] = web
        path = archive("lab_oci.tar", dict(blobs, **{"index.json": json.dumps(
            {"manifests": [{"digest": sha(web)}]}).encode()}))
        rc, said = get(bulk, path)
        want("an oci archive", rc == 0 and
             os.path.exists(os.path.join(bulk, "lab_oci.tar.gz")), said)
        path = os.path.join(bulk, "root.tar")
        with open(path, "wb") as f:
            f.write(ONE)
        rc, said = get(bulk, path, "name=plain")
        want("a plain root file-system", rc == 0 and
             "starts by itself" not in said, said)
        mine = os.path.join(bulk, "mine.sh")
        with open(mine, "w") as f:
            f.write("#!/bin/sh\necho mine\n")
        for key, its in (("start", oci.START), ("init", oci.INIT)):
            rc, said = get(bulk, "docker:%s/lab/web" % at, "name=my" + key,
                           "%s=%s" % (key, mine))
            other = oci.INIT if its == oci.START else oci.START
            try:
                with tarfile.open(os.path.join(
                        bulk, "my%s.tar.gz" % key)) as t:
                    names = t.getnames()
                    script = t.extractfile(its).read().decode()
                    prog = t.extractfile(oci.PROGRAM)
                    good = prog.read().endswith(b"echo mine\n") and \
                        t.getmember(oci.PROGRAM).mode & 0o111
            except (OSError, KeyError) as err:
                names, script, good = [other], str(err), False
            want(key + "=<script>", rc == 0 and good and
                 other not in names and script.endswith(
                     "exec %s as 0:0 /%s\n" % (oci.AGENT, oci.PROGRAM)) and
                 "export PATH=/opt/bin:/usr/bin\n" in script and
                 " own /" in script, said + script)
        rc, said = get(bulk, path, "name=x", "start=" + path)
        want("start= not a script", rc == 1 and "#!" in said, said)
        rc, said = get(bulk, "trixie", "init=" + mine)
        want("init= of an image of the site", rc == 2, said)
        path = archive("not.tar", {"readme": b"x"})
        rc, said = get(bulk, path)
        want("a tar of anything", rc == 1 and "/bin/sh" in said, said)
        path = os.path.join(bulk, "cut.tar")
        with open(path, "wb") as f:
            f.write(ONE[:len(ONE) // 2])
        rc, said = get(bulk, path)
        want("a file cut short", rc == 1 and "cannot be read" in said, said)
        path = os.path.join(bulk, "header.tar")
        with open(path, "wb") as f:
            data = bytearray(ONE)
            with tarfile.open(fileobj=io.BytesIO(data)) as t:
                data[t.getmembers()[2].offset] ^= 1
            f.write(data)
        rc, said = get(bulk, path)
        want("a header damaged", rc == 1 and "damaged after" in said, said)

    for ref, name, base in (
            ("docker:nginx", "nginx", "registry-1.docker.io/v2/library/nginx"),
            ("docker:nginx:1.27-alpine", "nginx_1.27-alpine",
             "registry-1.docker.io/v2/library/nginx"),
            ("docker:grafana/grafana", "grafana",
             "registry-1.docker.io/v2/grafana/grafana"),
            ("docker.io/library/redis:7", "redis_7",
             "registry-1.docker.io/v2/library/redis"),
            ("ghcr.io/org/some/thing", "thing", "ghcr.io/v2/org/some/thing"),
            ("docker:quay.io/frrouting/frr:10.1", "frr_10.1",
             "quay.io/v2/frrouting/frr"),
            # two tags or two digests never give one name
            ("docker:jenkins/jenkins:2.479.2-lts-jdk17-alpine",
             "jenkins_2.479.2-lts-jdk17-alpine",
             "registry-1.docker.io/v2/jenkins/jenkins"),
            ("docker:nginx@sha256:0123456789abcdef", "nginx_0123456789ab",
             "registry-1.docker.io/v2/library/nginx")):
        r = oci.Registry(ref)
        want(ref, oci.wanted(ref) and r.name == name and
             r.base == "https://%s/" % base, (r.name, r.base))
    for ref in ("docker:", "docker::1.27", "docker:org/", "docker:Nginx"):
        try:
            want(ref, False, oci.Registry(ref).name)
        except oci.Refused:
            pass
    want("the names of the site", not any(map(oci.wanted, (
        "trixie", "frr_trixie", "trixie.qcow2", "trixie.tar.gz"))))

    if bad:
        print("check_oci:\n  " + "\n  ".join(bad))
        return 1
    print("check_oci: an image of a registry, of docker save, of podman save")
    return 0


if __name__ == "__main__":
    sys.exit(main())
