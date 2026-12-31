# Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later
"""cloonix get docker:nginx: an image of a registry, or of a file of docker
save or podman save, put in bulk for add cnt. No docker, no podman.

The layers are put one on the other in one tar.gz. /etc/cloonix_start in it is
the program of the image, its variables, its user and its directory: the first
program of the container starts it. /etc/cloonix_owners says who owns what
root does not own.

start=<script> is started by root in place of the program of the image.
init=<script> becomes the first program itself, for an image whose own init
wants to be it: it is /etc/cloonix_init then.
"""
import hashlib
import io
import json
import os
import re
import shlex
import stat
import sys
import tarfile
import urllib.error
import urllib.parse
import urllib.request

HUB = "registry-1.docker.io"
HUB_NAMES = ("docker.io", "index.docker.io", HUB)
AGENT = "/cloonixmnt/cnf_fs/cloonix-agent"
START = "etc/cloonix_start"
INIT = "etc/cloonix_init"
PROGRAM = "etc/cloonix_program"
OWNERS = "etc/cloonix_owners"
JSON_MAX = 8 << 20
MANIFESTS = ", ".join("application/vnd." + t for t in (
    "oci.image.index.v1+json", "docker.distribution.manifest.list.v2+json",
    "oci.image.manifest.v1+json", "docker.distribution.manifest.v2+json"))
# a program that reads its orders at a terminal: nothing to start
SHELLS = ("sh", "bash", "ash", "dash", "zsh", "fish")
BASE_DIRS = (("usr", 0o755), ("etc", 0o755), ("proc", 0o555), ("sys", 0o555),
             ("dev", 0o755), ("run", 0o755), ("tmp", 0o1777), ("root", 0o700),
             ("sbin", 0o755), ("var", 0o755), ("var/log", 0o755))
# what docker writes at each start, for an image that has it not
FILES = {"etc/hosts": b"127.0.0.1\tlocalhost\n::1\tlocalhost ip6-localhost\n",
         "etc/resolv.conf": b"nameserver 9.9.9.9\n"}


class Refused(Exception):
    """What stops the get of one image, said to the user."""


def own_only(path):
    """Anybody writes in bulk: a link, or a beginning of another user, is not
    gone on with."""
    try:
        st = os.lstat(path)
    except FileNotFoundError:
        return
    if st.st_uid != os.getuid() or not stat.S_ISREG(st.st_mode):
        os.unlink(path)


def wanted(asked):
    """docker:<image>, an address of a registry with its host, or a file."""
    first = asked.split("/", 1)[0]
    return asked.startswith("docker:") or is_file(asked) or \
        ("/" in asked and (("." in first and first.strip(".")) or ":" in first
                           or first == "localhost"))


def is_file(asked):
    return asked.endswith((".tar", ".tgz", ".tar.xz")) or \
        (asked.startswith(("/", "./", "../", "~/")))


def bulk_name(repo, tag):
    """nginx, or nginx_1.27 when a tag is asked"""
    name = repo.rsplit("/", 1)[-1]
    if tag and tag != "latest":
        name += "_" + tag.split(":")[-1]
    return re.sub(r"[^A-Za-z0-9_.-]", "_", name).lstrip("-.")[:50]


