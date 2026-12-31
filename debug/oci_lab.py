"""oci_lab - a registry of images for check_oci.py and sub_docker_image.py:
BLOBS and MANIFESTS hold what it gives, to whoever comes with the token it
gives, its blobs by a redirection as docker hub; SEEN is what was asked; CUT
{digest: bytes} ends a blob there, once."""
import gzip
import hashlib
import http.server
import io
import json
import tarfile

BLOBS, MANIFESTS, SEEN, CUT = {}, {}, [], {}
PASSWD = b"root:x:0:0:root:/root:/bin/sh\nweb:x:101:102:w:/srv:/bin/sh\n"
GROUP = b"root:x:0:\nweb:x:102:\nmedia:x:44:web,other\n"


def sha(data):
    return "sha256:" + hashlib.sha256(data).hexdigest()


def blob(data):
    BLOBS[sha(data)] = data
    return {"digest": sha(data), "size": len(data),
            "mediaType": "application/vnd.oci.image.layer.v1.tar+gzip"}


def layer(*members):
    """(path, data or None for a directory, or a link, keys of TarInfo)"""
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as t:
        for path, data, keys in members:
            m = tarfile.TarInfo(path)
            m.type = tarfile.DIRTYPE if data is None else tarfile.REGTYPE
            m.mode = 0o755 if data is None else 0o644
            m.size = len(data or b"")
            for k, v in keys.items():
                setattr(m, k, v)
            t.addfile(m, io.BytesIO(data) if m.size else None)
    return out.getvalue()


def link(path, to, hard=False):
    return (path, b"", {"type": tarfile.LNKTYPE if hard else tarfile.SYMTYPE,
                        "linkname": to})


def image(config, *layers):
    conf = json.dumps(config).encode()
    return json.dumps({
        "schemaVersion": 2, "config": blob(conf),
        "layers": [blob(gzip.compress(l, mtime=0)) for l in layers]}).encode()


class Lab(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def give(self, body, code=200, **heads):
        self.send_response(code)
        for k, v in heads.items():
            self.send_header(k.replace("_", "-"), v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path
        if "/busy/" in path:
            return self.give(b"", 429)
        if "/private/" in path:
            return self.give(b"", 401, WWW_Authenticate='Basic realm="x"')
        auth = self.headers.get("Authorization")
        SEEN.append((path, auth, self.headers.get("Range")))
        here = "http://%s" % self.headers["Host"]
        if path.startswith("/token"):
            return self.give(b'{"token": "abc"}')
        if path.startswith("/cdn/"):
            body = BLOBS[path[len("/cdn/"):]]
            rng = self.headers.get("Range")
            at = int(rng[len("bytes="):-1]) if rng else 0
            self.send_response(206 if at else 200)
            self.send_header("Content-Length", str(len(body) - at))
            self.end_headers()
            end = CUT.pop(path[len("/cdn/"):], len(body))
            self.wfile.write(body[at:end])
            self.close_connection = end < len(body)
            return None
        if auth != "Bearer abc":
            return self.give(b"", 401, WWW_Authenticate=(
                'Bearer realm="%s/token",service="lab"' % here))
        if "/manifests/" in path:
            got = MANIFESTS.get(path.split("/v2/")[1])
            return self.give(got) if got else self.give(b"", 404)
        what = path.rsplit("/", 1)[1]
        if what not in BLOBS:
            return self.give(b"", 404)
        return self.give(b"", 307, Location="%s/cdn/%s" % (here, what))

    def log_message(self, *args):
        pass