class Registry:
    """One image of a registry, read without an account."""

    def __init__(self, asked):
        ref = asked[len("docker:"):] if asked.startswith("docker:") else asked
        ref = ref.lstrip("/")
        host, _, repo = ref.partition("/")
        if not repo or not ("." in host or ":" in host or host == "localhost"):
            host, repo = HUB, ref
        elif host in HUB_NAMES:
            host = HUB
        repo, _, self.digest = repo.partition("@")
        repo, _, self.tag = repo.partition(":")
        if host == HUB and "/" not in repo:
            repo = "library/" + repo
        if not re.fullmatch(r"[a-z0-9._-]+(/[a-z0-9._-]+)*", repo):
            raise Refused("%s is not the name of an image, one is as nginx, "
                          "nginx:1.27, grafana/grafana or ghcr.io/org/name"
                          % asked)
        self.host, self.repo, self.token = host, repo, None
        near = re.match(r"(localhost|127\.[0-9.]+)(:\d+)?$", host)
        self.base = "%s://%s/v2/%s/" % ("http" if near else "https", host,
                                        repo)
        self.said = "%s/%s:%s" % ("docker.io" if host == HUB else host, repo,
                                  self.digest or self.tag or "latest")
        self.name = bulk_name(repo, self.tag or self.digest[:19])

    def sign_in(self, challenge):
        """The token a registry gives to anybody for a public image."""
        said = dict(re.findall(r'(\w+)="([^"]*)"', challenge or ""))
        if not said.get("realm", "").startswith(self.base.split("/")[0]):
            raise Refused("%s: the registry asks for an account" % self.said)
        ask = {"scope": said.get("scope", "repository:%s:pull" % self.repo)}
        if "service" in said:
            ask["service"] = said["service"]
        url = said["realm"] + "?" + urllib.parse.urlencode(ask)
        try:
            with urllib.request.urlopen(url, timeout=30) as r:
                got = json.loads(r.read(JSON_MAX))
        except urllib.error.HTTPError as err:
            raise Refused("%s: no such image, or not a public one (%s)"
                          % (self.said, err))
        self.token = got.get("token") or got.get("access_token")

    def open(self, path, start=0, accept=None):
        for again in (True, False):
            req = urllib.request.Request(self.base + path)
            if accept:
                req.add_header("Accept", accept)
            if start:
                req.add_header("Range", "bytes=%d-" % start)
            if self.token:
                # not given to the server a blob is redirected to
                req.add_unredirected_header("Authorization",
                                            "Bearer " + self.token)
            try:
                return urllib.request.urlopen(req, timeout=30)
            except urllib.error.HTTPError as err:
                if err.code == 401 and again:
                    self.sign_in(err.headers.get("WWW-Authenticate"))
                    continue
                if err.code in (401, 403, 404):
                    raise Refused("%s: no such image, or not a public one "
                                  "(%s)" % (self.said, err))
                if err.code == 429:
                    raise Refused("%s: the registry says too many downloads "
                                  "from this address, wait an hour or take "
                                  "it from another registry" % self.said)
                raise

    def json(self, path, digest=None):
        with self.open(path, accept=MANIFESTS) as r:
            data = r.read(JSON_MAX)
        if digest and digest_of(data) != digest:
            raise Refused("%s: what the registry gave is not %s"
                          % (self.said, digest))
        return json.loads(data)

    def manifest(self):
        got = self.json("manifests/" + (self.digest or self.tag or "latest"),
                        self.digest or None)
        if "manifests" in got:
            digest = for_this_cpu(got["manifests"], self.said)
            got = self.json("manifests/" + digest, digest)
        if "layers" not in got:
            raise Refused("%s: a manifest of an old kind, schema %s"
                          % (self.said, got.get("schemaVersion")))
        return got


def digest_of(data):
    return "sha256:" + hashlib.sha256(data).hexdigest()


def for_this_cpu(manifests, said):
    cpus = []
    for m in manifests:
        p = m.get("platform") or {}
        cpus.append("%s/%s" % (p.get("os"), p.get("architecture")))
        if cpus[-1] in ("linux/amd64", "None/None"):
            return m["digest"]
    raise Refused("%s is not made for linux/amd64, but for %s"
                  % (said, ", ".join(sorted(set(cpus)))))


class Saved:
    """The images of a file: docker save, podman save, an oci archive, or a
    plain root file-system as docker export gives."""

    def __init__(self, path):
        self.path = os.path.expanduser(path)
        self.said = os.path.basename(path)
        try:
            self.tar = tarfile.open(self.path)
        except (OSError, tarfile.TarError) as err:
            raise Refused("%s: %s" % (path, getattr(err, "strerror", None)
                                      or "not a tar archive"))

    def read(self, name):
        try:
            return self.tar.extractfile(name).read(JSON_MAX)
        except KeyError:
            return None

    def doc(self, name):
        got = self.read(name)
        if got is None:
            raise Refused("%s: %s is missing in it" % (self.said, name))
        return json.loads(got)

    def blob(self, digest):
        return "blobs/" + digest.replace(":", "/")

    def images(self):
        """(name in bulk, config, the layers as members of the archive)"""
        stem = os.path.basename(self.path).split(".tar")[0]
        stem = bulk_name(stem[:-4] if stem.endswith(".tgz") else stem, "")
        listed = self.read("manifest.json")
        if listed:
            for m in json.loads(listed):
                tag = (m.get("RepoTags") or [""])[0]
                repo, _, ver = tag.rpartition(":")
                yield (bulk_name(repo, ver) if repo else stem,
                       self.doc(m["Config"]), m["Layers"])
            return
        index = self.read("index.json")
        if index:
            digest = for_this_cpu(json.loads(index)["manifests"], self.said)
            m = self.doc(self.blob(digest))
            if "manifests" in m:
                digest = for_this_cpu(m["manifests"], self.said)
                m = self.doc(self.blob(digest))
            yield (stem, self.doc(self.blob(m["config"]["digest"])),
                   [self.blob(l["digest"]) for l in m["layers"]])
            return
        yield stem, {}, [None]

    def open_layer(self, name):
        if name is None:
            return open(self.path, "rb")
        try:
            return self.tar.extractfile(name)
        except KeyError:
            raise Refused("%s: its layer %s is missing" % (self.said, name))

    def check(self, config, layers):
        """The config says the sha256 of each layer."""
        ids = (config.get("rootfs") or {}).get("diff_ids") or []
        for name, digest in zip(layers, ids):
            got = hashlib.sha256()
            with self.open_layer(name) as raw, layer_tar(raw, self.said) as t:
                t.fileobj.seek(0)
                for block in iter(lambda: t.fileobj.read(1 << 20), b""):
                    got.update(block)
            if digest != "sha256:" + got.hexdigest():
                raise Refused("%s: damaged, its layer %s is not what its "
                              "config says" % (self.said, name))


def layer_tar(raw, said):
    try:
        return tarfile.open(fileobj=raw, mode="r:*")
    except tarfile.TarError as err:
        raw.seek(0)
        if raw.read(4) == b"\x28\xb5\x2f\xfd":
            raise Refused("%s: its layers are compressed by zstd, the python "
                          "of this machine reads it from version 3.14 only"
                          % said)
        raise Refused("%s: a layer cannot be read: %s" % (said, err))


def plain(path):
    """./etc/x, /etc/x and etc//x are etc/x"""
    return os.path.normpath("/" + path).lstrip("/")


class Tree:
    """What the layers make once one on the other: {path: (layer, place in
    the layer, member)}."""

    def __init__(self):
        self.at = {}
        self.kids = {}

    def real(self, path):
        """The path with the links of its directories followed."""
        done, todo, hops = [], path.split("/"), 0
        while len(todo) > 1:
            part = todo.pop(0)
            if part in ("", "."):
                continue
            if part == "..":
                del done[-1:]
                continue
            here = self.at.get("/".join(done + [part]))
            if here and here[2].issym() and hops < 40:
                hops += 1
                to = here[2].linkname
                if to.startswith("/"):
                    done = []
                todo = to.strip("/").split("/") + todo
            else:
                done.append(part)
        return "/".join(done + todo)

    def forget(self, path, itself=True):
        for kid in list(self.kids.get(path, ())):
            self.forget(kid)
        if itself:
            self.kids.pop(path, None)
            if self.at.pop(path, None):
                self.kids.get(os.path.dirname(path), set()).discard(path)

    def put(self, path, layer, place, member):
        old = self.at.get(path)
        if old and not (old[2].isdir() and member.isdir()):
            self.forget(path)
        self.at[path] = (layer, place, member)
        while path:
            up = os.path.dirname(path)
            self.kids.setdefault(up, set()).add(path)
            path = up

    def add_layer(self, layer, members):
        found, gone = [], []
        for place, m in enumerate(members):
            path = plain(m.name)
            base = os.path.basename(path)
            if base.startswith(".wh."):
                gone.append((os.path.dirname(path), base[len(".wh."):]))
            elif path and not (m.ischr() or m.isblk()):
                found.append((path, place, m))
        # what a layer takes away is of the layers under it
        for where, what in gone:
            if what == ".wh..opq":
                self.forget(self.real(where + "/x")[:-2], False)
            elif not what.startswith(".wh."):
                self.forget(self.real(where + "/" + what))
        for path, place, m in found:
            self.put(self.real(path), layer, place, m)


def merge(layers, out, extra, said, tell):
    """layers: functions that open one, the lowest first. extra(tree, texts)
    gives what is put on top of them. out is written as a tar.gz."""
    tree, texts = Tree(), {}
    keep = ("etc/passwd", "etc/group", *FILES)
    for i, opened in enumerate(layers):
        tell("reading", i, len(layers))
        with opened() as raw, layer_tar(raw, said) as tar:
            members = []
            for m in tar:
                members.append(m)
                path = plain(m.name)
                if path in keep and m.isreg():
                    texts[path] = tar.extractfile(m).read(JSON_MAX)
            # tarfile takes a header that is damaged for the end, silent
            tar.fileobj.seek(tar.offset)
            if tar.fileobj.read(tarfile.BLOCKSIZE).strip(b"\0"):
                raise Refused("%s: damaged after %s" % (said, path))
        tree.add_layer(i, members)
    added = extra(tree, texts)
    with tarfile.open(out, "w:gz", compresslevel=1,
                      format=tarfile.PAX_FORMAT) as made:
        for i, opened in enumerate(layers):
            tell("writing", i, len(layers))
            mine = {place: path for path, (layer, place, _) in tree.at.items()
                    if layer == i}
            with opened() as raw, layer_tar(raw, said) as tar:
                write_layer(tar, tree, i, mine, made)
        for m, data in added:
            made.addfile(m, io.BytesIO(data) if data else None)
    made = {m.name for m, _ in added} & {START, INIT}
    return tree, made.pop() if made else None


def write_layer(tar, tree, layer, mine, made):
    """The members of a layer that no layer above took away."""
    first = {}
    for place, m in enumerate(tar):
        path = mine.get(place)
        if path is None:
            continue
        new = tarfile.TarInfo(path)
        new.mode, new.mtime, new.type = m.mode, m.mtime, m.type
        new.uid, new.gid, new.linkname = m.uid, m.gid, m.linkname
        data = None
        if m.islnk():
            to = plain(m.linkname)
            held = tree.at.get(tree.real(to))
            if held and held[0] == layer and plain(held[2].name) == to:
                new.linkname = tree.real(to)
            elif to in first:
                new.linkname = first[to]
            else:
                # the file it is a link to is gone: it is the file
                first[to] = path
                try:
                    data = tar.extractfile(m)
                except KeyError:
                    raise Refused("a link of its layer leads to no file: %s"
                                  % path)
                new.type = tarfile.REGTYPE
                new.size = data.seek(0, os.SEEK_END)
                data.seek(0)
        elif m.isreg():
            new.type, new.size = tarfile.REGTYPE, m.size
            data = tar.extractfile(m)
        if new.isreg():
            # of no effect in a container; in bulk, any user of the host could
            # run it as the one who unpacked it
            new.mode &= ~(stat.S_ISUID | stat.S_ISGID)
        made.addfile(new, data)


def user_of(asked, texts):
    """(uid, gid, the other groups, home) of USER"""
    def lines(path):
        text = texts.get(path, b"").decode("utf-8", "replace")
        return [l.split(":") for l in text.splitlines() if l.count(":") > 2]
    user, _, group = (asked or "0").partition(":")
    uid, gid, home, more = None, 0, "/", []
    if user.isdigit():
        uid = int(user)
    for w in lines("etc/passwd"):
        if len(w) > 5 and w[2].isdigit() and w[3].isdigit() and \
                user in (w[0], w[2]):
            uid, gid, home = int(w[2]), int(w[3]), w[5] or "/"
            more = [g[2] for g in lines("etc/group")
                    if w[0] in g[3].split(",") and g[2].isdigit()]
            break
    if uid is None:
        raise Refused("its program runs as %s, whom its /etc/passwd does not "
                      "know" % user)
    for g in lines("etc/group"):
        if group and group == g[0]:
            group = g[2]
    if group.isdigit():
        gid = int(group)
    return uid, gid, more, home


def start_script(conf, texts, said, run):
    """What starts the program of the image, or None when it has none."""
    words = (conf.get("Entrypoint") or []) + (conf.get("Cmd") or [])
    if not words or (os.path.basename(words[0]) in SHELLS and len(words) == 1):
        return None
    uid, gid, more, home = user_of(conf.get("User"), texts)
    lines = ["#!/bin/sh", "# the program of %s, by cloonix get" % said]
    env = [v.partition("=") for v in conf.get("Env") or []]
    if not any(name == "HOME" for name, _, _ in env):
        env.append(("HOME", "=", home))
    lines += ["export %s=%s" % (name, shlex.quote(value))
              for name, _, value in env
              if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name)]
    where = conf.get("WorkingDir") or "/"
    lines += ["# what startup_env= gave wins",
              "read -r E < /cloonixmnt/cnf_fs/startup_env",
              "set -f; for v in $E; do export \"$v\"; done; set +f",
              "# as docker: its own name known",
              "read -r H < /proc/sys/kernel/hostname",
              "echo \"127.0.1.1 $H\" >> /etc/hosts"]
    if run:
        lines += ["# /run comes empty in a container",
                  "mkdir -p " + " ".join(shlex.quote("/" + p) for p in run)]
    lines += ["%s own /%s" % (AGENT, OWNERS),
              "echo 0 > /proc/sys/net/ipv4/ip_unprivileged_port_start"]
    if where != "/":
        lines.append("mkdir -p %s && cd %s" % ((shlex.quote(where),) * 2))
    lines.append("exec %s as %s %s" % (
        AGENT, ",".join(["%d:%d" % (uid, gid)] + more),
        " ".join(shlex.quote(w) for w in words)))
    return "\n".join(lines) + "\n"


def on_top(conf, said, own=None):
    """extra of merge: what docker makes at the start of a container, and the
    files of cloonix. own: ("start" or "init", the script of the user)"""
    def member(path, mode, kind=tarfile.REGTYPE, data=b""):
        m = tarfile.TarInfo(path)
        m.mode, m.type, m.size = mode, kind, len(data)
        return m, data

    def extra(tree, texts):
        if tree.real("bin/sh") not in tree.at:
            raise Refused("%s holds no /bin/sh, and cloonix starts a "
                          "container by it: look for a tag of this image "
                          "made on alpine or debian" % said)
        made = [member(p, mode, tarfile.DIRTYPE) for p, mode in BASE_DIRS
                if tree.real(p) not in tree.at]
        for path in conf.get("Volumes") or {}:
            path = tree.real(path.strip("/"))
            if path and path not in tree.at:
                made.append(member(path, 0o755, tarfile.DIRTYPE))
        made += [member(path, 0o644, data=text)
                 for path, text in FILES.items() if not texts.get(path)]
        runs = conf
        if own:
            made.append(member(PROGRAM, 0o755, data=own[1]))
            runs = dict(conf, Entrypoint=["/" + PROGRAM], Cmd=[], User="0")
        script = start_script(runs, texts, said, sorted(
            p for p, (_, _, m) in tree.at.items()
            if p.startswith("run/") and m.isdir()))
        if script:
            owners = "".join(
                "%d %d %o /%s\n" % (m.uid, m.gid, stat.S_IMODE(m.mode), path)
                for path, (_, _, m) in sorted(tree.at.items())
                if (m.uid or m.gid) and "\n" not in path)
            made.append(member(OWNERS, 0o644,
                               data=owners.encode("utf-8", "surrogateescape")))
            made.append(member(INIT if own and own[0] == "init" else START,
                               0o755,
                               data=script.encode("utf-8", "surrogateescape")))
        return made
    return extra


def lacks(tree):
    """The usual commands the image has not."""
    have = {os.path.basename(p) for p in tree.at
            if os.path.dirname(p) in ("bin", "sbin", "usr/bin", "usr/sbin",
                                      "usr/local/bin")}
    return [c for c in ("bash", "ping", "tcpdump") if c not in have]


def say(name, conf, tree, starts, bulk):
    ports = sorted(conf.get("ExposedPorts") or {})
    print("%s is in %s: cloonix cli <net> add cnt <name> eth=1 %s"
          % (name, bulk, name))
    if starts:
        print("its program starts by itself%s; what it says is in "
              "%s of the container"
              % (", on port " + ", ".join(ports) if ports else "",
                 "/cloonixmnt/tmp/cloonix_sbin_init.log" if starts == INIT
                 else "/var/log/cloonix_start.log"))
    no = lacks(tree)
    if no:
        print("inside, it has no %s" % ", no ".join(no))


def told(name):
    tty = sys.stderr.isatty()

    def tell(what, i, nb):
        if tty:
            sys.stderr.write("\r%s  %s layer %d of %d   %s" % (
                name, what, i + 1, nb,
                "\n" if what == "writing" and i + 1 == nb else ""))
    return tell


def build(name, config, layers, said, bulk, own):
    """bulk/<name>.tar.gz, at once when it is whole."""
    conf = config.get("config") or {}
    out = os.path.join(bulk, ".get_%s.tar.gz" % name)
    own_only(out)
    try:
        tree, starts = merge(layers, out, on_top(conf, said, own), said,
                             told(name))
        os.chmod(out, 0o644)
        os.replace(out, os.path.join(bulk, name + ".tar.gz"))
    finally:
        if os.path.exists(out):
            os.unlink(out)
    say(name, conf, tree, starts, bulk)


def from_file(asked, name, bulk, free, own=None):
    """free(name) refuses a name that bulk holds already."""
    saved = Saved(asked)
    for its, config, layers in saved.images():
        its = name or its
        free(its)
        saved.check(config, layers)
        build(its, config, [lambda l=l: saved.open_layer(l) for l in layers],
              saved.said, bulk, own)
        if name:
            return


def from_registry(asked, name, bulk, free, room_for, download, sha256_of,
                  own=None):
    reg = Registry(asked)
    name = name or reg.name
    free(name)
    print(reg.said, flush=True)
    man = reg.manifest()
    digest = man["config"]["digest"]
    config = reg.json("blobs/" + digest, digest)
    # the layers, then the image made of them
    room_for(2 * sum(l.get("size", 0) for l in man["layers"]), bulk, name)
    parts = []
    for i, layer in enumerate(man["layers"]):
        kind = layer.get("mediaType", "")
        if "tar" not in kind and "layer" not in kind:
            raise Refused("%s is not an image of a container, it holds %s"
                          % (reg.said, kind))
        digest = layer["digest"]
        part = os.path.join(bulk, ".get_" + digest.split(":")[-1][:24])
        parts.append(part)
        own_only(part)
        path = "blobs/" + digest
        for last in (False, True):
            if not (os.path.exists(part) and
                    "sha256:" + sha256_of(part) == digest):
                download(path, part, "%s %d of %d" % (
                    name, i + 1, len(man["layers"])), bulk, reg.open)
            if "sha256:" + sha256_of(part) == digest:
                break
            os.unlink(part)
            if last:
                raise Refused("%s: the layer %s is not what the registry "
                              "said" % (reg.said, digest))
    try:
        build(name, config, [lambda p=p: open(p, "rb") for p in parts],
              reg.said, bulk, own)
    finally:
        for part in set(parts):
            os.unlink(part)
