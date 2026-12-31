# cloonix_client.py -- the client: what cloonix, beside it, runs. A module, so
# that python keeps it compiled and does not read it again at each command.

import _thread
import binascii
import errno
import os
import struct
import sys
import time
# json, re, select, shlex, signal, threading: where they serve, a command that
# does without them starts sooner. For the same reason the C parts of socket and
# hmac where python has them: what the modules add is a sixth of a command.
try:
    import _socket as socket
except ImportError:
    import socket
try:
    from _hashlib import compare_digest, hmac_digest
except ImportError:
    from hmac import compare_digest, digest as hmac_digest

# where this file is, and the others beside it, also when reached by a link
HERE = os.path.dirname(os.path.realpath(__file__))
# there in a toy
TOY_CNF = os.path.join(HERE, "..", "config", "box.cnf")
NOT_READABLE = (
    "%s.py is there but not readable by this shell: it is limited\n"
    "to the group cloonix, and a session opened before you were added\n"
    "to that group does not have it. Log out and in again, or run:\n"
    "newgrp cloonix")

def cfg_version(text):
    for line in text.split("\n"):
        key, eq, val = line.partition("=")
        if eq and key.strip() == "CLOONIX_VERSION" and val.split():
            return val.split()[0]
    return "unknown"

CFG_VERSION = "?"

def parse_cfg(text):
    """Return {net_name: {key: value}} from a cloonix.cfg body."""
    nets = {}
    for net in text.split("CLOONIX_NET")[1:]:
        head, _, block = net.partition("{")
        block, end, _ = block.partition("}")
        colon, *name = head.replace(":", ": ", 1).split() or [""]
        if colon != ":" or len(name) != 1 or not end:
            continue
        entry = {}
        for line in block.splitlines():
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            parts = line.split(None, 1)
            if len(parts) == 2:
                key, val = parts
                entry[key] = val.strip()
        if entry:
            nets[name[0]] = entry
    return nets

def load_config(explicit=None):
    """The nets of cloonix_config.py, or of the file --cfg names.

    Returns (nets, where they came from). No config is not fatal: -s names a
    server itself, and every verb that needs a net says what is missing."""
    global CFG_VERSION
    nets, origin = {}, "none"
    # read, not imported: python would compile it at each command
    try:
        with open(os.path.join(HERE, "cloonix_config.py"),
                  encoding="utf-8", errors="replace") as f:
            text = f.read()
        nets = parse_cfg(text)
        origin = "cloonix_config.py"
        CFG_VERSION = cfg_version(text)
    except PermissionError:
        raise SystemExit(NOT_READABLE % "cloonix_config")
    except FileNotFoundError:
        pass
    if explicit:
        if not os.path.isfile(explicit):
            raise SystemExit("no such config file: %s" % explicit)
        try:
            with open(explicit, "r") as f:
                text = f.read()
        except (OSError, UnicodeDecodeError) as err:
            raise SystemExit("cannot read %s: %s" % (explicit, err))
        given = parse_cfg(text)
        if not given:
            raise SystemExit("%s holds no net, it is no cloonix.cfg" % explicit)
        nets.update(given)
        origin = explicit
        CFG_VERSION = cfg_version(text)
    return nets, origin

def plain(host):
    """A name of ascii letters as bytes: python then has no idna to load."""
    try:
        return host.encode("ascii")
    except UnicodeError:
        return host

def resolve(net, nets, override=None):
    """(ip, port, passwd) for a net name, or from a host:port:passwd string."""
    if override:
        bits = override.split(":")
        if len(bits) != 3 or not bits[1].isdecimal():
            raise SystemExit("-s wants host:port:passwd, the port a number")
        return bits[0], int(bits[1]), bits[2]
    if not nets:
        raise SystemExit(
            "no configuration: cloonix_config.py is not beside this client.\n"
            "It carries the nets, their ports and their passwords, and the\n"
            "install puts it with the client. Copy it there, or name\n"
            "another with --cfg, or give the server with -s host:port:passwd.")
    if net not in nets:
        raise SystemExit("unknown net '%s' (known: %s)"
                         % (net, ", ".join(sorted(nets))))
    e = nets[net]
    try:
        return e["cloonix_ip"], int(e["cloonix_port"]), e["cloonix_passwd"]
    except (KeyError, ValueError):
        raise SystemExit("net '%s' is missing ip, port or passwd" % net)
MSG_DIGEST_LEN = 32
HDR = 16 + MSG_DIGEST_LEN                  # doorways_header_size() == 48
MAX_BUF = 50000                            # MAX_DOORWAYS_BUF_LEN
MAX_ANSWER = 10000000                      # MAX_SIZE_BIGGEST_MSG
DATA_ROOM = MAX_BUF - HDR - 5              # a message of scp, a whole frame

# Must match glob_wire.h (CLOONIX_WIRE_VERSION and the enums below);
# debug/check_wire.sh checks it.
CLOONIX_WIRE_VERSION = 87

DOORS_TYPE_SWITCH = 104                    # doors_type_switch
DOORS_TYPE_DBSSH = 107                     # doors_type_dbssh
DOORS_VAL_NONE = 202                       # doors_val_none
DOORS_VAL_C2C = 201                        # doors_val_c2c
DOORS_VAL_INIT_LINK = 204                  # doors_val_init_link
DOORS_VAL_LINK_OK = 205                    # doors_val_link_ok
DOORS_VAL_LINK_KO = 206                    # doors_val_link_ko
# The leg request has a mandatory cookie field, and doorways drops its first 4
# characters before relaying it.
CXP_COOKIE = "0000cxp"

# DOORS_UNSIGNED of glob_wire.h, at the end of the first frame on the socket of
# this machine, signed as ever; what follows then has zeros for signature.
UNSIGNED = b"\0unsigned"
NO_HMAC = bytes(MSG_DIGEST_LEN)

JSON_MAGIC = b"\xca\xfe\xde\xca\xca\xfe\xde\xca"

class JsonHow:
    """What the scanner of json asks of its decoder."""
    strict, parse_float, parse_int = True, float, int
    object_hook = object_pairs_hook = parse_constant = None

def json_text(obj):
    """An object as the wire has it, by the C part of json, the module loading
    re, a tenth of a command; by json where python has no such part."""
    try:
        from _json import encode_basestring_ascii, make_encoder
        return "".join(make_encoder(None, None, encode_basestring_ascii, None,
                                    ":", ",", False, False, True)(obj, 0))
    except Exception:
        import json
        return json.dumps(obj, separators=(",", ":"))

def json_object(text):
    """The reverse, a ValueError on what is no json."""
    try:
        from _json import make_scanner
        obj, end = make_scanner(JsonHow)(text, 0)
        if end == len(text):
            return obj
    except Exception:
        pass
    import json
    return json.loads(text)

def json_message(body):
    """The object of a message of the server. The records of a capture, 43 kB
    of base64 at its end, are cut out before: no json is read in them."""
    at = body.find(b'"data":"', 0, 400) + 8
    if at > 8 and body.startswith(b'{"fctident":"pcap_traffic",') and \
       body.endswith(b'"}') and body.find(b'"', at) == len(body) - 2 and \
       b"\\" not in body:
        obj = json_object(body[:at].decode("utf-8", "replace") + '"}')
        obj["data"] = str(memoryview(body)[at:-2], "utf-8", "replace")
        return obj
    return json_object(body.decode("utf-8", "replace"))

def json_print(obj):
    import json
    print(json.dumps(obj, indent=2, sort_keys=True))

def hmac_key(passwd):
    return passwd.encode()[:MSG_DIGEST_LEN].ljust(MSG_DIGEST_LEN, b"\0")

def frame(passwd, payload, tid=0, type_=DOORS_TYPE_SWITCH,
          val=DOORS_VAL_NONE, nb_pkt=1, signed=True):
    if isinstance(payload, str):
        payload = payload.encode()
    digest = hmac_digest(hmac_key(passwd), payload, "sha256") if signed \
        else NO_HMAC
    return (b"\xca\xfe"
            + struct.pack(">HIHHH", tid & 0xFFFF, len(payload),
                          type_ & 0xFFFF, val & 0xFFFF, nb_pkt & 0xFFFF)
            + digest + b"\xde\xca" + payload)

def unframe(buf, passwd, check=True):
    """(consumed, tid, type, val, payload) or (0, ...) when incomplete."""
    if len(buf) < HDR:
        return 0, None, None, None, None
    if buf[0] != 0xCA or buf[1] != 0xFE:
        raise IOError("bad doorways magic %02x%02x" % (buf[0], buf[1]))
    tid, ln, type_, val, _nb = struct.unpack(">HIHHH", buf[2:14])
    if buf[46] != 0xDE or buf[47] != 0xCA:
        raise IOError("bad doorways header tail")
    if ln > MAX_BUF:
        raise IOError("doorways length %d out of range" % ln)
    if len(buf) < HDR + ln:
        return 0, None, None, None, None
    payload = buf[HDR:HDR + ln]
    if check:
        want = hmac_digest(hmac_key(passwd), payload, "sha256")
        if not compare_digest(want, bytes(buf[14:46])):
            raise IOError("doorways hmac mismatch: wrong cloonix_passwd?")
    return HDR + ln, tid, type_, val, payload

def tcp_connect(ip, port, timeout):
    """The kernel keeps the port of this end a minute after its close, and
    may have picked the doors port of a net: SO_REUSEADDR lets it start."""
    why = None
    for family, kind, proto, _, addr in socket.getaddrinfo(
            plain(ip), port, type=socket.SOCK_STREAM):
        try:
            sock = socket.socket(family, kind, proto)
        except OSError as err:
            # a kernel without ipv6: the next address
            why = err
            continue
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.settimeout(timeout)
        try:
            sock.connect(addr)
            return sock
        except OSError as err:
            sock.close()
            why = err
    raise why

def local_connect(ip, port, timeout):
    """The socket of a net of this machine and of this user, that proxymous
    names by its doors port: the same frames, no tls and no relay. None for
    another net, or when CLOONIX_REQUIRE_TLS=1 asks for tls."""
    if os.environ.get("CLOONIX_REQUIRE_TLS") == "1":
        return None
    try:
        nets = [n for n in os.listdir("/dev/shm") if n.startswith("cloonix_")]
    except OSError:
        return None
    for name in nets:
        path = "/dev/shm/%s/doors_%d.sock" % (name, port)
        if not os.path.lexists(path):
            continue
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(timeout)
        try:
            if os.stat(os.path.dirname(path)).st_uid == os.getuid() and \
                    of_this_machine(ip):
                sock.connect(path)
                return sock
        except OSError:
            pass
        sock.close()
    return None

def tls_connect(ip, port, timeout):
    """The doors tcp socket, wrapped in tls, its certificate not verified: the
    hmac of every frame authenticates. A server that closes on the hello has no
    tls: spoken to again in clear, said on stderr, unless CLOONIX_REQUIRE_TLS=1
    refuses."""
    why, ctx = "", None
    for attempt in (1, 2):
        sock = tcp_connect(ip, port, timeout)
        if not ctx:
            # as long as a command to load, for a distant net that is there
            import ssl
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
        try:
            return ctx.wrap_socket(sock)
        except socket.timeout:
            sock.close()
            raise
        except (ssl.SSLEOFError, ConnectionResetError, BrokenPipeError):
            sock.close()
            why = "closed the socket on the client hello"
            break
        except (ssl.SSLError, OSError) as err:
            sock.close()
            why = str(err)
    if os.environ.get("CLOONIX_REQUIRE_TLS") == "1":
        raise IOError("%s:%d does not speak tls (%s) and CLOONIX_REQUIRE_TLS=1 "
                      "refuses an unencrypted connection" % (ip, port, why))
    sys.stderr.write("cloonix: %s:%d does not speak tls (%s), the connection "
                     "is not encrypted\n" % (ip, port, why))
    return tcp_connect(ip, port, timeout)

class Doorways:
    """A client leg of the cloonix doorways tcp port."""

    def __init__(self, ip, port, passwd, timeout=15):
        self.passwd = passwd
        self.timeout = timeout
        self.nb_pkt = 0
        self.quiet = False
        self.buf = bytearray()
        self.signed = True
        self.sock = local_connect(ip, port, timeout)
        self.local = bool(self.sock)
        if not self.sock:
            self.sock = tls_connect(ip, port, timeout)
        self.sock.settimeout(timeout)
        self._open_link()

    def _open_link(self):
        """The answer is doors_val_link_ok; a close is a wrong password, or a
        server that stops."""
        self.send_raw(b"OK" + UNSIGNED * self.local, val=DOORS_VAL_INIT_LINK)
        self.sock.settimeout(min(5, self.sock.gettimeout() or 5))
        try:
            got = self.recv()
        finally:
            self.sock.settimeout(self.timeout)
        if self.quiet:
            raise IOError("the server took the connection and says nothing")
        if got is None:
            raise IOError("the server closed the connection right after the "
                          "link request: a WRONG PASSWORD, or it is stopping")
        _type, val, _payload = got
        if val == DOORS_VAL_LINK_KO:
            raise IOError("the server refused the link")

    def send_raw(self, payload, tid=0, type_=DOORS_TYPE_SWITCH,
                 val=DOORS_VAL_NONE):
        """A frame holds MAX_BUF - HDR bytes: a longer payload goes in
        several, put back together by the server."""
        if isinstance(payload, str):
            payload = payload.encode()
        room = MAX_BUF - HDR
        for i in range(0, max(len(payload), 1), room):
            self.nb_pkt = 1 if self.nb_pkt >= 0xFFFF else self.nb_pkt + 1
            self.sock.sendall(frame(self.passwd, payload[i:i + room], tid,
                                    type_, val, self.nb_pkt, self.signed))

    def send_json(self, obj, val=DOORS_VAL_NONE):
        self.send_raw(JSON_MAGIC + json_text(obj).encode(), val=val)

    def recv(self):
        """Next (type, val, payload), None for a close, or for a timeout and
        then quiet is True."""
        self.quiet = False
        while True:
            if self.local and self.signed and len(self.buf) >= HDR:
                self.signed = self.buf[14:46] != NO_HMAC
            consumed, _tid, type_, val, payload = unframe(
                self.buf, self.passwd, self.signed)
            if consumed:
                del self.buf[:consumed]
                return type_, val, payload
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                self.quiet = True
                return None
            if not chunk:
                return None
            self.buf += chunk

    def recv_json(self):
        """Next json message, skipping link keepalives: one longer than a
        frame comes in several, all full but the last."""
        body = b""
        while True:
            got = self.recv()
            if got is None:
                return None
            _type, val, payload = got
            if val in (DOORS_VAL_INIT_LINK, DOORS_VAL_LINK_OK):
                continue
            if val == DOORS_VAL_LINK_KO:
                raise IOError("server refused the link (bad password?)")
            body += payload
            if len(payload) == MAX_BUF - HDR and len(body) < MAX_ANSWER:
                continue
            try:
                return json_message(body)
            except ValueError:
                return {"raw": body.decode("utf-8", "replace")}

    def no_timeout(self):
        """A quiet command is at work, not stuck."""
        self.sock.settimeout(None)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

ENDP_ETHV = 15
FLAG_PERSISTENT    = 0x00001
FLAG_NO_REBOOT     = 0x00040
FLAG_ADDED_CDROM   = 0x00080
FLAG_ADDED_DISK    = 0x00100
FLAG_NO_QEMU_GA    = 0x00200

def eth_table(nb_eth, macs=None):
    """The eth_table of n interfaces; macs is {index: [6 bytes]} of mac_addr=,
    the others get a random one of the server."""
    macs = macs or {}
    return [{"endp_type": ENDP_ETHV, "randmac": 0 if macs.get(i) else 1,
             "ifname": "noname", "mac": macs.get(i) or [0, 0, 0, 0, 0, 0]}
            for i in range(nb_eth)]

def parse_mac_addr(spec, nb_eth):
    """'eth0:aa:bb:cc:dd:ee:ff' -> (0, [0xaa, ...]), the way lst prints it."""
    head, _, rest = spec.partition(":")
    if not head.startswith("eth") or not head[3:].isdecimal():
        raise SystemExit("mac_addr= wants eth<n>:<6 bytes>, got '%s'" % spec)
    idx = int(head[3:])
    if idx >= nb_eth:
        raise SystemExit("mac_addr=%s names an interface this machine has "
                         "not got: eth= gives %d" % (spec, nb_eth))
    try:
        mac = [int(b, 16) for b in rest.split(":")]
    except ValueError:
        raise SystemExit("mac_addr= wants hex bytes, got '%s'" % spec)
    if len(mac) != 6 or any(b > 0xFF or b < 0 for b in mac):
        raise SystemExit("mac_addr= wants 6 bytes, got '%s'" % spec)
    if mac[0] & 1 or not any(mac):
        raise SystemExit("mac_addr=%s: the mac of an interface is not all "
                         "zero, and its first byte is even, an odd one is a "
                         "multicast" % spec)
    return idx, mac

def parse_kv(args):
    """({key: its values, a key may repeat}, the --flags, the other words)"""
    kv, flags, rest = {}, [], []
    for a in args:
        if "=" in a and (a[:1] != "-" or a[:2] == "--"):
            k, _, v = a.partition("=")
            kv.setdefault(k, []).append(v)
        else:
            (flags if a.startswith("--") else rest).append(a)
    return kv, flags, rest

MAX_PUBLISH = 16

def build_nat_ports(kv):
    """The publish= values of a nat, as the one string sent."""
    given = kv.get("publish", [])
    if any(w.lower() == "none" for w in given):
        if len(given) > 1:
            sys.exit("publish=none takes the ports away, so it cannot be "
                     "given beside one")
        return "none"
    out = []
    for spec in given:
        body, _, proto = spec.partition("/")
        proto = (proto or "tcp").lower()
        words = body.split(":")
        addr = words.pop(0) if len(words) == 3 else ""
        if proto not in ("tcp", "udp"):
            sys.exit("publish=%s: the protocol is tcp or udp, not %r"
                     % (spec, proto))
        if len(words) != 2 or not all(w.isdecimal() for w in words):
            sys.exit("publish=%s: expected [address:]hostport:guestport, the "
                     "way\n  docker publishes one:  publish=8080:80 or "
                     "publish=127.0.0.1:8080:80" % spec)
        if addr:
            try:
                socket.inet_pton(socket.AF_INET, addr)
            except OSError:
                sys.exit("publish=%s: %s is not an ipv4 address of the host"
                         % (spec, addr))
        host, guest = int(words[0]), int(words[1])
        for port in (host, guest):
            if not 1 <= port <= 65535:
                sys.exit("publish=%s: %d is not a port" % (spec, port))
        out.append(":".join([proto] + ([addr] if addr else []) +
                            [str(host), str(guest)]))
    if len(out) > MAX_PUBLISH:
        sys.exit("publish= given %d times; %d is the most a nat takes"
                 % (len(out), MAX_PUBLISH))
    return ",".join(out) if out else "none"

def one(kv, key, default=""):
    """The last value given for a key, or the default."""
    got = kv.get(key)
    return got[-1] if got else default

def every(kv, key):
    """The values given for a key that is a list, all of them, in order."""
    return " ".join(kv.get(key, []))

def refuse_unknown(kind, kv, flags, known_kv, known_flags):
    """Refuse a word that would be dropped."""
    bad = ([k + "=" for k in kv if k not in known_kv]
           + [f for f in flags if f not in known_flags])
    if bad:
        raise SystemExit("add %s does not take %s\n"
                         "it takes: %s"
                         % (kind, " ".join(sorted(bad)),
                            " ".join(sorted([k + "=" for k in known_kv]
                                            + known_flags))))

# what the server holds of each, glob_common.h and rpc_clownix.h
MAX_STARTUP_ENV = 299
MAX_VMOUNT = 2399
MAX_FILTER = 511

KVM_FLAGS = ["--persistent", "--no_qemu_ga", "--no_reboot"]
KVM_KV = {"added_cdrom": FLAG_ADDED_CDROM,
          "added_disk": FLAG_ADDED_DISK}
KVM_FLAG_BIT = {"--persistent": FLAG_PERSISTENT,
                "--no_qemu_ga": FLAG_NO_QEMU_GA,
                "--no_reboot": FLAG_NO_REBOOT}

def wlan_count(kv):
    """wlan=N, the radios."""
    return whole(one(kv, "wlan", 0) or 0, "wlan")

def int32(text):
    """A number as the server holds it, a ValueError past it."""
    n = int(text)
    if not -2**31 <= n < 2**31:
        raise ValueError(text)
    return n

def megabytes(text, what):
    """ram=2000, ram=512M, ram=2G: megabytes."""
    word = str(text).lower()
    word = word[:-1] if word.endswith("b") else word
    many = 1024 if word.endswith("g") else 1
    word = word[:-1] if word.endswith(("g", "m")) else word
    try:
        if word.isdecimal():
            return int32(int(word) * many)
    except ValueError:
        pass
    sys.exit("%s=%s: megabytes, or a number followed by M or G" % (what, text))

def whole(text, what):
    """cpu=2, eth=3, wlan=1: a whole number."""
    try:
        if str(text).isdecimal():
            return int32(text)
    except ValueError:
        pass
    sys.exit("%s=%s: a whole number" % (what, text))

def build_add_vm(name, kv, flags, rootfs):
    refuse_unknown("kvm", kv, flags,
                   list(KVM_KV) + ["mac_addr", "wlan", "ram", "cpu", "eth"],
                   KVM_FLAGS)
    cfg_flags = 0
    for f in flags:
        cfg_flags |= KVM_FLAG_BIT.get(f, 0)
    disc = dict((k, one(kv, k)) for k in KVM_KV)
    for opt, bit in KVM_KV.items():
        if disc[opt]:
            cfg_flags |= bit
    nb_eth = whole(one(kv, "eth", 0) or 0, "eth")
    macs = dict(parse_mac_addr(m, nb_eth) for m in kv.get("mac_addr", []))
    eth = eth_table(nb_eth, macs)
    return {"fctident": "add_vm", "tid": 0, "name": name, "vm_id": 0,
            "vm_config_flags": cfg_flags,
            "mem": megabytes(one(kv, "ram", 1000), "ram"),
            "cpu": whole(one(kv, "cpu", 1), "cpu"),
            "nb_tot_nb_vwif": wlan_count(kv),
            "nb_tot_eth": len(eth), "eth_table": eth,
            "rootfs_input": rootfs,
            "added_cdrom": disc["added_cdrom"],
            "added_disk": disc["added_disk"],
            "rootfs_used": "", "rootfs_backing": ""}

def build_cnt_add(name, kv, flags, image):
    if image.endswith(".qcow2"):
        sys.exit("%s is the disk of a virtual machine: add kvm %s ... %s, or "
                 "add cnt %s ... %s" % (image, name, image, name, image[:-6]))
    refuse_unknown("cnt", kv, flags,
                   ["startup_env", "vmount", "wlan", "mac_addr", "eth"],
                   ["--persistent"])
    for key, room in (("startup_env", MAX_STARTUP_ENV),
                      ("vmount", MAX_VMOUNT)):
        size = len(os.fsencode(every(kv, key)))
        if size > room:
            sys.exit("%s= holds %d bytes at most, this one has %d"
                     % (key, room, size))
    nb_eth = whole(one(kv, "eth", 0) or 0, "eth")
    macs = dict(parse_mac_addr(m, nb_eth) for m in kv.get("mac_addr", []))
    eth = eth_table(nb_eth, macs)
    return {"fctident": "cnt_add", "tid": 0, "name": name,
            "is_persistent": 1 if "--persistent" in flags else 0,
            "vm_id": 0, "image": image, "ping_ok": 0,
            "nb_tot_nb_vwif": wlan_count(kv),
            "nb_tot_eth": len(eth), "eth_table": eth,
            "startup_env": every(kv, "startup_env"),
            "vmount": every(kv, "vmount")}

CFG_ORIGIN = "none"

def connect_error(ip, port, err, net=None):
    """What went wrong, a refusal apart from an outage: (what, why, hints)"""
    text = str(err)
    if "hmac" in text:
        return ("the server rejected our signature: WRONG PASSWORD for %s"
                % (net or "this net"),
                "the password this client used came from: %s\n"
                "it must match cloonix_passwd where that server was\n"
                "installed -- cloonfs/etc/cloonix.cfg there, the same file\n"
                "as this one when both machines run the same delivery"
                % CFG_ORIGIN,
                ("cloonix cli %s dump config" % (net or "<net>"),))
    if "WRONG PASSWORD" in text:
        return ("cannot reach the cloonix server", text,
                ("cloonix list      to see which nets answer",
                 "the cloonix_passwd the net was started with, in %s"
                 % CFG_ORIGIN))
    if ip.startswith("127.") and \
            getattr(err, "errno", None) == errno.ENETUNREACH:
        return ("%s unreachable: the loopback interface lo of this machine "
                "is down" % ip, text, ("sudo ip link set lo up",))
    if getattr(err, "errno", None) == errno.ECONNREFUSED:
        text = "nothing listens there, %s is not started" % (net or "the net")
    return ("cannot reach the cloonix server", text,
            ("cloonix start %s" % (net or "<net>"),
             "cloonix list      to see which nets answer"))

def ip_to_int(text):
    """The encoding ip_string_to_int() uses in msg_layer.c: the four bytes
    packed big-endian into a uint32."""
    try:
        return int.from_bytes(socket.inet_pton(socket.AF_INET, text or ""),
                              "big")
    except OSError:
        raise SystemExit("bad ip in the config: %r" % text)

def build_c2c_add(name, slave_net, nets, local_net):
    """add c2c <name> <distant_net>: the udp address and ports of this side, the
    address, port, password and udp address of the far one."""
    if not local_net:
        raise SystemExit("add c2c needs the net name, so the local udp "
                         "settings can be read: use a net rather than -s")
    if local_net not in nets:
        raise SystemExit("unknown local net '%s'" % local_net)
    if slave_net not in nets:
        raise SystemExit("unknown c2c destination '%s' (known: %s)"
                         % (slave_net, ", ".join(sorted(nets))))
    here, there = nets[local_net], nets[slave_net]
    try:
        return {"fctident": "c2c_add", "tid": 0, "name": name,
                "local_udp_ip": ip_to_int(here["c2c_udp_ip"]),
                "slave_net": slave_net,
                "ip": ip_to_int(there["cloonix_ip"]),
                "port": int(there["cloonix_port"]) & 0xFFFF,
                "passwd": there["cloonix_passwd"],
                "udp_ip": ip_to_int(there["c2c_udp_ip"]),
                "c2c_udp_port_low": int(here["c2c_udp_port_low"])}
    except KeyError as err:
        raise SystemExit("net %s or %s is missing %s in the config"
                         % (local_net, slave_net, err))

def to_json(argv, nets=None, local_net=None):
    """The message of a line, from its verb on, or None."""
    if not argv:
        return None
    verb = argv[0]
    a = argv[1:]

    if verb == "add":
        if not a:
            return None
        what, rest = a[0], a[1:]
        kv, flags, pos = parse_kv(rest)
        if what in ("kvm", "cnt") and len(pos) > 2:
            sys.exit("add %s: one name and one image, not %s\ncloonix cli %s "
                     "add %s %s eth=1 %s" % (what, spoken(pos), local_net or
                                             "<net>", what, pos[0], pos[-1]))
        if what == "kvm" and len(pos) == 2:
            return build_add_vm(pos[0], kv, flags, pos[1])
        if what == "cnt" and len(pos) == 2:
            return build_cnt_add(pos[0], kv, flags, pos[1])
        if what in ("tap", "a2b", "bt") and pos:
            if len(pos) > 1 or kv or flags:
                sys.exit("add %s %s: nothing after its name%s" % (
                    what, pos[0], ", cnf sets it:\n%s" % to_paste(
                        "cnf", pos[0], *[w for w in rest if w != pos[0]])
                    if what == "a2b" else ""))
            return {"fctident": what + "_add", "tid": 0, "name": pos[0]}
        if what == "nat" and len(pos) == 1:
            if flags or any(k != "publish" for k in kv):
                sys.exit("add nat takes publish=[address:]hostport:guestport"
                         "[/udp] and nothing else")
            return {"fctident": "nat_add", "tid": 0, "name": pos[0],
                    "ports": build_nat_ports(kv)}
        if what == "sat" and len(pos) == 1:
            return build_sat_add(pos[0], kv, flags)
        if what in ("lte", "nr") and len(pos) == 1:
            return build_lte_add(pos[0], kv, flags, what == "nr")
        if what == "c2c" and len(pos) == 2:
            if kv or flags:
                sys.exit("add c2c <name> <distant net>, nothing else")
            return build_c2c_add(pos[0], pos[1], nets or {}, local_net)
        if what == "phy" and pos:
            # absorbed by default, --macvlan leaves it to the host
            if len(pos) > 1 or kv or any(f != "--macvlan" for f in flags):
                sys.exit("add phy <host interface> [--macvlan], nothing else")
            return {"fctident": "phy_add", "tid": 0, "name": pos[0],
                    "type": ENDP_PHYMV if flags else ENDP_PHYAV}
        return None

    # plug <n> [<interface>] <lan>; unplug <n> [<interface>] [<lan>], the
    # lan of an unplug found in the topology when not given
    if verb == "plug" and len(a) in (2, 3) and not (
            len(a) == 3 and is_iface(a[2]) and not is_iface(a[1])):
        if is_iface(a[-1]):
            if len(a) == 2:
                sys.exit(fault("plug %s: the lan is missing" % spoken(a), "",
                               (to_paste("plug", *a, "lan1"),)))
            sys.exit("plug %s: %s is the word of an interface, and a lan or an "
                     "air is never named so" % (spoken(a), a[-1]))
        return {"fctident": "add_lan_endp", "tid": 0, "name": a[0],
                "num": iface_num(a[1]) if len(a) == 3 else 0, "lan": a[-1]}
    # plug <n> [<interface>] <n> <interface>: join() finds the lan
    if verb == "plug" and len(a) in (3, 4) and is_iface(a[-1]) and \
       is_iface(a[1]) == (len(a) == 4):
        return {"fctident": "add_lan_endp", "tid": 0, "name": a[0], "num": 0,
                "lan": None}
    if verb == "unplug" and len(a) in (1, 2, 3):
        itf = a[1] if len(a) > 1 and is_iface(a[1]) else None
        lan = a[2] if len(a) == 3 else (a[1] if len(a) == 2 and not itf
                                        else "")
        if len(a) == 3 and not itf:
            return None
        return {"fctident": "del_lan_endp", "tid": 0, "name": a[0],
                "num": iface_num(itf) if itf else 0, "lan": lan}

    if verb == "del" and len(a) == 1:
        if a[0] == "all":
            return {"fctident": "del_all", "tid": 0}
        return {"fctident": "del_name", "tid": 0, "name": a[0]}

    if verb == "cnf":
        return build_cnf(a)

    if verb == "save" and len(a) == 2:
        return {"fctident": "sav_vm", "tid": 0, "name": a[0], "path": a[1]}
    # why <guest>: the server answers as for a tool of dump, its lines
    if verb == "why" and len(a) == 1:
        return {"fctident": "ovs_cmd_req", "tid": 0, "tool": "why",
                "args": a[0]}
    if verb == "stop":
        return {"fctident": "kill_uml_clownix", "tid": 0}
    if verb == "dump" and a:
        if a[0] == "lans" and len(a) < 3:
            return {"fctident": "ovs_cmd_req", "tid": 0, "tool": "lans",
                    "args": "".join(a[1:])}
        # ip <nat> <guest>: the address the nat gave the guest
        if a[0] == "ip" and len(a) == 3:
            return {"fctident": "nat_cnf", "tid": 0, "name": a[1],
                    "cmd": "whatip=" + a[2]}
        if a[0] in ("namespaces", "last") and len(a) == 1:
            return {"fctident": "ovs_cmd_req", "tid": 0, "tool": a[0],
                    "args": ""}
        if len(a) == 1:
            return DUMP_REQ.get(a[0])
    return None

# The airs the radios start on, cnt and kvm.
CNTWIFI = "cntwifi"
KVMWIFI = "kvmwifi"

ENDP_PHYAV = 23
ENDP_PHYMV = 25
WLAN_NUM_BASE = 256

A2B_SIDE = {"A": 0, "B": 1}
A2B_DIR = {"A2B": 0, "B2A": 1}
SAT_MAX_GW = 4                             # glob_common.h
SAT_MAX_ST = 28
SAT_SKY_NUM = 32
LTE_MAX_ENB = 8                            # glob_common.h
LTE_MAX_PDN = 4
LTE_MAX_UE = 28
LTE_SKY_NUM = 32

# The interfaces by their letters: the first on the wire, how many, counted
# from 1; those of a guest have no such bound and are counted from 0.
IFACES = {"eth": (0, 0), "wlan": (WLAN_NUM_BASE, 0), "gw": (0, SAT_MAX_GW),
          "st": (SAT_MAX_GW, SAT_MAX_ST), "pdn": (0, LTE_MAX_PDN),
          "dn": (0, LTE_MAX_PDN), "ue": (LTE_MAX_PDN, LTE_MAX_UE)}

def wire_num(word):
    """An interface as the wire carries it, None for another word: eth<i>,
    wlan<i> of a guest, A or B of an a2b, gw<k> or st<k> of a sat, pdn<k> or
    ue<k> of an lte, dn<k> or ue<k> of an nr."""
    kind = word.rstrip("0123456789")
    num = word[len(kind):]
    if kind not in IFACES or not num:
        return A2B_SIDE.get(word)
    first, many = IFACES[kind]
    if not many:
        return first + int(num)
    return first + int(num) - 1 if num[0] != "0" and int(num) <= many else None

def is_iface(word):
    return wire_num(word) is not None

def iface_num(word):
    num = wire_num(word)
    if num is not None:
        return num
    if CTX["argv"][:1] == ["plug"] and word in CTX["argv"][2:3] and \
       word in the_net()[0]:
        sys.exit(fault("each plug has one interface and one lan", "", [
            to_paste("plug", one, "eth0", CTX["argv"][3])
            for one in CTX["argv"][1:3]]))
    sys.stderr.write("'%s' is not an interface: eth<i> or wlan<i> of a "
                     "guest, A or B of an a2b, gw1..gw%d or st1..st%d of a "
                     "sat, pdn1..pdn%d or ue1..ue%d of an lte, dn1..dn%d or "
                     "ue1..ue%d of an nr\n"
                     % (word, SAT_MAX_GW, SAT_MAX_ST, LTE_MAX_PDN,
                        LTE_MAX_UE, LTE_MAX_PDN, LTE_MAX_UE))
    sys.exit(EXIT_LOCAL)

# the keys of a sat, those that may take a file: a fade or a delay of
# <seconds> <value> lines, a dama trace, a modcod or waveform table
SAT_KEYS = ("topology", "fwd_ms", "rtn_ms", "sync", "fwd_margin",
            "rtn_margin", "isl_delay", "rle_crc", "modcods", "waveforms",
            "up", "down", "fade_up", "fade_down", "delay", "min_cn",
            "pcp_map", "default_pcp", "dscp", "fifo",
            "fwd_mode", "rtn_mode", "fwd_bw", "fwd_ro", "rtn_bw", "rtn_ro",
            "burst", "fca", "fwd_mc", "rtn_wf", "vcm", "fwd_groups",
            "rtn_groups", "dama_simu", "aloha_bw", "aloha", "aloha_simu",
            "sa_frame", "isl", "spot", "access", "group", "power", "cra",
            "rbdc", "vbdc", "rbdc_inject", "fifo_access", "msl", "scpc_bw",
            "scpc_ms", "replicas", "sa_max", "sa_timeout", "sa_retry",
            "backoff", "cw_max", "cw_mult")
SAT_FILE_KEYS = ("fade_up", "fade_down", "delay", "isl_delay", "dama_simu",
                 "modcods", "waveforms")

def counts(kind, name, kv, flags, keys):
    """The numbers of the parts of a sat, an lte or an nr, {key: "1..4"}; the
    first of a range is what is taken when it is not given."""
    said = ["%s=%s" % k for k in keys.items()]
    if flags or set(kv) - set(keys):
        sys.exit("add %s %s: %s and %s, nothing else" % (
            kind, name, ", ".join(said[:-1]), said[-1]))
    try:
        return [int32(one(kv, k, keys[k][0])) for k in keys]
    except ValueError:
        sys.exit("add %s %s: %s are whole numbers" % (
            kind, name, ", ".join("%s=" % k for k in keys)))

def build_sat_add(name, kv, flags):
    """add sat <name> [gateways=<1-4>] [terminals=<1-28>]"""
    gw, st = counts("sat", name, kv, flags, {
        "gateways": "1..%d" % SAT_MAX_GW, "terminals": "1..%d" % SAT_MAX_ST})
    return {"fctident": "sat_add", "tid": 0, "name": name, "gateways": gw,
            "terminals": st}

# the keys of the lte itself, a cnf of a part going to the lte whatever
# its keys; those of an nr beside them
LTE_KEYS = ("sched", "pf", "seed", "pathloss", "shadow", "s1_ms",
            "inactivity", "cipher", "ho", "a3", "hyst", "ttt", "mcc", "mnc",
            "tac", "endc", "b1")
NR_KEYS = ("scs", "ng_ms", "inactive")
# the keys of a kvm on a bt, cnf <bt> <kvm> tx=<dBm>
BT_KEYS = ("tx",)

def is_lte_part(word):
    """enb<k>, pdn<k> or ue<k>: the part of an lte a cnf names; gnb<k>,
    dn<k> or ue<k> of an nr."""
    return (word[:3] in ("enb", "gnb") and word[3:] in list("12345678") or
            word.startswith(("pdn", "dn", "ue")) and is_iface(word))

def build_lte_add(name, kv, flags, nr):
    """add lte <name> [enbs=<1-8>] [gnbs=<0-7>] [pdns=<1-4>] [ues=<1-28>],
    gnbs its en-gnbs, EN-DC, 8 cells and 14 ues at most with them; or add
    nr <name> [gnbs=<1-8>] [dns=<1-4>] [ues=<1-28>]"""
    cells = "1..%d" % LTE_MAX_ENB
    enb, *gnb, pdn, ue = counts("nr" if nr else "lte", name, kv, flags, {
        **({"gnbs": cells} if nr else {
            "enbs": cells, "gnbs": "0..%d" % (LTE_MAX_ENB - 1)}),
        "dns" if nr else "pdns": "1..%d" % LTE_MAX_PDN,
        "ues": "1..%d" % LTE_MAX_UE})
    return {"fctident": "lte_add", "tid": 0, "name": name, "enbs": enb,
            "pdns": pdn, "ues": ue, "nr": int(nr), "gnbs": sum(gnb)}

def lte_cmd(words):
    """cnf <lte> [enb<k>|pdn<k>|ue<k>] key=value ... or cnf <machine> map
    key=value ..., path=<file> read here: as the lte and the map read it,
    <words>[\n<text>]."""
    files = [w for w in words if w.startswith("path=") and w != "path=off"]
    if not files:
        return " ".join(words)
    if len(files) > 1:
        sys.exit("cnf: one path= in a line, %s" % " ".join(words))
    full, txt = text_file("path", files[0][len("path="):])
    words = [w if w != files[0] else "path=%s" % full for w in words]
    return "%s\n%s" % (" ".join(words), txt)

def sat_value_is_file(key, val):
    """A value of SAT_FILE_KEYS that is not a number, onoff:, tri:, off,
    default or <n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude>."""
    if key not in SAT_FILE_KEYS or val.startswith(("onoff:", "tri:")):
        return False
    if key in ("modcods", "waveforms"):
        return val != "default"
    if key == "dama_simu":
        nums = val.split(":")
        return val != "off" and not (len(nums) == 6 and
                                     all(n.isdecimal() for n in nums))
    try:
        float(val)
        return False
    except ValueError:
        return True

def sat_cmd(words):
    """cnf <sat> [gw<k>|st<k>] key=value ..., a file read here for a key
    of SAT_FILE_KEYS, or show [events]: as the sat reads it,
    <words>[\n<text>]."""
    files = [w for w in words if "=" in w and
             sat_value_is_file(*w.split("=", 1))]
    if not files:
        return " ".join(words)
    if len(files) > 1 or len([w for w in words if "=" in w]) > 1:
        sys.exit("cnf: a file comes with its key alone, %s" % " ".join(words))
    key, path = files[0].split("=", 1)
    full, txt = text_file(key, path)
    words = [w if w != files[0] else "%s=%s" % (key, full) for w in words]
    return "%s\n%s" % (" ".join(words), txt)

# of a file read here, glob_common.h: its text, its path
MAX_SAT_FILE_LEN = 40000
MAX_SAT_VAL_LEN = 160

def text_file(key, path):
    """The full path of a file of a key, and its text, the comments cut and
    the lines kept, so the item numbers them as the file does."""
    full = os.path.abspath(os.path.expanduser(path))
    if len(full) > MAX_SAT_VAL_LEN:
        sys.exit("%s=%s: a path of %d characters at most, this one has %d"
                 % (key, path, MAX_SAT_VAL_LEN, len(full)))
    try:
        with open(full, "rb") as f:
            raw = f.read(4 * MAX_SAT_FILE_LEN + 1)
        txt = raw.decode("ascii")
    except OSError as err:
        sys.exit("%s=%s: %s" % (key, path, err.strerror))
    except UnicodeDecodeError:
        sys.exit("%s=%s: a text file of ascii characters expected"
                 % (key, path))
    if len(raw) > 4 * MAX_SAT_FILE_LEN:
        sys.exit("%s=%s: more than %d bytes, comments included"
                 % (key, path, 4 * MAX_SAT_FILE_LEN))
    txt = "\n".join(l.split("#")[0].rstrip() for l in txt.split("\n"))
    if any(c < " " and c not in "\n\t" for c in txt):
        sys.exit("%s=%s: a text file expected" % (key, path))
    if len(txt) > MAX_SAT_FILE_LEN:
        sys.exit("%s=%s: %d bytes once its comments are cut, %d at most"
                 % (key, path, len(txt), MAX_SAT_FILE_LEN))
    return full, txt

A2B_SETTINGS = ("delay", "loss", "rate", "silentms", "jitter", "qsize", "bsize",
                "burstms", "framems", "damams", "reorder")

def a2b_ways(name, words):
    """The cnf of each setting and each way: delay=20 A2B loss=100 is a
    delay both ways and a loss of one; [] when a word is no setting."""
    ways, out = list(A2B_DIR), []
    for w in words:
        k, eq, _ = w.partition("=")
        if w in A2B_DIR:
            ways = [w]
        elif eq and k in A2B_SETTINGS + ("profile",):
            out += [[name, way, w] for way in ways]
        else:
            return []
    return out

def a2b_cmd(words):
    """cnf <a2b> A2B|B2A delay=50, or profile=<file>|off, or replace_ipsrc
    <ip> with <ip>, or unreplace_ipdst, as the server reads it: dir=0 cmd=delay
    val=50."""
    d, rest = A2B_DIR[words[0]], words[1:]
    k, eq, v = rest[0].partition("=") if rest else ("", "", "")
    if len(rest) == 1 and eq and k in A2B_SETTINGS and v.isdecimal():
        return "dir=%d cmd=%s val=%s" % (d, k, v)
    if len(rest) == 1 and v == "off" and k == "profile":
        return "dir=%d profile off" % d
    if len(rest) == 1 and v and k == "profile":
        return "dir=%d profile %s\n%s" % ((d,) + text_file(k, v))
    if rest and rest[0] in ("replace_ipsrc", "replace_ipdst",
                            "unreplace_ipsrc", "unreplace_ipdst"):
        return " ".join(["dir=%d" % d] + rest)
    sys.exit("cnf <a2b> %s: one of %s=<n>, or profile=<file>|off, or "
             "replace_ipsrc|replace_ipdst <ip> with <ip>, or "
             "unreplace_ipsrc|unreplace_ipdst"
             % (words[0], "=<n>, ".join(A2B_SETTINGS)))

# The keys of cnf, and the kind of object each is for: no two kinds share a
# key, so the kind of the name is read from what is asked of it.
CNF_KEYS = {
    "sniff":      "sniff",
    "angle":      "angle",
    "x":          "place",
    "y":          "place",
    "publish":    "nat",
    "cpu":        "cnt",
    "ram":        "cnt",
    "env":        "air",
    "fading":     "air",
    "stp":        "lan",
    "mac_mangle": "c2c",
    "link":       "link",
    "bt":         "bt",
}

# a note is text: the switch counts it in bytes, utf-8
MAX_NOTE = 100

CNF_SYNTAX = ("cnf <name> [eth<i>|A|B|gw<k>|st<k>|pdn<k>|dn<k>|ue<k>] "
              "sniff=on|off\n"
              "cnf <cnt|kvm> eth<i> link=down|up, its cable cut or mended: "
              "no carrier, nothing crosses\n"
              "cnf <cnt|kvm> eth<i>|wlan<i> ip=<address>/<mask>|dhcp|off "
              "gw=<address>|off, set in the guest\n"
              "cnf <name> x=<x> y=<y>, on the canvas and pinned there\n"
              "cnf <name> note=\"<text>\", shown on the canvas, note= removes "
              "it\n"
              "cnf <name> [eth<i>|wlan<i>|A|B] angle=<degrees>, 0 top, 90 "
              "right\n"
              "cnf <a2b> [A2B|B2A] delay|loss|rate|silentms|jitter|qsize|"
              "bsize|burstms|framems|damams|reorder=<n> ..., both ways with "
              "neither word\n"
              "cnf <a2b> [A2B|B2A] profile=<file>|off\n"
              "cnf <sat> [gw<k>|st<k>] <key>=<value> ..., keys of a sat\n"
              "cnf <sat> show [events]\n"
              "cnf <sat> sniff=on|off, the capture of its satellite\n"
              "cnf <lte> [enb<k>|pdn<k>|ue<k>] <key>=<value> ..., keys of "
              "an lte\n"
              "cnf <lte> show [events]\n"
              "cnf <lte> sniff=on|off, the capture of its air\n"
              "cnf <lte> ue<k> at=<cnt|kvm>|off, the ue where the machine is "
              "on the map\n"
              "cnf <nr> [gnb<k>|dn<k>|ue<k>] <key>=<value> ..., keys of an "
              "nr; show, sniff= and at= as an lte\n"
              "cnf <kvm> bt=<bt>|off, its controller on a Bluetooth air\n"
              "cnf <bt> <kvm> tx=<dBm>, env=indoor|open|free, show, "
              "sniff=on|off\n"
              "cnf <cnt|kvm> map x=<m> y=<m> alt=<m> climb=<m/s> speed=<km/h> "
              "heading=<degrees> power=<dBm> gps=on|off follow=on|off "
              "ais=<mmsi>|off adsb=<icao>|rx|off path=<file>|<file>.gpx|off, "
              "on the map of the net\n"
              "cnf map lat=<degrees> lon=<degrees>, the place of x=0 y=0 on "
              "the earth\n"
              "cnf <cnt|kvm> map off, off the map, heard by all its air\n"
              "cnf <air> env=indoor|open|free fading=<dB>\n"
              "cnf <air> show, its radios and what each hears of the "
              "others\n"
              "cnf <nat> publish=[address:]hostport:guestport[/udp]|none\n"
              "cnf <cnt> [cpu=<percent of a core>] [ram=<megabytes>], 0 lifts "
              "a cap\n"
              "cnf <lan> stp=on|off\n"
              "cnf <c2c> mac_mangle=xx:xx:xx:xx:xx:xx")

def build_note(a):
    """cnf <name> note=<text>: the rest of the line is the text, quoted or
    not, so it is read before the line is split on its spaces."""
    text = " ".join(a[1:])[len("note="):]
    if len(text.encode()) > MAX_NOTE:
        sys.exit("cnf %s: a note holds %d bytes at most, this one has %d"
                 % (a[0], MAX_NOTE, len(text.encode())))
    if any(ord(c) < 0x20 or ord(c) == 0x7f for c in text):
        sys.exit("cnf %s: a note is one line of printable text" % a[0])
    return {"fctident": "item_note", "tid": 0, "name": a[0], "txt": text}

def build_cnf(a):
    """cnf <name> [<interface>|A2B|B2A] key=value ... -> its message."""
    if len(a) >= 2 and a[1].startswith("note="):
        return build_note(a)
    at = [i for i, w in enumerate(a) if w.startswith("note=")]
    if at:
        sys.exit("note= comes alone, right after the name:\n%s"
                 % to_paste("cnf", a[0], *a[at[0]:]))
    # "A2B delay=100" given as one word is the same line
    a = a[:1] + " ".join(a[1:]).split()
    # rstp= is stp= in a script of before
    a = [w[1:] if w.startswith("rstp=") else w for w in a]
    if len(a) < 2:
        return None
    name, rest = a[0], a[1:]
    if rest[0] in A2B_DIR:
        return {"fctident": "a2b_cnf", "tid": 0, "name": name,
                "cmd": a2b_cmd(rest)}
    # map: the place of a machine
    if rest[0] == "map":
        if len(rest) == 1:
            sys.exit("cnf %s map: x=<m> y=<m> alt=<m> climb=<m/s> "
                     "speed=<km/h> heading=<degrees> power=<dBm> gps=on|off "
                     "follow=on|off ais=<mmsi>|off adsb=<icao>|rx|off "
                     "path=<file>|off, or off" % name)
        return {"fctident": "map_cnf", "tid": 0, "name": name,
                "cmd": lte_cmd(rest[1:])}
    # the map itself: the degrees of x=0 y=0
    if name == "map" and all(w.split("=", 1)[0] in ("lat", "lon")
                             for w in rest):
        return {"fctident": "map_cnf", "tid": 0, "name": "",
                "cmd": " ".join(rest)}
    keys = [w.split("=", 1)[0] for w in rest if "=" in w]
    # show goes as a cnf of a sat: the switch takes it to the item of that
    # name, a sat or an lte
    if rest in (["show"], ["show", "events"]):
        return {"fctident": "sat_cnf", "tid": 0, "name": name,
                "cmd": " ".join(rest)}
    if is_lte_part(rest[0]) and \
       not (keys and all(k in ("sniff", "angle") for k in keys)):
        return {"fctident": "lte_cnf", "tid": 0, "name": name,
                "cmd": lte_cmd(rest)}
    if keys and all(k in SAT_KEYS for k in keys) and \
       not all(k in LTE_KEYS for k in keys):
        return {"fctident": "sat_cnf", "tid": 0, "name": name,
                "cmd": sat_cmd(rest)}
    if keys and all(k in LTE_KEYS + NR_KEYS for k in keys):
        return {"fctident": "lte_cnf", "tid": 0, "name": name,
                "cmd": lte_cmd(rest)}
    # a kvm of a bt: the switch takes it to the item of that name
    if len(rest) >= 2 and "=" not in rest[0] and \
       keys and all(k in BT_KEYS for k in keys):
        return {"fctident": "lte_cnf", "tid": 0, "name": name,
                "cmd": " ".join(rest)}
    num = None
    if is_iface(rest[0]):
        num, rest = iface_num(rest[0]), rest[1:]
    kv, flags, pos = parse_kv(rest)
    kinds = set(CNF_KEYS.get(k) for k in kv)
    if flags or pos or len(kinds) != 1 or None in kinds:
        known = [*CNF_KEYS, "ip", "gw", "note", *A2B_SETTINGS, *SAT_KEYS,
                 *LTE_KEYS, *NR_KEYS]
        like = [near(k, known) for k in kv if k not in known]
        comp = load_sibling("cloonix_completion")
        if comp and kv and num is None and not (flags or pos):
            parts = comp.parts_with(kv)
            if parts:
                sys.exit("cnf %s: a setting of %s, that comes before it:\n%s"
                         % (spoken(a), " or ".join(parts), "\n".join(
                             to_paste("cnf", name, p, *rest) for p in parts)))
        import re
        if re.match(r"[\d.]+/\d+$|[\da-fA-F:]+:[\da-fA-F:]*/\d+$", a[-1]):
            like = [", ip=%s meant?" % a[-1]]
        lines = [l for l in CNF_SYNTAX.split("\n") if "eth<i>" in l or
                 not is_iface(a[1]) or a[1][:3] != "eth"] if a[1:] else []
        sys.exit("cnf %s: not a setting cloonix knows%s" % (
            spoken(a), "".join(like) or "\n" + "\n".join(lines)))
    kind = kinds.pop()
    if num is not None and kind not in ("sniff", "angle", "link"):
        sys.exit("an interface is named for ip=, gw=, sniff=, angle= and "
                 "link= only:\n%s" % to_paste("cnf", name, *rest))
    try:
        if kind == "place":
            return {"fctident": "item_pos", "tid": 0, "name": name,
                    "x": int32(kv["x"][-1]), "y": int32(kv["y"][-1])}
        if kind == "angle":
            return {"fctident": "item_poseth", "tid": 0, "name": name,
                    "num": num or 0, "deg": int32(one(kv, "angle"))}
    except KeyError:
        sys.exit("cnf %s: x= and y= together" % spoken(a))
    except ValueError:
        sys.exit("cnf %s: whole numbers" % spoken(a))
    if kind == "link":
        up = {"up": 1, "down": 0}.get(one(kv, "link"))
        if up is None:
            sys.exit("cnf %s: link=down or link=up" % spoken(a))
        if num is None or num >= WLAN_NUM_BASE:
            sys.exit("cnf %s: the cable of an eth, cnf <cnt|kvm> eth<i> "
                     "link=%s" % (spoken(a), one(kv, "link")))
        return {"fctident": "link_cnf", "tid": 0, "name": name, "num": num,
                "up": up}
    if kind == "sniff":
        val = {"on": 1, "off": 0}.get(one(kv, "sniff"))
        if val is None:
            sys.exit("cnf %s: sniff=on or sniff=off" % spoken(a))
        # no interface: eth0, A, the satellite of a sat, the air of an lte
        # or an nr
        return {"fctident": "snf_add", "tid": 0, "name": name,
                "num": -1 if num is None else num, "val": val}
    if kind == "nat":
        return {"fctident": "nat_cnf", "tid": 0, "name": name,
                "cmd": "publish=" + build_nat_ports(kv)}
    if kind == "cnt":
        # a cap not named keeps its value
        cmd = []
        if "cpu" in kv:
            cmd.append("cpu=%d" % whole(one(kv, "cpu"), "cpu"))
        if "ram" in kv:
            cmd.append("ram=%d" % megabytes(one(kv, "ram"), "ram"))
        return {"fctident": "cnt_cnf", "tid": 0, "name": name,
                "cmd": " ".join(cmd)}
    if kind == "air":
        return {"fctident": "map_cnf", "tid": 0, "name": name,
                "cmd": " ".join("%s=%s" % (k, kv[k][-1]) for k in kv)}
    if kind == "bt":
        return {"fctident": "map_cnf", "tid": 0, "name": name,
                "cmd": "bt=" + one(kv, "bt")}
    if kind == "lan":
        if one(kv, "stp") not in ("on", "off"):
            sys.exit("cnf %s: stp=on or stp=off" % spoken(a))
        return {"fctident": "lan_cnf", "tid": 0, "name": name,
                "cmd": "stp=" + one(kv, "stp")}
    return {"fctident": "c2c_cnf", "tid": 0, "name": name,
            "cmd": "mac_mangle=" + one(kv, "mac_mangle")}

ENDP_TYPE = {
    13: "none",  14: "eth-s",  15: "eth-v",
    16: "tap-s", 17: "tap-v",  18: "nat-s", 19: "nat-v",
    20: "c2c-s", 21: "c2c-v",
    22: "phya-s", 23: "phya-v", 24: "phym-s", 25: "phym-v",
    26: "a2b",
}

TOPO_KINDS = ("cnt", "kvm", "c2c", "tap", "nat", "a2b", "sat", "lte", "bt",
              "phy")

def attached(topo):
    """The items with ends of two sorts: what each is, a sat, an lte, an nr."""
    return dict([(o.get("name"), "sat") for o in topo.get("sat") or []] +
                [(o.get("name"), "nr" if o.get("nr") else "lte")
                 for o in topo.get("lte") or []])

def attached_word(kind, num):
    """gw<k> or st<k> of a sat, pdn<k> or ue<k> of an lte, dn<k> or ue<k> of
    an nr: the reverse of wire_num."""
    word, many, more = {"sat": ("gw", SAT_MAX_GW, "st"),
                        "lte": ("pdn", LTE_MAX_PDN, "ue"),
                        "nr": ("dn", LTE_MAX_PDN, "ue")}[kind]
    return "%s%d" % ((word, num + 1) if num < many else (more, num - many + 1))

def render_topo_short(topo):
    """The topology as names, kinds and the lans that join them."""
    out = []
    net = topo.get("network", "?")
    out.append("net %s" % net)
    total = 0
    for key in TOPO_KINDS:
        for obj in topo.get(key, []) or []:
            name = obj.get("name", "?")
            extra = ""
            if key in ("cnt", "kvm"):
                extra = " eth=%d" % obj.get("nb_tot_eth", 0)
                if obj.get("ping_ok") == 0:
                    extra += " (not answering)"
            if key == "sat":
                extra = " gateways=%d terminals=%d" % (obj.get("gateways", 0),
                                                      obj.get("terminals", 0))
            if key == "lte":
                extra = (" gnbs=%d dns=%d ues=%d" if obj.get("nr") else
                         " enbs=%d pdns=%d ues=%d") % (obj.get("enbs", 0),
                                                      obj.get("pdns", 0),
                                                      obj.get("ues", 0))
                if obj.get("gnbs"):
                    extra += " gnbs=%d" % obj["gnbs"]
            if key == "bt":
                extra = " kvm: %s" % (obj.get("kvms") or "none")
            out.append("  %-4s %-20s%s" % ("nr" if obj.get("nr") else key,
                                           name, extra))
            total += 1
    if not total:
        out.append("  (no objects)")
    phys = topo.get("info_phy", []) or []
    if phys:
        out.append("  host nics a phy can take, any other interface by its "
                   "name: %s" % " ".join(phys))

    # lan -> the interfaces on it, those of a cnt or kvm by their name
    guests = set(obj.get("name") for key in ("cnt", "kvm")
                 for obj in topo.get(key, []) or [])
    a2bs = set(obj.get("name") for obj in topo.get("a2b", []) or [])
    skies = attached(topo)
    lans = {}
    for e in topo.get("endp", []) or []:
        nm, num = e.get("name", "?"), e.get("num", 0)
        if nm in guests:
            who = "%s eth%d" % (nm, num)
        elif nm in skies:
            who = "%s %s" % (nm, attached_word(skies[nm], num))
        elif nm in a2bs and num in (0, 1):
            who = "%s %s" % (nm, "AB"[num])
        else:
            who = nm if num == 0 else "%s %d" % (nm, num)
        kind = ENDP_TYPE.get(e.get("type", 0), "type %s" % e.get("type"))
        for lan in e.get("lans", []) or []:
            lans.setdefault(lan, []).append("%s (%s)" % (who, kind))
    if lans:
        out.append("  lans:")
        for lan in sorted(lans):
            ends = lans[lan]
            mark = "   <-- ONLY ONE END" if len(ends) == 1 else ""
            out.append("    %-14s %s%s" % (lan, ", ".join(ends), mark))
    else:
        out.append("  lans: (none)")
    return "\n".join(out)

def render_lines(reply):
    """dump lans, dump namespaces, why: the lines of the server."""
    lines = [i for i in reply.get("items", [])]
    while lines and not lines[-1].strip():
        lines.pop()
    if not lines:
        return "(nothing came back)"
    return "\n".join(lines)

def render_pid(reply):
    """dump pid: every process of the net, its cpu in the last half second and
    over its life, in percent of one core, its memory."""
    items = reply.get("items") or []
    if not items:
        return "(nothing came back)"
    npad = max([4] + [len(str(i.get("name", ""))) for i in items])
    out = ["  %-*s %8s %8s %8s %12s" % (npad, "name", "pid", "cpu%", "avg%",
                                        "rss")]
    out.append("  " + "-" * (npad + 40))
    for item in items:
        out.append("  %-*s %8s %8.1f %8.1f %10.1f M" % (
            npad, item.get("name", ""), item.get("pid", 0),
            (item.get("cpu_now") or 0) / 10.0, (item.get("cpu") or 0) / 10.0,
            (item.get("rss") or 0) / 1024.0))
    out.append("  " + "-" * (npad + 40))
    out.append("  %-*s %12s"
               % (npad + 27,
                  "%d process%s" % (len(items),
                                    "" if len(items) == 1 else "es"),
                  "%.1f M" % (sum(i.get("rss") or 0 for i in items) / 1024.0)))
    return "\n".join(out)

def render_images(reply):
    """dump images: what add can take, its owner; a --persistent container
    writes into its image, which must be of the user who runs the net."""
    items = reply.get("items") or []
    runner = reply.get("runner", "")
    if not items:
        return "  bulk holds nothing add can take"
    npad = max(len(i.get("name", "")) for i in items)
    out = ["  %-6s %-*s %-12s %s" % ("kind", npad, "name", "owner",
                                    "persistent")]
    for i in sorted(items, key=lambda x: (x.get("kind"), x.get("name"))):
        kind, name, owner = i.get("kind"), i.get("name", ""), i.get("owner")
        if kind != "cnt":
            pers = "-"
        elif owner == runner:
            pers = "possible"
        else:
            pers = "no, the net runs as %s" % runner
        out.append("  %-6s %-*s %-12s %s" % (kind, npad, name, owner, pers))
    return "\n".join(out)

DUMP_REQ = {
    "config":   {"fctident": "work_dir_req", "tid": 0},
    "topo":     {"fctident": "event_topo_sub", "tid": 0},
    "json":     {"fctident": "event_topo_sub", "tid": 0},
    "drawing":  {"fctident": "event_topo_sub", "tid": 0},
    "commands": {"fctident": "list_commands_req", "tid": 0},
    "pid":    {"fctident": "list_pid_req", "tid": 0},
    "images": {"fctident": "images_req", "tid": 0},
    "map":    {"fctident": "map_cnf", "tid": 0, "name": "", "cmd": "show"},
}

EXPECT = {
    "config":   "work_dir_resp",
    "topo":     "event_topo",
    "json":     "event_topo",
    "drawing":  "event_topo",
    "commands": "list_commands_resp",
    "pid":    "list_pid_resp",
    "images": "images_resp",
}

def render_atop(topo):
    """dump drawing: the drawing from cloonix_atop.py, or why there is none."""
    atop = load_sibling("cloonix_atop")
    if not atop:
        return ("drawing needs cloonix_atop.py beside this client\n"
                "cli <net> dump topo says the same thing in text")
    return atop.render(sys.modules[__name__], topo)

def do_complete(nets, words, mode):
    """The question of a tab, for cloonix_completion.py."""
    words = expand(words)
    comp = load_sibling("cloonix_completion")
    if not comp:
        if mode == "hook":
            sys.stderr.write("cloonix_completion.py is not beside this "
                             "client, so there is no hook to print\n")
            return 2
        return 0
    return comp.run(sys.modules[__name__], nets, words, mode)

def pcap_link_type(hdr):
    """Link type out of the 24 byte pcap file header, either byte order."""
    if len(hdr) < 24:
        return -1
    magic = int.from_bytes(hdr[0:4], "little")
    little = magic in (0xa1b2c3d4, 0xa1b23c4d)
    return int.from_bytes(hdr[20:24], "little" if little else "big")

def spaced_bytes(data):
    """The packet as one byte a field, two hex digits, one space between."""
    return " ".join("%02x" % b for b in data)

def hex_dump(pkt_nb, sec, usec, t_zero, caplen, wire_len, data):
    """The packet as the raw pane of webshark shows it, renderHex() of
    webshark.html, under its number, its times and its two lengths."""
    rel = (sec + usec / 1000000.0) - t_zero
    out = ["No. %-6d Time %d.%06d (+%.6f)   Length %d captured of %d"
           % (pkt_nb, sec, usec, rel, caplen, wire_len)]
    for off in range(0, len(data), 16):
        chunk = data[off:off+16]
        hexs = " ".join("%02x" % b for b in chunk).ljust(47)
        asc = "".join(chr(b) if 0x20 <= b < 0x7f else "." for b in chunk)
        out.append("%04x   %s   %s" % (off, hexs, asc))
    out.append("")
    return "\n".join(out) + "\n"

# in the order of their numbers, from 1; cloonix_completion.py says them
TRACE_KIND = ("kvm", "json_cli", "box", "nspace", "c2c", "snf", "lan")
# one line per event, the time it arrived first
TRACE_LINES = ("c2c", "snf", "lan")

# probe: a trace subscribing to nothing, hence not in the table above.
TRACE_WORDS = "|".join(TRACE_KIND) + "|probe"

def do_trace(ip, port, passwd, argv, nets=None, local_net=None):
    """cli <net> trace <kind>: one block an event, from now until ctrl-c."""
    if len(argv) != 1:
        sys.stderr.write("trace wants one kind: %s\n" % TRACE_WORDS)
        return 2
    word = argv[0]
    if word not in TRACE_KIND:
        sys.stderr.write("no trace called '%s', pick one of %s\n"
                         % (word, TRACE_WORDS))
        return 2
    kind = 1 + TRACE_KIND.index(word)
    door = door_of(ip, port, passwd, None, local_net)
    try:
        door.send_json({"fctident": "trace_sub", "tid": 0,
                        "kind": kind, "sub_on": 1})
        told = needed("cloonix_completion", "trace").COMPLETE_TRACE[word]
        while True:
            reply = door.recv_json()
            if reply is None:
                sys.stderr.write("the server closed the connection\n")
                return 1
            ident = reply.get("fctident", "")
            if ident == "status_ko":
                sys.stderr.write("refused by the cloonix server: %s\n"
                                 % reason(reply))
                return 1
            # an event may come before the ok
            if told and ident in ("status_ok", "trace"):
                print("# waiting for %s, ctrl-c to stop\n# what happened "
                      "before this subscription is not reported" % told,
                      flush=True)
                told = ""
            if ident != "trace" or reply.get("kind") != kind:
                continue
            if word in TRACE_LINES:
                now = time.time()
                sys.stdout.write("%s.%03d %s %s: %s\n"
                                 % (time.strftime("%H:%M:%S",
                                                  time.localtime(now)),
                                    int(now * 1000) % 1000, word,
                                    reply.get("name", "?"),
                                    reply.get("txt", "")))
            else:
                # the second line pastes into a shell
                sys.stdout.write("%s %s\n%s\n\n"
                                 % (word, reply.get("name", "?"),
                                    reply.get("txt", "")))
            sys.stdout.flush()
    except KeyboardInterrupt:
        try:
            door.send_json({"fctident": "trace_sub", "tid": 0,
                            "kind": kind, "sub_on": 0})
        except Exception:
            pass
        sys.stdout.write("\n")
        return 0
    finally:
        door.close()

def sniff_open_answer(door, pending):
    """None once the server says yes to a pcap_open, or why it said no."""
    while True:
        reply = door.recv_json()
        if reply is None:
            return "the server closed the connection"
        ident = reply.get("fctident", "")
        if ident == "status_ko":
            return reason(reply)
        if ident == "status_ok":
            return None
        if ident == "pcap_traffic":
            # before the ok, and kept
            pending.append(reply)
            return None

def sniffed_packets(reply):
    """(number, sec, usec, captured, on the wire, bytes) of each packet of a
    pcap_traffic: of type 2 records of a pcap file, else one packet."""
    data = binascii.a2b_base64(reply.get("data", ""))
    nb = reply.get("pkt_nb", 0)
    if reply.get("type") != 2:
        yield (nb, reply.get("sec", 0), reply.get("usec", 0),
               reply.get("caplen", len(data)), reply.get("len", len(data)),
               data)
        return
    off = 0
    while off < len(data):
        sec, usec, cap, wire = struct.unpack_from("<4I", data, off)
        yield nb, sec, usec, cap, wire, data[off + 16:off + 16 + cap]
        off += 16 + cap
        nb += 1

FILTERS = ("filters: icmp   arp   tcp port 80   host 10.0.0.1   net "
           "10.0.0.0/24 and not udp\n")

# the link types of the airs of a sat, of an lte and of an nr
OWN_LINKS = (147, 148, 149)
OWN_SAID = ("# records of cloonix: its webshark reads them, a wireshark shows "
            "their bytes\n")

def pcap_nowhere(argv, net):
    line = "cloonix cli %s sniff %s" % (net or "<net>", spoken(argv))
    return fault("sniff --pcap gives the bytes of a capture, for a program or "
                 "a file", "", (line + " | wireshark -k -i -",
                                line + " > capture.pcap"))

def pcap_bytes(reply):
    """What a pcap_traffic adds to a capture file: its header, its records."""
    data = binascii.a2b_base64(reply.get("data", ""))
    if reply.get("type", 1) != 1:
        return data
    return struct.pack("<4I", reply.get("sec", 0), reply.get("usec", 0),
                       len(data), reply.get("len", len(data))) + data

def pcap_straight(net, name, num):
    """The program that makes a capture of this machine, read at its socket: the
    bytes of a file, the server out of their way. (its socket, the header of the
    file), None when it is not reached."""
    sock = socket.socket(socket.AF_UNIX)
    try:
        sock.connect("/var/lib/cloonix/%s/snf/%s_%d_pcap_sock"
                     % (net, name, num))
        head = sock.recv(24, socket.MSG_WAITALL)
        if len(head) == 24:
            return sock, head
    except OSError:
        pass
    sock.close()

def pcap_copy(sock, head):
    """Whole records to stdout, until the capture ends."""
    out, data, end = sys.stdout.buffer, bytearray(head), 24
    while True:
        if end:
            out.write(data[:end])
            out.flush()
            del data[:end]
            end = 0
        more = sock.recv(1 << 18)
        if not more:
            return
        data += more
        while len(data) >= end + 16:
            to = end + 16 + int.from_bytes(data[end + 8:end + 12], "little")
            if to > len(data):
                break
            end = to

def sniffed_in(lines, name, itf):
    """True when dump commands has <name> [<itf>] sniff=on, the first
    interface when none is named."""
    return any(len(w) > 5 and w[3] == "cnf" and w[4] == name and
               w[5:-1] in ([[itf]] if itf else [[], ["eth0"], ["A"]]) and
               w[-1] == "sniff=on" for w in lines)

# what is captured of an item with no interface named
SKY = {"sat": SAT_SKY_NUM, "lte": LTE_SKY_NUM, "nr": LTE_SKY_NUM,
       "bt": LTE_SKY_NUM}

def sniff_num(lines, name, itf):
    """The number of a capture: its interface, the satellite of a sat, the
    air of an lte, an nr or a bt, else 0, eth0, A or an air."""
    return iface_num(itf) if itf else next(
        (SKY.get(w[4], 0) for w in lines
         if w[3] == "add" and w[5:6] == [name]), 0)

def sniff_arm(door, name, num):
    """cnf <name> [<interface>] sniff=on on the connection of the sniff:
    None once the server says it is done, else why not."""
    got = status_of(door, {"fctident": "snf_add", "tid": 0, "name": name,
                           "num": num, "val": 1}, ACK_BY_VERB["cnf"])
    door.no_timeout()
    if not got:
        return ("no answer in %d s" % ACK_BY_VERB["cnf"] if door.quiet
                else "the server closed the connection")
    return None if got["fctident"] == "status_ok" else reason(got)

def do_sniff(ip, port, passwd, argv, nets=None, local_net=None):
    """cli <net> sniff <name> [<interface>]: the packets, until ctrl-c. With
    --line:

        hdr <48 hex chars>                 the pcap file header, once
        pkt <n> <sec>.<usec> <caplen>/<len> <hex of the packet>

    a gap in <n> is packets dropped by the server, this connection 8 MB behind.
    --count decodes nothing; --pcap gives the bytes of a capture file."""
    known = ("--dump", "--bytes", "--line", "--count", "--pcap")
    args = [a for a in argv if a not in known]
    modes = [m for m in known if m in argv]
    file = next((a[7:] or "x.pcap" for a in args if a[:7] == "--pcap="), "") \
        or "-w" in args and (args + ["x.pcap"])[args.index("-w") + 1]
    if file:
        return fault("a capture in a file is what --pcap writes", "", (
            to_paste("sniff", *args[:1 + is_iface("".join(args[1:2]))],
                     "--pcap > " + file),))
    if len(modes) > 1:
        sys.stderr.write("pick one of %s, not %s\n" % (", ".join(known),
                                                       " ".join(modes)))
        return 2
    mode = modes[0][2:] if modes else "dump"
    if mode == "pcap" and sys.stdout.isatty():
        return pcap_nowhere(argv, local_net)
    say = sys.stderr if mode == "pcap" else sys.stdout
    if not args:
        sys.stderr.write("sniff wants a name, then eth<i> or wlan<i> of a "
                         "guest, A or B of an a2b, gw<k> or st<k> of a sat, "
                         "pdn<k> or ue<k> of an lte, dn<k> or ue<k> of an "
                         "nr; the name alone for an air, the satellite of a "
                         "sat or the air of an lte or an nr\n")
        return 2
    name = args.pop(0)
    # the interface is left out for an item of one interface, an air too,
    # and for the satellite of a sat or the air of an lte
    iface = args.pop(0) if (args and is_iface(args[0])) else ""
    filt = " ".join(args)
    if len(os.fsencode(filt)) > MAX_FILTER:
        sys.stderr.write("the filter is longer than %d characters\n"
                         % MAX_FILTER)
        return 2
    t_zero = None
    # a ctrl-c may come before the capture is up
    cnt_pkt = cnt_bytes = cnt_gap = tot_pkt = tot_bytes = tot_gap = 0
    t_start = time.time()
    door = door_of(ip, port, passwd, None, local_net)
    try:
        pending = []

        def arm():
            """sniff=on asked for what is sniffed: why not, or None"""
            said = spoken([name] + ([iface] if iface else []))
            why = sniff_arm(door, name, num)
            if not why:
                sys.stderr.write("cloonix: %s was not sniffed, done now: "
                                 "cnf %s sniff=on\n" % (said, said))
            elif not why.startswith("cnf "):
                why = "cnf %s sniff=on refused: %s" % (said, why)
            return why

        # what dump commands says first, so a nominal sniff is never refused
        lines = commands_now(door)
        air = lan_of(lines, name, iface) if iface.startswith("wlan") else ""
        if air:
            sys.stderr.write("cloonix: %s %s is captured with its air, "
                             "sniffing %s\n" % (name, iface, air))
            name, iface = air, ""
        num = sniff_num(lines, name, iface)
        armed = not sniffed_in(lines, name, iface)
        if armed:
            why = arm()
            if why:
                sys.stderr.write("cloonix: %s\n" % why)
        while True:
            door.send_json({"fctident": "pcap_open", "tid": 0, "name": name,
                            "num": num, "filter": filt, "batch": 1})
            why = sniff_open_answer(door, pending)
            if why is None:
                break
            # a wlan is captured with its air: the air is sniffed, armed if not
            if "is captured with its air: sniff " in why and iface:
                air = why.rsplit(" ", 1)[1]
                sys.stderr.write("cloonix: %s %s is captured with its air, "
                                 "sniffing %s\n" % (name, iface, air))
                name, iface, num = air, "", 0
                armed = False
                continue
            # Not sniffed: the user asked to sniff it, so it is made so.
            if not armed and ("not sniffed" in why or "not captured" in why):
                armed = True
                why = arm()
                if not why:
                    continue
            # the ok of sniff=on comes once its capture is up: a no is final
            sys.stderr.write("refused by the cloonix server: %s\n%s" % (
                why, FILTERS if why.startswith("bad filter") else
                not_there(name)[1:] + "\n" + "".join(
                    "  try   : %s\n" % to_paste("sniff", one, "--dump")
                    for one in lan_ends(name))))
            return 1

        door.no_timeout()
        last_nb = 0
        cnt_t0 = t_start = time.time()
        straight = pcap_straight(local_net, name, num) if mode == "pcap" and \
            door.local and local_net and not filt else None
        if filt:
            say.write("# waiting on %s %d for packets matching: %s\n"
                      % (name, num, filt))
            say.write("# everything else is dropped by the server and"
                      " never crosses the wire\n")
        else:
            say.write("# waiting for packets on %s %d, ctrl-c to"
                      " stop\n" % (name, num))
        say.flush()
        if straight:
            door.close()
            if pcap_link_type(straight[1]) in OWN_LINKS:
                say.write(OWN_SAID)
            pcap_copy(*straight)
            sys.stderr.write("the capture ended: its interface is gone, or "
                             "sniff=off\n")
            return 1
        while True:
            reply = pending.pop(0) if pending else door.recv_json()
            if reply is None:
                sys.stderr.write("the server closed the connection\n")
                return 1
            ident = reply.get("fctident", "")
            if ident == "status_ko":
                sys.stderr.write("the cloonix server ended the capture: %s\n"
                                 % reason(reply))
                return 1
            if ident != "pcap_traffic":
                continue
            if reply.get("name") != name or reply.get("num") != num:
                continue
            if mode == "pcap":
                data = pcap_bytes(reply)
                if reply.get("type") == 0 and pcap_link_type(data) in OWN_LINKS:
                    say.write(OWN_SAID)
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
                continue
            if mode == "count":
                # nothing decoded: what the chain delivers, what it dropped
                if reply.get("type", 1) == 0:
                    continue
                nb = reply.get("pkt_nb", 0)
                many = reply.get("nb", 1)
                if last_nb and nb > last_nb + 1:
                    cnt_gap += nb - last_nb - 1
                last_nb = nb + many - 1
                cnt_pkt += many
                b64 = reply.get("data", "")
                cnt_bytes += reply.get("len", len(b64) * 3 // 4 -
                                       b64.count("=", -2) - 16 * many)
                now = time.time()
                if now - cnt_t0 >= 1.0:
                    dt = now - cnt_t0
                    sys.stdout.write("%d pkt/s  %.1f Mbit/s  %d dropped\n"
                                     % (cnt_pkt / dt, cnt_bytes * 8 / dt / 1e6,
                                        cnt_gap))
                    sys.stdout.flush()
                    tot_pkt += cnt_pkt
                    tot_bytes += cnt_bytes
                    tot_gap += cnt_gap
                    cnt_pkt = cnt_bytes = cnt_gap = 0
                    cnt_t0 = now
                continue
            if reply.get("type", 1) == 0:
                hdr = binascii.a2b_base64(reply.get("data", ""))
                if mode == "line":
                    sys.stdout.write("hdr %s\n" % hdr.hex())
                elif mode == "bytes":
                    sys.stdout.write("hdr %s\n" % spaced_bytes(hdr))
                else:
                    sys.stdout.write("# pcap file header, link type %d\n"
                                     % pcap_link_type(hdr))
                sys.stdout.flush()
                continue
            for nb, sec, usec, cap, wire, data in sniffed_packets(reply):
                if t_zero is None:
                    t_zero = sec + usec / 1000000.0
                if mode == "dump":
                    sys.stdout.write(hex_dump(nb, sec, usec, t_zero, cap,
                                              wire, data))
                else:
                    sys.stdout.write("pkt %d %d.%06d %d/%d %s\n"
                                     % (nb, sec, usec, cap, wire,
                                        data.hex() if mode == "line"
                                        else spaced_bytes(data)))
            sys.stdout.flush()
    except KeyboardInterrupt:
        try:
            door.send_json({"fctident": "pcap_close", "tid": 0,
                            "name": name, "num": num})
        except Exception:
            pass
        if mode == "count":
            tot_pkt += cnt_pkt
            tot_bytes += cnt_bytes
            tot_gap += cnt_gap
            dt = max(time.time() - t_start, 0.001)
            sys.stdout.write("total %d packets %.1f MB in %.1fs: %d pkt/s "
                             "%.1f Mbit/s, %d dropped on the way\n"
                             % (tot_pkt, tot_bytes / 1e6, dt, tot_pkt / dt,
                                tot_bytes * 8 / dt / 1e6, tot_gap))
        say.write("\n")
        return 0
    finally:
        door.close()

# A cnf may start a process too (a snf for sniff=on, a port to bind for publish=),
# and the server answers when it is up.
ACK_BY_VERB = {
    "add":    60.0,
    "del":    30.0,
    "plug":   30.0,
    "unplug": 30.0,
    "cnf":    30.0,
    "save":   60.0,
}
ACK_DEFAULT = 2.0
# cnf <kvm> bt=<bt> answers once the kernel of the kvm drives its
# controller on the air: a kvm still booting has 180 s for its agent.
ACK_BT = 210.0

ACK_MUST_ANSWER = ("add", "del", "plug", "unplug", "cnf", "save")

# The wait of a question that is not a mutation, and of every connect.
WAIT_DEFAULT = 15.0

def ack_budget(argv, wait):
    """Seconds to wait for the answer of a mutation: --wait, when given."""
    if wait is not None:
        return wait
    if argv[:2] in (["dump", "ip"], ["dump", "map"]):
        return ACK_BY_VERB["cnf"]
    if argv[:1] == ["cnf"] and any(str(a).startswith("bt=") and
                                   str(a) != "bt=off" for a in argv):
        return ACK_BT
    return ACK_BY_VERB.get(argv[0] if argv else "", ACK_DEFAULT)

def spoken(argv):
    """The command as it was typed, for a message about it."""
    return " ".join(str(a) for a in argv)

def to_paste(*words):
    """A line of this net."""
    return "cloonix cli %s %s" % (CTX["net"] or "<net>", spoken(words))

# What is said when a verb does not succeed.
EXIT_REFUSED, EXIT_LOCAL, EXIT_BUG = 1, 2, 3

CTX = {"argv": [], "net": "", "ip": "", "port": 0, "nets": {}}

def ctx_set(**kw):
    CTX.update((k, v) for k, v in kw.items() if v not in (None, ""))

def fault(what, reason="", hints=(), code=EXIT_LOCAL):
    """What did not happen, the detail, commands to try; the exit code."""
    out = ["cloonix: %s" % what]
    if CTX["argv"]:
        out.append("  asked : %s" % spoken(CTX["argv"]))
    where = ""
    if CTX["net"]:
        where = "net %s" % CTX["net"]
    if CTX["ip"]:
        where += "%sthe server at %s:%s" % (" -- " if where else "",
                                            CTX["ip"], CTX["port"])
    if where:
        out.append("  where : %s" % where)
    if reason:
        for i, line in enumerate(str(reason).rstrip().splitlines()):
            out.append("  %s %s" % ("reason:" if i == 0 else "       ", line))
    for h in hints:
        out.append("  try   : %s" % h)
    sys.stderr.write("\n".join(out) + "\n")
    return code

def door_of(ip, port, passwd, timeout, net):
    """A connection to the server; the exit says why there is none."""
    try:
        return Doorways(ip, port, passwd, timeout)
    except OSError as err:
        raise SystemExit(fault(*connect_error(ip, port, err, net)))

def own_client():
    """The words that run this client again, with its config."""
    return [sys.executable, __file__] + (
        [] if CFG_ORIGIN in ("none", "cloonix_config.py") else
        ["--cfg", CFG_ORIGIN])

def one_slip(a, b):
    """One letter more, less, other, or two exchanged."""
    if a == b or abs(len(a) - len(b)) > 1:
        return False
    i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y),
             min(len(a), len(b)))
    return a[i+1:] == b[i+1:] or a[i:] == b[i+1:] or a[i+1:] == b[i:] or \
        a[i:i+2] == b[i:i+2][::-1] and a[i+2:] == b[i+2:]

def near(word, known):
    word = str(word).split("=")[0]
    fit = [k for k in map(str, known) if one_slip(word, k.split("=")[0]) or
           word != k and word.lower() == k.lower()]
    return ", %s meant?" % fit[0] if fit else ""

def the_net():
    """({name: kind} of what the net holds, its lines), empty when it does not
    answer."""
    comp = load_sibling("cloonix_completion")
    if not (comp and CTX["net"]):
        return {}, []
    comp.CL = sys.modules[__name__]
    lines = comp.asked(CTX["net"], CTX["nets"], "commands").get("items") or []
    return comp.kinds_of(lines), lines

def not_there(name, kinds=()):
    """The names of the net when that one is none of them, else ""."""
    names = sorted(n for n, k in (the_net()[0] if name else {}).items()
                   if (k in kinds if kinds else k != "lan"))
    if not names or name in names:
        return ""
    more = len(names) - 20
    return "\n  there : %s%s%s" % (
        " ".join(names[:20]), " and %d more" % more if more > 0 else "",
        near(name, names))

# what the images of the site are made of, and the names people give them
IMAGES = "alpine|arch|fedora|fedora45|leap|resolute|rocky|trixie"
OTHER_NAMES = {"debian": "trixie", "ubuntu": "resolute", "opensuse": "leap",
               "suse": "leap", "archlinux": "arch", "rockylinux": "rocky"}

def get_image(door, ip, kind, why):
    """An add refused for want of its image: fetched as apply does, when the
    net is of this machine and the site has it. (the exit of the get, None with
    no get; the refusal to say)"""
    import re
    m = re.match(r"(\S+) is not in ([^ ,:]+).*cloonix get \S+ fetches it", why)
    if not m:
        return None, why
    name = m.group(1)
    if not re.fullmatch(r"(%s)(_\w+)?|\w+_trixie" % IMAGES,
                        name.removesuffix(".qcow2")):
        return None, no_image(door, kind, *m.groups())
    get = needed("cloonix_get", "add")
    if name.endswith(".qcow2") != (kind == "kvm") or \
       get.in_bulk(name, get.BULK) or not of_this_machine(ip):
        return None, why
    try:
        get.find(*get.names_of(name))
    except get.Refused:
        return None, no_image(door, kind, *m.groups())
    except (OSError, ValueError, get.http.client.HTTPException) as err:
        return None, "%s\n%s: %s%s" % (
            why, get.site(), getattr(err, "reason", err), "\nthe files of the "
            "toy are an image too: self_rootfs" if kind == "cnt" and get.toy()
            else "")
    print("cloonix get %s" % name, flush=True)
    return get.run([name], get.BULK), why

def no_image(door, kind, name, bulk):
    """The refusal of an image the site has not: those of bulk, the near one."""
    stem, dot = name.split(".")[0].split(":")[0], kind == "kvm"
    got = answer_of(door, DUMP_REQ["images"], EXPECT["images"])
    there = sorted(i.get("name", "") for i in (got or {}).get("items") or []
                   if (i.get("kind") == "cnt") == (kind == "cnt"))
    known = OTHER_NAMES.get(stem.lower())
    meant = ", %s meant?" % (known + ".qcow2" * bool(dot)) if known else \
        ", %s meant?" % stem if stem in there else near(name, there)
    return "%s is not in %s%s\nin it: %s\nthose of the site: cloonix get%s" % (
        name, bulk, meant, " ".join(there) or "no image for add %s" % kind,
        "" if dot else "\none of Docker Hub: docker:%s" % name)

def lan_ends(lan):
    """The words of what is plugged on a lan."""
    return [spoken(w[4:-1]) for w in map(str.split, the_net()[1])
            if w[3:4] == ["plug"] and w[-1] == lan]

def disk_full(ip):
    """What holds the machines of the net has no room left, "" when it has."""
    place = HERE if os.path.exists(TOY_CNF) else "/var/lib/cloonix"
    try:
        disk = os.statvfs(place)
    except OSError:
        return ""
    left = disk.f_bavail * disk.f_frsize >> 20
    files = disk.f_favail if disk.f_files else 100
    return "the disk of %s is full, %d MB and %d files left" % (
        place, left, disk.f_favail) if (left < 20 or files < 100) and \
        of_this_machine(ip) else ""

def refused(ip, port, argv, msg, reply):
    """The server said no. Print what was asked and what came back."""
    why = reply.get("txt") or reply.get("reason") or ""
    sys.stderr.write("REFUSED by the cloonix server at %s:%d\n" % (ip, port))
    sys.stderr.write("  asked : %s\n" % spoken(argv))
    sys.stderr.write("  reason: %s\n" % (why.replace("\n", "\n          ") or
                                         "(the server gave none)"))
    if argv[0] != "add":
        there = not_there(msg.get("name"))
        sys.stderr.write(there and there[1:] + "\n")
    if ("is a container, that goes" in why or
            "is a kvm, that goes" in why) and \
       any(w.split("=")[0] in A2B_SETTINGS for w in argv):
        sys.stderr.write("  try   : an a2b on the cable, %s\n"
                         % to_paste("cnf", "<a2b>", argv[-1]))
    if argv[0] == "del":
        for one in lan_ends(msg.get("name")):
            sys.stderr.write("  try   : %s\n" % to_paste("unplug", one))
    if "the name %s is taken" % msg.get("name") in why:
        sys.stderr.write("  try   : another name, or before it: %s\n"
                         % to_paste("del", msg["name"]))
    image = [w for w in argv if "=" not in w and w[:1] != "-"][-1]
    if argv[:2] == ["add", "kvm"] and "." not in image:
        sys.stderr.write("  try   : %s.qcow2, the images of the kvm end so\n"
                         % image)
    full = disk_full(ip) if why.startswith("CNT ERROR") else ""
    if full:
        sys.stderr.write("  cause : %s\n" % full)
    elif why.startswith("No hardware virtualisation"):
        sys.stderr.write("  try   : cloonix check, or a container: add cnt "
                         "%s eth=1 trixie\n" % msg.get("name"))
    elif why.startswith("CNT ERROR") and "modprobe" not in why:
        sys.stderr.write(
            "  the container was refused by suid_power; the lines before its "
            "refusal are in the server log:\n"
            "    bundle: sudo journalctl -b | grep -i \"suid\\|box\"\n"
            "    toy:    ./<net>cmd shell, then grep -i \"suid\\|box\" "
            "/var/log/syslog\n")
    return 1

def no_answer(ip, port, argv, msg, budget, waited=0.0):
    """Nothing came back: no success for what must be answered."""
    if "".join(argv[:1]) not in ACK_MUST_ANSWER + ("rpc",) and \
       argv[:2] not in (["dump", "ip"], ["dump", "map"]):
        return 0
    sys.stderr.write(
        "NO ANSWER from the cloonix server at %s:%d after %.1fs (waited up to "
        "%gs)\n  asked : %s\n  %s\n  What the server has now:\n    %s\n"
        "  The server side:\n"
        "    bundle: sudo journalctl -b | grep -i \"cloonix\\|suid\\|box\"\n"
        "    toy:    ./<net>cmd shell, then grep -i \"cloonix\\|suid\\|box\" "
        "/var/log/syslog\n"
        "  Longer, if the machine is simply slow:\n"
        "    cloonix --wait %g cli ...\n" % (
            ip, port, waited, budget, spoken(argv),
            "It came back well before the wait ran out, so the server closed "
            "the\n  connection rather than took too long." if waited <
            budget * 0.5 else "This verb is answered when it has worked and "
            "when it has failed,\n  so neither happened in that time.",
            to_paste("dump commands"), budget * 4))
    return 1

def answer_of(door, msg, ident):
    """The answer of that name to msg, None when none came."""
    door.send_json(msg)
    while True:
        got = door.recv_json()
        if got is None or got.get("fctident") == ident:
            return got

def command_lines(door):
    """The lines of dump commands, one round trip, None when none came."""
    got = answer_of(door, DUMP_REQ["commands"], EXPECT["commands"])
    return got and (got.get("items") or [])

def commands_now(door):
    """The words of each line of dump commands."""
    return [l.split() for l in command_lines(door) or []]

def is_kind(ip, port, passwd, timeout, name, kind):
    try:
        door = Doorways(ip, port, passwd, timeout)
    except OSError:
        return False
    try:
        return any(w[3:6] == ["add", kind, name] for w in commands_now(door))
    finally:
        door.close()

def lan_of(lines, name, itf):
    """The lan, or air, of an interface as dump commands has it, "" on
    none. A wlan on the air of its kind is in no plug line. Compared by
    number: no interface named is the first, eth0, A, gw1 or pdn1."""
    kind, nb_wlan, num = "", 0, iface_num(itf) if itf else 0
    for w in lines:
        if len(w) < 6 or w[4] != name and w[5:6] != [name]:
            continue
        if w[3] == "add" and w[5] == name:
            kind = w[4]
            nb_wlan = int(dict(x.split("=", 1) for x in w if "=" in x)
                          .get("wlan", 0))
        elif w[3] in ("plug", "unplug") and w[4] == name and \
             num == (iface_num(w[5]) if len(w) > 6 else 0):
            return w[-1] if w[3] == "plug" else ""
    if itf.startswith("wlan") and int(itf[4:]) < nb_wlan:
        return CNTWIFI if kind == "cnt" else KVMWIFI
    return ""

def cables_of(lines, name):
    """{interface: its lan, "" on none} of a cnt, a kvm, an a2b."""
    w = next((w for w in lines if w[3] == "add" and w[5:6] == [name]), [""] * 5)
    nb = next((int(x[4:]) for x in w if x.startswith("eth=")), 0) \
        if w[4] in ("cnt", "kvm") else 0
    return dict((i, lan_of(lines, name, i)) for i in
                (("A", "B") if w[4] == "a2b" else
                 ["eth%d" % i for i in range(nb)]))

def link_name(one, two, taken):
    """The lan of a cable between two items, the canvas does the same: their
    names in the order of the line, 29 letters of each at most, pc1-r1; then
    pc1-r1-2, pc1-r1-3 ... when a lan or an item has that name."""
    name, nb = "%s-%s" % (one[:29], two[:29]), 1
    while name + ("-%d" % nb if nb > 1 else "") in taken:
        nb += 1
    return name + ("-%d" % nb if nb > 1 else "")

def join(door, lines, words, budget):
    """plug <name> [<interface>] <name> [<interface>]: a cable between two
    items, by the lan that one of them is on already or by one named after
    them. With no interface, the first free one."""
    ends, kinds = [], dict((w[5], w[4]) for w in lines if w[3] == "add")
    for word in words:
        if is_iface(word) and ends and not ends[-1][1]:
            ends[-1][1] = word
        else:
            ends.append([word, ""])
    if len(words) == 3 and is_iface(words[2]) and words[1] not in kinds:
        return fault("plug %s: %s is the word of an interface, and a lan or an "
                     "air is never named so" % (spoken(words), words[2]), "",
                     (to_paste("plug", words[0], words[2], words[1]),))
    if len(words) == 3 and words[0] not in kinds and words[1] in kinds and \
       is_iface(words[2]):
        return fault("%s is no item: the item first, then the lan" % words[0],
                     "", (to_paste("plug", *words[1:], words[0]),))
    for end in ends:
        if end[0] not in kinds:
            return fault("no item is called %s" % end[0], not_there(end[0])
                         .strip().replace("there :", "the net has"), (),
                         EXIT_REFUSED)
        has = cables_of(lines, end[0])
        if kinds[end[0]] in ("sat", "lte", "nr") and not end[1]:
            return fault("%s is a %s: which of its interfaces" % (
                end[0], kinds[end[0]]), "", (to_paste("plug", *words, {
                    "sat": "gw1", "lte": "pdn1", "nr": "dn1"}[
                        kinds[end[0]]]),), EXIT_REFUSED)
        if end[1].startswith("wlan"):
            return fault("a wlan is on an air, with no cable", "",
                         (to_paste("plug", *end, "air1"),), EXIT_REFUSED)
        if has and not end[1]:
            end[1] = next((i for i in has if not has[i]), "")
            if not end[1]:
                return fault("%s has no interface free" % end[0], " ".join(
                    "%s on %s" % x for x in has.items()), (), EXIT_REFUSED)
    said = [" ".join(e).strip() for e in ends]
    if len(ends) != 2 or ends[0] == ends[1]:
        return fault("a cable has two ends", "",
                     (to_paste("plug pc1 eth0 r1 eth0"),))
    now = [lan_of(lines, *e) for e in ends]
    if all(now) and now[0] != now[1]:
        return fault("both are cabled, %s on %s, %s on %s" % (
            said[0], now[0], said[1], now[1]), "", [
                to_paste("unplug", one) for one in said], EXIT_REFUSED)
    lan = now[0] or now[1] or link_name(ends[0][0], ends[1][0], set(kinds) | {
        w[-1] for w in lines if w[3] == "plug"})
    done = []
    for (name, itf), on in zip(ends, now):
        msg = {"fctident": "add_lan_endp", "tid": 0, "name": name,
               "num": iface_num(itf) if itf else 0, "lan": lan}
        got = {"fctident": "status_ok"} if on else status_of(door, msg, budget)
        if got.get("fctident") != "status_ok":
            for one in done:
                status_of(door, one, budget)
            return fault("%s: the plug onto %s was refused" % (
                " ".join([name, itf]).strip(), lan),
                         reason(got) if got else "no answer", (), EXIT_REFUSED)
        done += [dict(msg, fctident="del_lan_endp")] * (not on)
    sys.stderr.write("cloonix: %s and %s are on %s%s\n" % (
        said[0], said[1], lan, " already" if all(now) else ""))
    return 0

def cable_first(door, msg, budget, itf, words):
    """What the net settles before a plug or an unplug: an unplug without
    a lan finds it, a plug onto the lan it is on is done already, a plug of
    an eth cabled elsewhere unplugs it first. None to go on, else the exit
    code."""
    name = msg["name"]
    said = " ".join([name] + ([itf] if itf else []))
    lines = commands_now(door)
    # the name of an item is no lan: a cable to it
    if msg["fctident"] == "add_lan_endp" and (msg["lan"] is None or any(
            w[3] == "add" and w[5:6] == [msg["lan"]] for w in lines)) and \
       not itf.startswith("wlan"):
        return join(door, lines, words, budget)
    now = lan_of(lines, name, itf)
    if msg["fctident"] == "del_lan_endp":
        # on none: the server says whether there is such an interface
        msg["lan"] = msg["lan"] or now
        return None
    if now and now == msg["lan"]:
        sys.stderr.write("cloonix: %s is on %s already\n" % (said, now))
        return 0
    # a wlan changes air in one move of the server
    if not now or itf.startswith("wlan"):
        return None
    got = status_of(door, dict(msg, fctident="del_lan_endp", lan=now), budget)
    # another client moving it meanwhile: the next turn starts from where
    # it is then
    if got.get("fctident") != "status_ok":
        if lan_of(commands_now(door), name, itf) != now:
            return None
        return fault("%s: the unplug from %s was refused" % (said, now),
                     reason(got) if got else "no answer", (), EXIT_REFUSED)
    got = status_of(door, msg, budget)
    if got.get("fctident") == "status_ok":
        sys.stderr.write("cloonix: %s was on %s, moved to %s\n"
                         % (said, now, msg["lan"]))
        return 0
    if lan_of(commands_now(door), name, itf):
        return None
    # refused where it was going: put back where it was
    back = status_of(door, dict(msg, lan=now), budget)
    # made again if it was alone there
    if any(w[3:] == ["cnf", now, "stp=on"] for w in lines):
        status_of(door, {"fctident": "lan_cnf", "tid": 0, "name": now,
                         "cmd": "stp=on"}, budget)
    return fault("%s: the plug onto %s was refused" % (said, msg["lan"]),
                 reason(got) if got else "no answer",
                 () if back.get("fctident") == "status_ok" else
                 (to_paste("plug", said, now),), EXIT_REFUSED)

def reason(got):
    """Why the server said no."""
    return got.get("txt") or got.get("reason") or "(none given)"

def status_of(door, msg, budget):
    """One request and the status it gets, {} when none came."""
    door.send_json(msg)
    door.sock.settimeout(budget)
    while True:
        got = door.recv_json()
        if got is None:
            return {}
        if got.get("fctident") in ("status_ok", "status_ko"):
            return got

def cable(ip, port, door, argv, msg, budget, raw):
    """A plug or an unplug, asked again when another client cabled the
    interface meanwhile, the next turn reading where it is to move it, or
    when the request ahead of it on the item outlasted the wait of the
    server."""
    itf = argv[2] if len(argv) > 2 and is_iface(argv[2]) else ""
    deadline = time.time() + budget
    while True:
        said = cable_first(door, msg, budget, itf, argv[1:])
        if said is not None:
            return said
        got = status_of(door, msg, max(deadline - time.time(), 1.0))
        why = reason(got)
        if got.get("fctident") != "status_ko" or \
           not ("already cabled" in why or "did not end in" in why) or \
           time.time() > deadline:
            break
        time.sleep(0.5)
    if not got:
        return no_answer(ip, port, argv, msg, budget, budget)
    if got.get("fctident") == "status_ko":
        return refused(ip, port, argv, msg, got)
    if raw:
        json_print(got)
    elif not msg["lan"]:
        sys.stderr.write("cloonix: %s is on no lan, nothing to unplug\n"
                         % spoken([msg["name"]] + ([itf] if itf else [])))
    return 0

def takes(argv):
    """What a line takes, and the word that its place does not."""
    comp = load_sibling("cloonix_completion")
    if not comp:
        return ""
    line = ["cli", CTX["net"] or "<net>"] + list(argv)
    if argv[:2] == ["add", "lan"]:
        return "  reason: a lan is made by the first plug on it\n" \
               "  try   : cloonix cli %s plug <name> eth0 %s\n" % (
                   line[1], argv[2] if len(argv) > 2 else "<lan>")
    kept = comp.trim_to_menu(sys.modules[__name__], line)
    syntax = comp.complete_usage(kept)
    said = "  takes : %s\n" % syntax if syntax else ""
    if len(kept) < len(line):
        words = [w for t in syntax.split() for w in comp.choices(t)]
        meant = near(line[len(kept)], words)
        said += "  reason: '%s' is none of them%s\n" % (line[len(kept)], meant)
        if argv[0] == "add" and len(kept) == 3 and not meant:
            said += "  try   : cloonix cli %s add cnt %s eth=1 trixie\n" % (
                line[1], argv[1])
        return said
    entry = comp.complete_entry(kept)
    if entry and entry[2]:
        said += "  as    : cloonix %s\n" % spoken(kept[:len(entry[0])] +
                                                  entry[2])
    return said

def do_msg(ip, port, passwd, argv, timeout, raw, wait=None,
           nets=None, local_net=None):
    """Send one message, print what comes back: the answer of its own of a dump
    or of why, the status of the others."""
    if not argv:
        return 2

    if argv[0] == "rpc":
        if len(argv) != 2:
            sys.stderr.write("rpc wants one json argument\n")
            return 2
        try:
            msg = json_object(argv[1])
        except ValueError as err:
            sys.stderr.write("that is not valid json: %s\n" % err)
            return 2
        if not isinstance(msg, dict):
            sys.stderr.write("rpc wants one json object, {...}\n")
            return 2
        expect = None
    else:
        msg = to_json(argv, nets, local_net)
        if msg is None:
            sys.stderr.write("cloonix: a word is missing or not known: %s\n%s"
                             % (spoken(argv), takes(argv)))
            return 2
        if argv[0] == "dump":
            expect = ("ovs_cmd_resp" if argv[1] in LINE_TOOLS
                      else EXPECT.get(argv[1]))
        elif argv[0] == "why":
            expect = "ovs_cmd_resp"
        else:
            expect = None

    try:
        door = Doorways(ip, port, passwd, timeout)
    except OSError as err:
        if argv == ["stop"] and err.errno == errno.ECONNREFUSED and \
                of_this_machine(ip):
            sys.stderr.write("cloonix: %s is not running\n"
                             % (local_net or "%s:%d" % (ip, port)))
            return EXIT_LOCAL
        return fault(*connect_error(ip, port, err, local_net))
    try:
        # a wlan is captured with its air: the air is armed
        if argv[0] == "cnf" and msg.get("fctident") == "snf_add" and \
           msg.get("num", 0) >= WLAN_NUM_BASE:
            itf = "wlan%d" % (msg["num"] - WLAN_NUM_BASE)
            air = lan_of(commands_now(door), msg["name"], itf)
            if not air:
                return fault("%s %s is on no air, nothing to capture"
                             % (msg["name"], itf))
            sys.stderr.write("cloonix: %s %s is captured with its air: cnf "
                             "%s sniff=%s\n" % (msg["name"], itf, air,
                             "on" if msg["val"] else "off"))
            msg = dict(msg, name=air, num=0)
        # rpc is sent as it is
        if argv[0] != "rpc" and \
           msg.get("fctident") in ("add_lan_endp", "del_lan_endp"):
            return cable(ip, port, door, argv, msg, ack_budget(argv, wait),
                         raw)
        if msg.get("fctident") == "c2c_add":
            door.send_json(msg, val=DOORS_VAL_C2C)
        else:
            door.send_json(msg)
        if expect is None:
            budget = ack_budget(argv, wait)
            deadline = time.time() + budget
            reply = None
            heard = False
            while True:
                left = deadline - time.time()
                if left <= 0:
                    break
                door.sock.settimeout(left)
                got = door.recv_json()
                if got is None:
                    break
                ident = got.get("fctident", "")
                if ident in ("status_ok", "status_ko"):
                    reply = got
                    break
                heard = True
                if "raw" in got:
                    sys.stderr.write("undecodable answer from the server: "
                                     "%r\n" % got["raw"][:300])
                if raw:
                    json_print(got)

            if reply is None and argv[0] == "rpc" and heard:
                return 0
            # the doors close first, the directory of the net goes after
            while argv == ["stop"] and local_net and of_this_machine(ip) and \
                    os.path.exists("/var/lib/cloonix/" + local_net) and \
                    time.time() < deadline:
                time.sleep(0.01)
            if reply is None:
                return no_answer(ip, port, argv, msg, budget,
                                 budget - max(deadline - time.time(), 0))

            ident = reply.get("fctident", "")
            if ident == "status_ko":
                why = reply.get("txt") or reply.get("reason") or ""
                if argv[0] == "add":
                    code, reply["txt"] = get_image(door, ip, argv[1], why)
                    if code == 0:
                        door.close()
                        return do_msg(ip, port, passwd, argv, timeout, raw,
                                      wait, nets, local_net)
                    if code:
                        return code
                return refused(ip, port, argv, msg, reply)
            if raw:
                json_print(reply)
            # whatip= is a question: its answer is the text of the ok
            elif str(msg.get("cmd", "")).startswith("whatip="):
                said = reply.get("txt") or reply.get("reason") or ""
                print(said[3:] if said.startswith("OK=") else said)
            # so is show of a sat, an lte, an air or the map: its state
            elif msg.get("fctident") in ("sat_cnf", "lte_cnf", "map_cnf") and \
                 msg.get("cmd") in ("show", "show events"):
                print(reply.get("txt") or "")
            # a cable cut or whole already says so, as a plug does
            elif msg.get("fctident") == "link_cnf" and \
                 str(reply.get("txt", "")).startswith("ok, "):
                sys.stderr.write("cloonix: %s: %s\n"
                                 % (spoken(argv), reply["txt"][4:]))
            return 0
        while True:
            reply = door.recv_json()
            if reply is None:
                return fault(
                    "no answer to %s within the %gs timeout" % (argv[0],
                                                               timeout)
                    if door.quiet else
                    "the server closed the connection before it answered",
                    "the server never sent a %s" % expect,
                    ("cloonix --wait 60 cli %s %s" % (CTX["net"] or "<net>",
                                                      spoken(argv)),
                     to_paste("dump commands")),
                    EXIT_REFUSED)
            if reply.get("fctident") == "status_ko":
                return refused(ip, port, argv, msg, reply)
            if reply.get("fctident") == expect:
                if expect == "ovs_cmd_resp" and not raw:
                    print(render_lines(reply))
                    if argv[0] == "why" and reply.get("status"):
                        sys.stderr.write(not_there(argv[1])[1:] + "\n")
                    return 1 if reply.get("status") else 0
                if argv[1] == "pid" and not raw:
                    print(render_pid(reply))
                elif argv[1] == "images" and not raw:
                    print(render_images(reply))
                elif argv[1] == "commands" and not raw:
                    print("\n".join(reply.get("items") or []))
                elif argv[1] == "topo" and not raw:
                    print(render_topo_short(reply))
                elif argv[1] == "drawing" and not raw:
                    print(render_atop(reply))
                else:
                    json_print(reply)
                return 0
    except IOError as err:
        if isinstance(err, BrokenPipeError) and stdout_gone():
            raise
        sys.stderr.write("%s\n" % err)
        return 2
    finally:
        door.close()

# the words of doorways, said to who reads them; cloonix_cxp_cli.c has them too
LEG_REFUSED = {
    "KO_name_not_found": ", no machine of that name in the net",
    "KO_ping_to_agent": ", its agent does not answer: it boots still, or "
                        "\"cloonix cli <net> why\" says more",
    "KO_bad_connection": ", its agent is not connected yet: it boots still, "
                         "or \"cloonix cli <net> why\" says more",
    "KO": ", its agent cannot run a command in it, \"cloonix cli <net> why\" "
          "says more"}


class GuestLeg(Doorways):
    """A doorways leg wired through to a program inside one guest."""

    def __init__(self, ip, port, passwd, vm, timeout=15):
        self.vm = vm
        Doorways.__init__(self, ip, port, passwd, timeout)

    def _open_link(self):
        req = "DBSSH_CLI_DOORS_REQ name=%s cookie=%s wire=%d" % (
              self.vm, CXP_COOKIE, CLOONIX_WIRE_VERSION)
        self.send_raw(req.encode("utf-8") + (UNSIGNED if self.local else b"\0"),
                      type_=DOORS_TYPE_DBSSH, val=DOORS_VAL_INIT_LINK)
        got = self.recv()
        if got is None:
            raise IOError("no answer to the leg request: wrong password, or "
                          "the server is not listening")
        _type, val, payload = got
        txt = payload.decode("utf-8", "replace").rstrip("\0")
        if val == DOORS_VAL_LINK_KO or txt.startswith("KO"):
            word = txt.split()[0] if txt.split() else ""
            why = LEG_REFUSED.get(word, "")
            if word == "KO_name_not_found" and self.vm in the_net()[0]:
                why = ", a machine with no agent: its Console, in the canvas"
            raise IOError("cloonix refused the leg to '%s': %s%s%s" % (
                          self.vm, word, why,
                          not_there(self.vm, ("cnt", "kvm"))))
        if not txt.startswith("OK"):
            raise IOError("unexpected answer to the leg request: %r" % txt)

    def write(self, data):
        """Raw bytes toward the program inside the guest."""
        if data:
            self.send_raw(data, type_=DOORS_TYPE_DBSSH, val=DOORS_VAL_NONE)

    def read(self):
        """Next chunk of raw bytes from the guest, or None at end."""
        got = self.recv()
        if got is None:
            return None
        _type, val, payload = got
        if val in (DOORS_VAL_LINK_OK, DOORS_VAL_INIT_LINK):
            return b""
        return payload

class UnixLeg:
    """A GuestLeg straight onto a unix socket, --via-unix: cloonix-cxp-srv
    alone, no cloonix in the path."""

    def __init__(self, path, timeout=15):
        self.timeout = timeout
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(timeout)
        try:
            self.sock.connect(path)
        except OSError as err:
            self.sock.close()
            raise OSError(err.errno, "%s: %s" % (path, err.strerror))

    def write(self, data):
        if isinstance(data, str):
            data = data.encode()
        self.sock.sendall(data)

    def read(self):
        try:
            data = self.sock.recv(65536)
        except socket.timeout:
            return b""
        return data if data else None

    def no_timeout(self):
        self.sock.settimeout(None)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

def do_probe(ip, port, passwd, vm, timeout):
    """cli <net> trace probe <guest>: where the pipe into a guest breaks, its
    five layers one at a time: the tcp to proxymous, the hmac, the leg by the
    name of the guest, its agent, cloonix-cxp-srv, which never speaks first:
    silence at the far end is the healthy answer."""
    wait = min(timeout, 5.0)
    print("probe '%s' through the cloonix at %s:%d" % (vm, ip, port))

    def step(name, verdict, note=""):
        print("  %-20s %-14s %s" % (name, verdict, note))

    try:
        leg = GuestLeg(ip, port, passwd, vm, timeout)
    except OSError as err:
        if getattr(err, "errno", None) is not None:
            step("tcp to proxymous", "FAILED", err)
            print("\nnothing is listening there, so no layer above it was "
                  "reached and the\nguest is not implicated at all.\n"
                  "  try   : cloonix start %s" % (CTX["net"] or "<net>"))
        else:
            step("tcp to proxymous", "ok", "something is listening")
            step("leg to '%s'" % vm, "FAILED", err)
            if "KO_name_not_found" in str(err):
                return 2
            print("\nthe tcp is up, so the server is refusing the leg and "
                  "the network is not\nat fault. Two things do that: a "
                  "cloonix_passwd this server does not\nshare, or a wire "
                  "version it does not speak.")
        return 2

    step("socket of doorways" if leg.sock.family == socket.AF_UNIX else
         "tcp to proxymous", "ok", "something is listening")
    step("hmac on the frame", "ok", "the cloonix_passwd of this net matches")
    step("leg to '%s'" % vm, "ok", "the server knows the guest and routed it")

    try:
        # b"" is a frame with nothing for us
        got, deadline = b"", time.time() + wait
        while got == b"" and time.time() < deadline:
            leg.sock.settimeout(max(deadline - time.time(), 0.001))
            got = leg.read()
        if got == b"" or got is None and leg.quiet:
            step("agent + virtio", "ok", "the leg stayed up for %.1fs" % wait)
            step("far end", "silent", "which is what cloonix-cxp-srv does")
            print("\nthe pipe is whole end to end. ssh, scp and files to "
                  "'%s' have nothing\nin their way, so a failure of one of "
                  "those is in what it asks for and\nnot in how it gets "
                  "there." % vm)
            return 0

        if not got:
            step("agent + virtio", "ok", "the server routed the leg")
            step("far end", "CLOSED", "it hung up without a word")
            print("\nthe guest side dropped the leg, so the agent could not "
                  "hand the bytes\nto cloonix-cxp-srv inside '%s': it is not "
                  "running there, or the\ninsider-agents iso in that guest is "
                  "not the one this client speaks to." % vm)
            return 1

        step("agent + virtio", "ok", "%d bytes came back" % len(got))
        step("far end", "spoke first", bytes(got[:40]))
        print("\ncloonix-cxp-srv is silent until it is spoken to, so "
              "something else is on\nthe other end of the cookie. The bytes "
              "above are what it said.")
        return 1
    finally:
        leg.close()

OP_EXEC, OP_PTY, OP_STDIN, OP_EOF, OP_WINCH = 1, 2, 3, 4, 5
OP_PUT, OP_DATA, OP_END, OP_GET = 6, 7, 8, 9
OP_STDOUT, OP_STDERR, OP_EXIT, OP_ERROR = 0x81, 0x82, 0x83, 0x84
OP_META, OP_GDATA, OP_GEND = 0x85, 0x86, 0x87
OP_PUTTREE, OP_ENTRY, OP_GETTREE, OP_GENTRY = 0x0A, 0x0B, 0x0C, 0x8B
OP_LIST = 0x0D

class Cxp:
    """The message layer above a GuestLeg."""

    def __init__(self, leg):
        self.leg = leg
        self.buf = bytearray()
        self.lock = _thread.allocate_lock()
        # Where a transfer really landed, from the EXIT payload of the guest.
        self.exit_info = {}
        self.cut = False

    def __enter__(self):
        # From here the guest drives the pace, however long it takes.
        self.leg.no_timeout()
        return self

    def __exit__(self, *_):
        self.leg.close()

    def send(self, op, payload=b""):
        if isinstance(payload, dict):
            payload = json_text(payload).encode()
        elif isinstance(payload, str):
            payload = payload.encode()
        with self.lock:
            self.leg.write(struct.pack(">IB", len(payload) + 1, op) + payload)

    def recv(self):
        """(op, payload) or None when the pipe closes."""
        while True:
            if len(self.buf) >= 5:
                ln = struct.unpack(">I", self.buf[:4])[0]
                if not 0 < ln <= MAX_ANSWER:
                    raise IOError("the guest sends a message of %d bytes, "
                                  "%d at most" % (ln, MAX_ANSWER))
                if len(self.buf) >= 4 + ln:
                    op = self.buf[4]
                    payload = bytes(memoryview(self.buf)[5:4 + ln])
                    del self.buf[:4 + ln]
                    return op, payload
            chunk = self.leg.read()
            if chunk is None:
                return None
            self.buf += chunk

    def pump(self, on_out, on_err):
        """Run until EXIT or ERROR. Returns the exit code."""
        while True:
            got = self.recv()
            if got is None:
                self.cut = True
                return 255
            op, payload = got
            if op == OP_STDOUT:
                on_out(payload)
            elif op == OP_STDERR:
                on_err(payload)
            elif op == OP_EXIT:
                try:
                    info = json_object(payload.decode())
                except ValueError:
                    return 0
                self.exit_info = info if isinstance(info, dict) else {}
                return int(self.exit_info.get("code", 0))
            elif op == OP_ERROR:
                guest_error(payload)
                return 255

def clean(text):
    """A text of a guest or of a file as a terminal can take it: a control
    character, which may be a command to the terminal, is a ?."""
    return "".join(c if c.isprintable() or c in "\n\t" else "?"
                   for c in str(text))

def guest_says(payload):
    """What the guest says of a command or a transfer that ended badly."""
    try:
        return json_object(payload.decode()).get("txt", "")
    except (ValueError, AttributeError):
        return payload.decode("utf-8", "replace")

def guest_error(payload):
    said = clean(guest_says(payload)).rstrip()
    sys.stderr.write("guest: %s%s\n" % (said, ", add -r to copy it whole" * (
        said.endswith("is a directory"))))

def start_stdin_thread(cxp):
    """Our stdin into the running command, then its end."""
    def run():
        try:
            while True:
                # os.read, not sys.stdin.buffer: a daemon thread parked in a
                # BufferedReader holds its lock at interpreter exit.
                data = os.read(0, 32768)
                if not data:
                    break
                cxp.send(OP_STDIN, data)
        except (OSError, ValueError):
            pass
        try:
            cxp.send(OP_EOF)
        except (OSError, IOError):
            pass
    _thread.start_new_thread(run, ())

def term_size():
    try:
        import shutil
        sz = shutil.get_terminal_size((80, 24))
        return sz.columns, sz.lines
    except Exception:
        return 80, 24

def raw_mode_on():
    """Every keystroke to the guest, ctrl-c too. What to restore, None when
    stdin is no terminal."""
    import signal
    if not sys.stdin.isatty():
        return None
    try:
        import termios, tty
        fd = sys.stdin.fileno()
        saved = termios.tcgetattr(fd)
        # an end by a signal passes by raw_mode_off too
        for sig in (signal.SIGTERM, signal.SIGHUP):
            signal.signal(sig, lambda nb, _frm: sys.exit(128 + nb))
        # TCSANOW: the default TCSAFLUSH would drop what was typed ahead.
        tty.setraw(fd, termios.TCSANOW)
        return (fd, saved)
    except Exception:
        return None

def raw_mode_off(saved):
    if not saved:
        return
    try:
        import termios
        fd, attrs = saved
        termios.tcsetattr(fd, termios.TCSADRAIN, attrs)
    except Exception:
        pass

def winch_on(cxp):
    """Tell the guest when the window is resized."""
    import signal
    def handler(_sig, _frm):
        cols, rows = term_size()
        try:
            cxp.send(OP_WINCH, {"cols": cols, "rows": rows})
        except (OSError, IOError):
            pass
    try:
        signal.signal(signal.SIGWINCH, handler)
    except (ValueError, OSError):
        pass

def human(n):
    """A size a person reads at a glance."""
    n = float(n)
    for unit in ("B", "KB", "MB", "GB"):
        if (n < 1024.0) or (unit == "GB"):
            if unit == "B":
                return "%d B" % int(n)
            return "%.1f %s" % (n, unit)
        n /= 1024.0

class Progress:
    """One line of stderr rewritten while a transfer runs, on a terminal."""

    GAP = 0.15

    def __init__(self, what, total=None):
        self.on = sys.stderr.isatty()
        self.what = what
        self.total = total
        self.done = 0
        self.items = 0
        self.t0 = time.time()
        self.last = 0.0

    def item(self):
        self.items += 1

    def add(self, n):
        self.done += n
        self._show(False)

    def _line(self):
        el = time.time() - self.t0
        out = "%s  %s" % (self.what, human(self.done))
        if self.total:
            out += " / %s  %d%%" % (human(self.total),
                                    int(100.0 * self.done /
                                        max(self.total, 1)))
        if self.items:
            out += "  %d file%s" % (self.items,
                                    "" if self.items == 1 else "s")
        # Below a fifth of a second the figure is noise, not a rate.
        if el > 0.2:
            out += "  %s/s" % human(self.done / el)
        return out + "  %.1fs" % el

    def _show(self, force):
        if not self.on:
            return
        now = time.time()
        if (not force) and (now - self.last < self.GAP):
            return
        self.last = now
        sys.stderr.write("\r\033[K" + self._line())
        sys.stderr.flush()

    def end(self):
        self._show(True)
        if self.on:
            sys.stderr.write("\n")
            sys.stderr.flush()

# programs a course asks, and the image that has them
OF_IMAGE = {"vtysh": "frr_trixie", "iperf3": "flow_trixie",
            "hping3": "flow_trixie", "socat": "flow_trixie",
            "trafgen": "flow_trixie"}

# what a machine is asked to reach by a name
BY_NAME = ("ping", "traceroute", "tracepath", "mtr", "ssh", "nc", "curl")

def no_program(cmd):
    """Said in a terminal, of a command that has ended by 127."""
    import re
    word = cmd.split()[0].split("/")[-1] if cmd.split() else ""
    image = OF_IMAGE.get(word)
    if sys.stderr.isatty() and re.fullmatch(r"[\w.+-]+", word):
        sys.stderr.write("cloonix: the image of that machine has no %s%s\n" % (
            word, "; %s has it: add cnt <name> eth=1 %s" % (image, image)
            if image else ""))

def on_leg(mkleg, play, *args):
    """play(cxp, *args) on a leg of its own: its exit code."""
    try:
        cxp = Cxp(mkleg())
    except OSError as err:
        if err.errno and CTX["ip"]:
            return fault(*connect_error(CTX["ip"], CTX["port"], err,
                                        CTX["net"]))
        sys.stderr.write("%s\n" % err)
        return 2
    with cxp:
        return play(cxp, *args)

def do_ssh(mkleg, argv):
    return on_leg(mkleg, ssh_ends, argv)

def ssh_ends(cxp, argv):
    code = ssh_play(cxp, argv)
    if cxp.cut:
        sys.stderr.write("cloonix: the link to %s was cut: deleted, started "
                         "again, or its net stopped\n"
                         % getattr(cxp.leg, "vm", "the guest"))
    return code

def ssh_play(cxp, argv):
    def say(stream):
        return lambda data: (stream.write(data), stream.flush())
    out = say(sys.stdout.buffer)
    cmd = argv[0] if argv else ""
    if len(argv) > 1:
        import shlex
        cmd = shlex.join(argv)
    # no terminal here: a shell that reads its lines and ends with them
    if not cmd and not sys.stdin.isatty():
        cmd = "exec $(command -v bash || echo sh)"
    if cmd:
        cxp.send(OP_EXEC, {"cmd": cmd})
        start_stdin_thread(cxp)
        code = cxp.pump(out, say(sys.stderr.buffer))
        if code == 127:
            no_program(cmd)
        return code

    # Interactive: a shell on a pty in the guest.
    cols, rows = term_size()
    cxp.send(OP_PTY, {"cmd": "", "cols": cols, "rows": rows})
    saved = raw_mode_on()
    winch_on(cxp)
    try:
        start_stdin_thread(cxp)
        # A pty merges stderr into stdout, exactly as a terminal does.
        return cxp.pump(out, out)
    finally:
        raw_mode_off(saved)

def guest_path(word):
    """(guest, path) of <vm>:<path>, None for a file of this machine: a ":"
    after a "/" is in its name, ./a:b. A path with no "/" in front is from
    the home of the guest, as ssh starts there."""
    vm, colon, path = word.partition(":")
    if not colon or "/" in vm:
        return None
    return vm, path if path[:1] in ("/", "~") else "~/" + path

def do_scp(mkleg_for, argv):
    """cloonix cli scp [-r] <net> <src> <dst>, one side being <vm>:<path>."""
    recursive = False
    rest = []
    for a in argv:
        if a in ("-r", "-R", "--recursive"):
            recursive = True
        else:
            rest.append(a)
    if len(rest) != 2:
        sys.stderr.write("scp wants a source and a destination\n"
                         "  cloonix cli <net> scp <file> <vm>:<path>\n"
                         "  cloonix cli <net> scp <vm>:<path> <file>\n"
                         "  cloonix cli <net> scp -r <dir> <vm>:<path>\n")
        return 2
    src, dst = rest
    if guest_path(src) and guest_path(dst):
        sys.stderr.write("one of the two paths is a file of this machine, "
                         "./a:b for a name with a colon; from a guest to "
                         "another: cloonix cli <net> files <vm> <vm>\n")
        return 2
    if guest_path(src):
        vm, rpath = guest_path(src)
        if recursive:
            return scp_get_dir(mkleg_for(vm), rpath, dst)
        return scp_get(mkleg_for(vm), rpath, dst)
    if guest_path(dst):
        vm, rpath = guest_path(dst)
        if not os.path.exists(src):
            return fault("%s: No such file or directory" % src, "the directory "
                         "here is %s" % os.getcwd())
        if recursive:
            return scp_put_dir(mkleg_for(vm), src, rpath)
        if os.path.isdir(src):
            sys.stderr.write("%s is a directory, add -r to copy it whole\n"
                             % src)
            return 2
        return scp_put(mkleg_for(vm), src, rpath)
    return fault("one of the two paths must be <vm>:<path>", "",
                 (to_paste("scp", *((src + ":", dst) if os.path.exists(dst) and
                                    not os.path.exists(src) else
                                    (src, dst + ":"))),))

def send_file(cxp, src, prog):
    while True:
        chunk = src.read(DATA_ROOM)
        if not chunk:
            return
        cxp.send(OP_DATA, chunk)
        prog.add(len(chunk))

def scp_put(mkleg, local, rpath):
    try:
        st = os.stat(local)
        src = open(local, "rb")
    except OSError as err:
        sys.stderr.write("%s\n" % err)
        return 2
    with src:
        return on_leg(mkleg, put_play, src, st, os.path.basename(local), rpath)

def put_play(cxp, src, st, name, rpath):
    prog = Progress(name, st.st_size)
    cxp.send(OP_PUT, {"path": rpath, "name": name, "size": st.st_size,
                      "mode": st.st_mode & 0o777})
    try:
        send_file(cxp, src, prog)
        cxp.send(OP_END)
    except OSError as err:
        sys.stderr.write("the guest closed the transfer: %s\n" % err)
        return 2
    rc = cxp.pump(lambda b: None, sys.stderr.buffer.write)
    # the guest writes the last of it after our side has finished
    prog.end()
    landed = cxp.exit_info.get("path", "")
    if (rc == 0) and landed:
        sys.stderr.write("%s\n" % clean(landed))
    return rc

def scp_get(mkleg, rpath, local):
    return on_leg(mkleg, get_play, rpath, local)

def get_play(cxp, rpath, local):
    cxp.send(OP_GET, {"path": rpath})
    if os.path.isdir(local):
        local = os.path.join(local, os.path.basename(rpath))
    prog = Progress(os.path.basename(rpath))
    mode = 0o644
    out = None
    try:
        while True:
            got = cxp.recv()
            if got is None:
                sys.stderr.write("the pipe closed during the transfer\n")
                return 2
            op, payload = got
            if op == OP_ERROR:
                guest_error(payload)
                return 1
            if op == OP_META:
                try:
                    meta = json_object(payload.decode())
                    # no setuid bit of a guest here
                    mode = int(meta.get("mode", 0o644)) & 0o777
                    prog.total = int(meta.get("size", 0)) or None
                except ValueError:
                    pass
            if op in (OP_GDATA, OP_GEND) and out is None:
                out = open(local, "wb")
            if op == OP_GDATA:
                out.write(payload)
                prog.add(len(payload))
            if op == OP_GEND:
                break
    finally:
        if out is not None:
            out.close()
    prog.end()
    try:
        os.chmod(local, mode)
    except OSError:
        pass
    return 0

def load_sibling(name):
    """The module of that name beside this file, None when it is not there."""
    if HERE not in sys.path:
        sys.path.insert(0, HERE)
    try:
        return __import__(name)
    except PermissionError:
        raise SystemExit(NOT_READABLE % name)
    except ImportError:
        return None

def needed(name, what):
    """load_sibling for what does nothing without it."""
    got = load_sibling(name)
    if not got:
        raise SystemExit("%s needs %s.py beside this client" % (what, name))
    return got

def do_files(mkleg_for, argv):
    """cloonix cli <net> files <guest> [<guest>]: cloonix_files.py."""
    if len(argv) not in (1, 2):
        sys.stderr.write("files wants a guest name, or two\n"
                         "cloonix cli <net> files <guest> [<guest>]\n")
        return 2
    return needed("cloonix_files", "files").run(sys.modules[__name__],
                                                mkleg_for, argv)

def lab_line(verb, a):
    """True for a line of cloonix_lab.py, several requests in one."""
    if verb == "cnf" and a[1:2] == ["map"]:
        return any(w.lower().startswith("path=") and
                   w.lower().endswith(".gpx") for w in a[2:])
    if verb == "cnf":
        return any(w.startswith(("ip=", "gw=")) for w in a[1:]) and \
            (a[1].startswith(("ip=", "gw=")) or
             a[1].startswith(("eth", "wlan")) and is_iface(a[1]))
    return verb in LAB_VERBS or (verb, a) == ("dump", ["commands", "--ip"]) \
        or verb in ("sniff", "ssh") and a[:1] == ["all"]

def do_reach(ip, port, passwd, net, timeout):
    """dump reach: the ping table of cloonix_reach.py, beside this file."""
    reach = needed("cloonix_reach", "dump reach")
    door = door_of(ip, port, passwd, timeout, net)
    try:
        return reach.run(sys.modules[__name__], door,
                         lambda vm: (lambda: GuestLeg(ip, port, passwd, vm,
                                                      timeout)), net)
    finally:
        door.close()

def safe_rel_path(name):
    """False for a member name that would escape the destination."""
    if (not name) or name.startswith("/"):
        return False
    parts = name.split("/")
    return all(p and p != ".." for p in parts)

def scp_put_dir(mkleg, local, rpath):
    local = local.rstrip("/")
    if not os.path.isdir(local):
        sys.stderr.write("%s is not a directory\n" % local)
        return 2
    return on_leg(mkleg, put_tree_play, local, rpath)

def put_tree_play(cxp, local, rpath):
    base = os.path.basename(local)
    prog = Progress(base)
    missed = []

    def missing(err):
        """What cannot be read does not stop the others, as with cp -r."""
        missed.append(err)
        sys.stderr.write("%s: %s, not copied\n" % (err.filename,
                                                   err.strerror))

    def entry(rel, path):
        try:
            st = os.lstat(path)
            f = open(path, "rb") if st.st_mode & 0o170000 == 0o100000 else None
        except OSError as err:
            return missing(err)
        mode = st.st_mode & 0o777
        if not safe_rel_path(rel):
            raise ValueError("refusing to send %s" % rel)
        if os.path.islink(path):
            cxp.send(OP_ENTRY, {"name": rel, "type": "l",
                                "link": os.readlink(path)})
        elif os.path.isdir(path):
            cxp.send(OP_ENTRY, {"name": rel, "type": "d", "mode": mode})
        elif f:
            with f:
                cxp.send(OP_ENTRY, {"name": rel, "type": "f", "mode": mode,
                                    "size": st.st_size})
                prog.item()
                send_file(cxp, f, prog)
        # anything else (socket, fifo, device) is skipped

    try:
        cxp.send(OP_PUTTREE, {"path": rpath})
        entry(base, local)
        for root, dirs, files in os.walk(local, onerror=missing):
            rel_root = os.path.relpath(root, local)
            prefix = base if rel_root == "." else base + "/" + rel_root
            for one in sorted(dirs) + sorted(files):
                entry(prefix + "/" + one, os.path.join(root, one))
        cxp.send(OP_END)
        rc = cxp.pump(sys.stdout.buffer.write, sys.stderr.buffer.write)
        prog.end()
        return rc or int(bool(missed))
    except (OSError, ValueError) as err:
        if isinstance(err, BrokenPipeError) and stdout_gone():
            raise
        sys.stderr.write("%s\n" % err)
        return 2

def scp_get_dir(mkleg, rpath, local):
    if not os.path.isdir(local):
        sys.stderr.write("%s must be an existing directory\n" % local)
        return 2
    return on_leg(mkleg, get_tree_play, rpath, local)

def get_tree_play(cxp, rpath, local):
    prog = Progress(os.path.basename(rpath.rstrip("/\\")) or rpath)
    # the symlinks the guest gives: nothing is written through one
    links = set()
    # the file being written, and its mode, set once it is whole
    out = mode = None

    def chmod(path, bits):
        try:
            os.chmod(path, bits)
        except OSError:
            pass

    def ended():
        if out is not None:
            out.close()
            chmod(out.name, mode)

    try:
        cxp.send(OP_GETTREE, {"path": rpath})
        while True:
            got = cxp.recv()
            if got is None:
                sys.stderr.write("the pipe closed during the transfer\n")
                return 2
            op, payload = got
            if op == OP_GENTRY:
                ended()
                out = None
                try:
                    e = json_object(payload.decode("utf-8",
                                                   "surrogateescape"))
                except ValueError:
                    sys.stderr.write("bad entry from the guest\n")
                    return 1
                name = e.get("name", "")
                parts = name.split("/")
                if not safe_rel_path(name) or any(
                        "/".join(parts[:i + 1]) in links
                        for i in range(len(parts))):
                    sys.stderr.write("guest sent a refused member name: %r\n"
                                     % name)
                    return 1
                dest = os.path.join(local, *parts)
                kind = e.get("type", "f")
                if kind == "d":
                    os.makedirs(dest, exist_ok=True)
                    chmod(dest, int(e.get("mode", 0o755)) & 0o777)
                    continue
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                if kind == "l":
                    if os.path.lexists(dest):
                        os.unlink(dest)
                    os.symlink(e.get("link", ""), dest)
                    links.add(name)
                else:
                    mode = int(e.get("mode", 0o644)) & 0o777
                    out = open(dest, "wb")
                    prog.item()
            elif op == OP_GDATA:
                if out is not None:
                    out.write(payload)
                prog.add(len(payload))
            elif op == OP_GEND:
                break
            elif op == OP_ERROR:
                guest_error(payload)
                return 1
        prog.end()
        return 0
    except OSError as err:
        sys.stderr.write("%s\n" % err)
        return 2
    finally:
        ended()

CLOONFS_ROOTS = ["/cloonix/cloonfs", "/usr/libexec/cloonix/cloonfs"]

def find_cloonfs():
    """The tree the installation put on this machine, or None when cloonix is
    not installed here."""
    for root in CLOONFS_ROOTS:
        if os.path.isfile(os.path.join(root, "etc", "cloonix.cfg")):
            return root
    return None

LIST_WAIT = 5.0

def probe_net(entry, timeout):
    """(version, seconds, why) of a net: version None when it failed, why says
    how; seconds None when nothing came back in time."""
    t0 = time.monotonic()
    door = None
    try:
        door = Doorways(entry["cloonix_ip"], int(entry["cloonix_port"]),
                        entry["cloonix_passwd"], timeout)
        reply = answer_of(door, DUMP_REQ["config"], EXPECT["config"])
        if reply is None:
            return None, None, ""
        return reply.get("version") or "?", time.monotonic() - t0, ""
    except socket.timeout:
        return None, None, ""
    except (OSError, IOError, ValueError, KeyError) as err:
        why = getattr(err, "strerror", None) or str(err) or type(err).__name__
        return None, time.monotonic() - t0, why
    finally:
        if door:
            door.close()

def do_list(nets, wait, override=None):
    """Every net of the config, asked at once, then this client and the cloonix
    installed here; wait 0 asks nothing."""
    import threading
    cfg_nets = nets
    if override:
        ip, port, passwd = resolve(None, nets, override)
        nets = {"-s": {"cloonix_ip": ip, "cloonix_port": str(port),
                       "cloonix_passwd": passwd}}
    got = {}

    def ask(name):
        got[name] = probe_net(nets[name], wait)

    if wait:
        threads = [threading.Thread(target=ask, args=(n,), daemon=True)
                   for n in nets]
        for t in threads:
            t.start()
        end = time.monotonic() + wait
        for t in threads:
            t.join(max(end - time.monotonic(), 0))

    rows = []
    for name in sorted(nets):
        e = nets[name]
        version, secs, why = got.get(name, (None, None, ""))
        if not wait:
            resp, status = "-", "-"
        elif version:
            resp, status = "%.3fs" % secs, "version %s" % version
        elif secs is None:
            resp, status = "> %gs" % wait, "timeout"
        elif why == os.strerror(errno.ECONNREFUSED) and \
                of_this_machine(e.get("cloonix_ip", "")):
            resp, status = "-", "not started"
        else:
            resp, status = "%.3fs" % secs, "error %s" % why
        rows.append((name, e.get("cloonix_ip", "?"),
                     e.get("cloonix_port", "?"), e.get("cloonix_web", "?"),
                     resp, status))
    head = ("net", "ip", "cli_port", "https", "resp_time", "status")
    pads = [max(len(r[i]) for r in rows + [head]) for i in range(6)]
    line = lambda r: "  ".join("%-*s" % (pads[i], r[i]) for i in range(6))
    width = len(line(head))
    print()
    print("+-" + "-" * width + "-+")
    print("| " + line(head) + " |")
    print("| " + "-" * width + " |")
    for r in rows:
        print("| " + line(r) + " |")
    print("+-" + "-" * width + "-+")
    local_versions(cfg_nets)
    print()
    return 0

def local_versions(nets):
    """This client, and the cloonix installed here, which may differ."""
    print("  client     %s" % CFG_VERSION)
    root = find_cloonfs()
    if root:
        found, other = "?", None
        try:
            with open(os.path.join(root, "etc", "cloonix.cfg"), "r") as f:
                text = f.read()
            found, other = cfg_version(text), parse_cfg(text)
        except OSError:
            pass
        print("  installed  %s   %s" % (found, root))
        if other is not None and CFG_ORIGIN == "cloonix_config.py":
            differ = sorted(n for n in set(other) | set(nets)
                            if other.get(n) != nets.get(n))
            if differ:
                print("  they disagree on %s -- one of the two was edited "
                      "by hand" % ", ".join(differ))
                print("  %s and %s"
                      % (os.path.join(root, "etc", "cloonix.cfg"),
                         os.path.join(HERE, "cloonix_config.py")))

def of_this_machine(ip):
    sock = socket.socket()
    try:
        sock.bind((ip, 0))
    except OSError:
        return False
    finally:
        sock.close()
    return True

def toy_set_up(net, nets):
    """A toy whose ./setup.sh was not typed: done now."""
    top = os.path.dirname(HERE)
    conf = os.path.join(top, "config", "box.cnf")
    if os.path.exists(conf + ".template") and not os.path.exists(conf):
        needed("cloonix_try", "start").set_up(sys.modules[__name__], top, net,
                                              nets)

def in_toy(argv, word):
    """start or stop of the net of a toy, by the client of that toy: the
    command of its directory does it."""
    # cloonix_get.py is slow to load
    toy = os.path.exists(TOY_CNF) and \
        needed("cloonix_get", word).toy()
    if not toy:
        return
    if argv not in ([], [toy[0]]):
        raise SystemExit(fault("this toy is the net %s" % toy[0], "another "
                               "net is another extraction of it, then ./setup"
                               ".sh <net>", ("cloonix %s %s" % (word, toy[0]),)))
    sys.stdout.flush()
    os.execv("/bin/sh", ["sh", toy[1], word])

def says_it_runs(net, nets):
    """True when it answers, said with its canvas."""
    # a server that stops lets no new client in: the start waits its end
    version = probe_net(nets[net], 2)[0]
    if version:
        print("%s runs already, version %s, its canvas: https://127.0.0.1:%s "
              "user %s password %s" % (net, version,
                                       nets[net].get("cloonix_web", "?"), net,
                                       nets[net]["cloonix_passwd"]))
    return bool(version)

def no_net(verb, nets):
    """stop or cli with no net named: those that run, the line of one."""
    up = nets_up(nets)
    sys.stderr.write("%s wants a net name, %s\ncloonix %s %s\n" % (
        verb, "running: " + " ".join(up) if up else "none runs here",
        verb if up else "start", (up or [one_net(nets)])[0]))
    return EXIT_LOCAL

def taken(line):
    """The words of a line that is meant, after a yes, else none."""
    import shlex
    print(line)
    try:
        said = input("this line? [Y/n] ").strip().lower()
    except EOFError:
        said = "n"
    return shlex.split(line)[1:] if said in ("", "y", "yes", "o", "oui") else []

def do_start(argv, nets):
    if len(argv) == 1 and argv[0] in nets and says_it_runs(argv[0], nets):
        return 0
    toy_set_up("".join(argv[:1]), nets)
    in_toy(argv, "start")
    root = find_cloonfs()
    if not root:
        sys.stderr.write(
            "cloonix is not installed on this machine, so no server can be\n"
            "started here. Looked for:\n  %s\n"
            "Every other verb does without it: they reach a cloonix running\n"
            "somewhere else.\n" % "\n  ".join(
                os.path.join(r, "etc", "cloonix.cfg") for r in CLOONFS_ROOTS))
        return 2
    cfg = os.path.join(root, "etc", "cloonix.cfg")
    binary = os.path.join(root, "bin", "cloonix-main-server")
    if not os.access(binary, os.X_OK):
        sys.stderr.write("ERROR: %s not found\n" % binary)
        return 1
    try:
        with open(cfg, "r") as f:
            nets = parse_cfg(f.read())
    except OSError:
        pass
    if not argv:
        sys.stderr.write("start wants a net name: %s\ncloonix start %s\n"
                         % (" ".join(sorted(nets)), one_net(nets)))
        return 1
    if argv[1:]:
        sys.stderr.write("start takes the net and nothing else\n" + "".join(
            "cloonix start %s\n" % n for n in argv if n in nets))
        return 2
    if argv[0] not in nets:
        return fault("'%s' is not a net of %s%s" % (argv[0], cfg,
                                                    near(argv[0], nets)),
                     "the nets are: %s" % ", ".join(sorted(nets)))
    ip = nets[argv[0]].get("cloonix_ip", "")
    if ip and not of_this_machine(ip):
        sys.stderr.write("WARNING: the cloonix_ip of %s is %s, no address of "
                         "this machine: the client will not reach the net, "
                         "correct it in %s\n" % (argv[0], ip, cfg))
    try:
        os.execv(binary, [binary, cfg, argv[0]])
    except OSError as err:
        sys.stderr.write("cannot start %s: %s\n" % (binary, err))
        return 1

VERBS = {
    "try":    "a first network, from nothing: the net started, a lab made and "
              "tested, the canvas opened",
    "learn":  "exercises, a network with a fault each: the same line checks "
              "the repair and gives the next",
    "start":  "start the server of a net on this machine",
    "stop":   "destroy everything of a net and stop its server",
    "cli":    "do something to one net: cloonix cli <net> <verb> ...",
    "list":   "every net of the config: up or not, its version, its time",
    "check":  "what this machine gives a net, and the command that repairs",
    "report": "a text file to join when you tell of a fault: the machine, the "
              "net, its last messages",
    "get":    "fetch the images of the guests: cloonix get trixie, "
              "cloonix get docker:nginx",
}

CLI_VERBS = {
    "demo":     "list the demos, or play one",
    "ssh":      "a shell on a guest, a command in it or in all of them",
    "scp":      "copy files to or from a guest",
    "files":    "two panes: a guest and this machine, or two guests",
    "open":     "a port of a guest on this machine: open cnt1 80",
    "dump":     "read: config, topo, json, drawing, commands, last, pid, "
                "images, map, ip, lans, namespaces, reach, lab",
    "trace":    "debug: watch kvm, json_cli, box, nspace, c2c, snf, lan -- "
                "or probe a guest",
    "why":      "where a ping stops and why: why pc1 10.0.2.10, or why pc1 "
                "web 80; a guest alone: what the server knows of it",
    "add":      "add one object to the net",
    "del":      "delete one object, several, or all of them",
    "plug":     "put an interface on a lan, a wlan on an air, or a cable "
                "between two: plug pc1 eth0 r1 eth0",
    "unplug":   "take an interface off its lan, or a wlan off its air",
    "cnf":      "configure an object: cnf <name> [<interface>] key=value",
    "sniff":    "receive the packets of an interface, of an air, of the "
                "satellite of a sat or of the air of an lte or an nr, or of "
                "all of them",
    "save":     "a machine as an image: save kvm1 /tmp/mine.qcow2, or a "
                "container in bulk: save cnt1 mine",
    "apply":    "the net made to be the file: apply lab.yml, or a lab that "
                "comes with cloonix: apply ospf_ring; --dry says what it "
                "would do, --test plays its tests",
    "wait":     "until the guests answer: wait all",
    "test":     "the tests of a lab.yml, or the checks of a file, a line "
                "each: pc ping -c 1 10.0.0.2 within 30",
    "outage":   "how long a path is down, a cable cut: "
                "outage pc 10.0.4.2 cut r1 eth1",
    "rpc":      "send one json_interface.c message verbatim",
}

# the words of other tools for the same thing
OF_OTHERS = {
    "ls": "dump topo", "ps": "dump topo", "list": "dump topo",
    "show": "dump topo", "inspect": "dump topo", "graph": "dump drawing",
    "images": "dump images", "ping": "why", "traceroute": "why",
    "exec": "ssh", "shell": "ssh", "console": "ssh", "create": "add",
    "rm": "del", "remove": "del", "destroy": "del all", "connect": "plug",
    "link": "plug", "disconnect": "unplug", "cp": "scp", "deploy": "apply",
    "config": "cnf", "set": "cnf", "capture": "sniff", "tcpdump": "sniff",
    "wireshark": "sniff", "delete": "del", "kill": "del", "clear": "del all",
    "clean": "del all", "reset": "del all", "unlink": "unplug",
    "attach": "ssh", "enter": "ssh", "bash": "ssh", "lab": "apply",
    "load": "apply", "labs": "demo", "demos": "demo", "export": "dump lab",
    "status": "dump topo", "topology": "dump topo", "nodes": "dump topo",
    "topo": "dump topo", "json": "dump json", "drawing": "dump drawing",
    "commands": "dump commands", "pid": "dump pid", "map": "dump map",
    "lans": "dump lans", "reach": "dump reach",
}
# outside of cli
OF_OTHERS_TOP = {"ls": "list", "ps": "list", "nets": "list", "status": "list",
                 "up": "start", "run": "start", "down": "stop", "kill": "stop",
                 "pull": "get", "download": "get", "install": "get",
                 "doctor": "check", "bug": "report", "issue": "report"}


def nets_up(nets):
    """The nets of this machine that answer, nemo first."""
    return [n for n in sorted(nets, key=lambda n: (n != "nemo", n))
            if of_this_machine(nets[n].get("cloonix_ip", "")) and
            probe_net(nets[n], 1.0)[0]]


def one_net(nets):
    """The net a line speaks of when it names none."""
    return (nets_up(nets) or [n for n in ("nemo", *nets) if n in nets] +
            ["<net>"])[0]


def near_verb(verb, known, others):
    """The words meant by a verb that is none of known, "" when none is near."""
    import difflib
    return others.get(verb) or (
        [v for v in known if verb and v.startswith(verb)] +
        difflib.get_close_matches(verb, known, 1) + [""])[0]


def right(words, nets):
    """The words, the one that its place does not take changed for the one
    meant, [] when none is near."""
    verb, rest = words[0], words[1:]
    if verb in nets:
        return ["cli", verb] + rest[rest[:1] == ["cli"]:]
    if verb in CLI_VERBS:
        return ["cli", *rest[:1], verb] + rest[1:] if rest[:1] and \
            rest[0] in nets else ["cli", one_net(nets)] + words
    if verb not in VERBS:
        own = near_verb(verb, VERBS, OF_OTHERS_TOP)
        return [own] + rest if own else right(["cli", one_net(nets)] + words,
                                              nets)
    if verb != "cli" or not rest:
        return words
    # an option is before the verb
    at = next((i for i, w in enumerate(rest[:2]) if w in OPTIONS), None)
    if at is not None:
        end = at + 1 + (OPTIONS[rest[at]][1] is not None)
        return rest[at:end] + ["cli"] + rest[:at] + rest[end:]
    net, rest = rest[0], rest[1:]
    if net not in nets:
        if net in VERBS or net in CLI_VERBS:
            return right([net] + rest, nets)
        own = [n for n in nets if one_slip(net, n)][:1]
        return ["cli"] + own + rest if own else []
    if not rest or rest[0] in CLI_VERBS:
        return words
    verb, rest = rest[0], rest[1:]
    if verb in VERBS:
        return [verb] + (rest if verb not in ("start", "stop") else [net])
    # a name before its verb: pc1 ssh, pc1 add cnt
    if rest and rest[0] in CLI_VERBS and verb not in OF_OTHERS:
        at = 1 + (rest[0] == "add")
        return ["cli", net] + rest[:at] + [verb] + rest[at:]
    own = near_verb(verb, [v for v in CLI_VERBS if v != "rpc"], OF_OTHERS)
    return ["cli", net] + own.split() + rest * (" " not in own) if own else []


def meant(words, nets):
    """The line to type in the place of a wrong one, "" when none is near."""
    line = right(words, nets)
    if not line or line == words:
        return ""
    import shlex
    return "cloonix " + shlex.join(line)

LAB_PACKS = (".tar", ".tar.gz", ".tgz")

def a_lab(path):
    """A lab by its file, its directory or its name, not a file of checks."""
    return path.endswith((".yml", ".yaml") + LAB_PACKS) or \
        os.path.isdir(path) or path != "-" and not os.path.exists(path)

# where a line may have an interface: 0 is eth0
ITF_AT = {"plug": (1, 3), "unplug": (1,), "cnf": (1,), "sniff": (1,)}
# the keys that may come as a word before their value; others for the same
LOOSE = {"cnf": ("ip", "gw", "link", "sniff", "note", "cpu", "ram", "delay",
                 "loss", "rate", "publish"),
         "add": ("eth", "wlan", "cpu", "ram")}
SAME_KEY = {"addr": "ip", "address": "ip", "gateway": "gw"}

def tidy(verb, words):
    """The words after a verb, the slips that mean one thing only put right:
    0 or pc1:eth0, ip 10.0.0.1/24, IP=, image=, --tests, root@pc1."""
    # no re here: its import is a third of a command
    def eth(word):
        return word.lower().rstrip("0123456789") in ("eth", "wlan") and \
            word[-1].isdigit()

    out, todo = [], []
    for word in words:
        name, _, itf = word.replace(":", ".").rpartition(".")
        split = verb in ITF_AT and name and eth(itf) and "=" not in name
        todo += [name, itf.lower()] if split else [
            word.lower() if verb in ITF_AT and todo and eth(word) else word]
    while todo:
        word = todo.pop(0)
        key, eq, value = word.partition("=")
        key = SAME_KEY.get(key.lower(), key.lower())
        if key in LOOSE.get(verb, ()) and len(out) > (verb == "add"):
            if todo and todo[0] == "=" and not eq:
                eq = todo.pop(0)
            if todo and not value and "=" not in todo[0]:
                value = todo.pop(0)
            word = key + "=" + value if eq or value else word
        elif verb == "cnf" and out and (word == "dhcp" or not eq and
                                        word.partition("/")[2].isdigit() and
                                        (word[0].isdigit() or ":" in word)):
            word = "ip=" + word
        elif verb == "cnf" and len(out) == 2 and word in ("up", "down"):
            word = "link=" + word
        elif verb == "cnf" and out and todo and word[:1].isdigit() and \
                todo[0].startswith("255."):
            word = "ip=%s/%s" % (word, todo.pop(0))
        elif verb == "ssh" and len(out) == 1 and word in ("-c", "-it", "-t",
                                                          "--"):
            continue
        elif verb == "add" and key == "image" and value:
            word = value
        elif verb == "apply":
            flag = {"tests": "test", "dryrun": "dry", "dry-run": "dry"}.get(
                word.strip("-"), word.strip("-"))
            if flag in ("test", "dry", "only") and (
                    word[0] == "-" or out and not os.path.exists(word)):
                word = "--" + flag
        elif verb == "ssh" and not out:
            word = word.removeprefix("root@")
        elif verb == "why" and out and word in ("to", "and", "icmp", "ping"):
            continue
        out.append(word)
    if verb == "scp":
        out = [w.removeprefix("root@") for w in out]
    if out != list(words):
        import shlex
        sys.stderr.write("cloonix: %s %s\n" % (verb, shlex.join(out)))
    for i in ITF_AT.get(verb, ()):
        if len(out) > i and out[i].isdigit() and (
                i > 1 or len(out) > 2 or verb == "sniff"):
            out[i] = "eth" + out[i]
    return out

# those of cloonix_lab.py
LAB_VERBS = ("open", "wait", "test", "outage")

ADD_KINDS = {
    "kvm": "add kvm (virtualized machine)",
    "cnt": "add container box",
    "tap": "add tap (host network interface)",
    "nat": "add nat (access host ip, publish= for a way back in)",
    "a2b": "add a2b (traffic delay shaping)",
    "sat": "add sat (satellite: gateways, terminals, DVB-S2/RCS2)",
    "lte": "add lte (cellular: cells, pdns, ues, LTE radio and core)",
    "nr": "add nr (5G: cells, dns, ues, NR radio and 5G core)",
    "bt": "add bt (Bluetooth: an air of BLE for the controllers of kvm)",
    "c2c": "add c2c (cloonix 2 cloonix cable)",
    "phy": "add phy (real host network interface)",
}

DEL_KINDS = {
    "all": "every object of the net, the server stays",
}


# The kinds of "dump" that are not one of DUMP_REQ: one message for them, with
# the tool in it.
LINE_TOOLS = ("lans", "namespaces", "last")

ABBREV_MIN = 3

def unabbrev(word, menu):
    """The whole word of a short one that begins one word of the menu only."""
    if not menu or not word or word in menu or len(word) < ABBREV_MIN:
        return word
    fit = [w for w in menu if w.startswith(word)]
    return fit[0] if len(fit) == 1 else word

def menu_at(fixed):
    """The words this client owns at the place after the ones given."""
    if not fixed:
        return VERBS
    if fixed[0] != "cli" or len(fixed) not in (2, 3):
        return ()
    return CLI_VERBS if len(fixed) == 2 else {
        "dump": [*DUMP_REQ, *LINE_TOOLS, "ip", "reach", "lab"],
        "trace": TRACE_WORDS.split("|"), "add": ADD_KINDS,
        "del": DEL_KINDS}.get(fixed[2], ())

def expand(words, net=True):
    """The line with every short verb written out in full; net is false for -s
    and --via-unix, which name the server themselves."""
    words = list(words)
    hole = not net and words[:1] == ["cli"]
    if hole:
        words.insert(1, "")
    out = []
    for word in words:
        out.append(unabbrev(word, menu_at(out)))
    if hole:
        del out[1]
    return out

USAGE_HEAD = """usage: cloonix <verb> ...
       cloonix -             the lines of stdin, those of dump commands

Verb can be:
"""

CLI_USAGE_HEAD = """usage: cloonix cli <net> <verb> ...

Verb can be:
"""

def two_columns(table):
    """A word and its one line, one pair a line; words with nothing to say
    together on one."""
    if not table:
        return ""
    if not any(table.values()):
        return "  " + "  ".join(table) + "\n"
    pad = max(len(w) for w in table) + 2
    return "".join("  %-*s%s\n" % (pad, w, d or "") for w, d in table.items())

def usage():
    return USAGE_HEAD + two_columns(VERBS)

def cli_usage():
    return CLI_USAGE_HEAD + two_columns(CLI_VERBS)

def help_asked(words, net=True):
    """The verb whose usage is asked, "" for the list: help at its place or
    right after it, --help or -h at the end of its line; None when it is not.
    What follows ssh <guest> and demo is for them."""
    cli = words[:1] == ["cli"]
    at = 1 + net if cli else 0
    if cli and words[1:2] in (["help"], ["--help"], ["-h"]):
        at = 1
    rest = words[at:]
    if rest[:1] == ["help"]:
        return "".join(rest[1:2])
    if rest[-1:] in (["--help"], ["-h"]) and (
            len(rest) < 3 or rest[0] not in ("ssh", "demo")) or \
       rest[1:] == ["help"]:
        return rest[0] if len(rest) > 1 else ""
    return None

def help_text(word, cli):
    """The usage of a verb, a line for each of its forms, or the list."""
    comp = load_sibling("cloonix_completion")
    word = unabbrev(word, list(VERBS) + list(CLI_VERBS))
    cli = word in CLI_VERBS or cli and not word
    about = CLI_VERBS.get(word) or VERBS.get(word)
    if not about or not comp:
        return ("no verb is called %s\n" % word if word else "") + (
            cli_usage() if cli or word else usage())
    out = [about, ""]
    for place, syntax, example in comp.COMPLETE_USAGE:
        if place[2 * cli:][:1] == [word]:
            head = "cloonix " + spoken(place).replace("*", "<net>")
            out.append(("%s %s" % (head, syntax.replace(
                "is the whole command", ""))).rstrip())
            out += ["    " + head + " " + spoken(example)] * any(example)
    if word == "cnf":
        out += ["cloonix cli <net> " + l for l in CNF_SYNTAX.split("\n")]
    return "\n".join(out) + "\n"

def seconds(text):
    """A wait: a number of seconds, a ValueError on what a socket refuses."""
    n = float(text)
    if not 0 < n < 1e6:
        raise ValueError(text)
    return n

# The options before the verb: what each fills, and what makes its value of a
# word, none for a flag. No default for --wait: the verb picks its own.
OPTIONS = {"--cfg": ("cfg", str), "-s": ("server", str),
           "--server": ("server", str), "--wait": ("wait", seconds),
           "--via-unix": ("via_unix", str), "--raw": ("raw", None),
           "--completion": ("completion", None),
           "--complete": ("complete", None),
           "--complete-usage": ("complete_usage", None)}

class Options:
    cfg = server = wait = via_unix = verb = None
    raw = completion = complete = complete_usage = False
    args = ()

def options(argv):
    """The options, then the verb and all that follows, taken as it is."""
    opt, words = Options(), list(argv)
    while words and words[0].startswith("-") and len(words[0]) > 1:
        word, eq, value = words.pop(0).partition("=")
        if word == "--":
            break
        if word not in OPTIONS:
            raise SystemExit("unknown option %s, its place is before the verb, "
                             "one of %s" % (word, " ".join(sorted(OPTIONS))))
        name, make = OPTIONS[word]
        if make is None:
            setattr(opt, name, True)
            continue
        if not eq:
            if not words:
                raise SystemExit("%s wants a value" % word)
            value = words.pop(0)
        try:
            setattr(opt, name, make(value))
        except ValueError:
            raise SystemExit("%s wants a number of seconds, got '%s'"
                             % (word, value))
    if words:
        opt.verb, opt.args = words[0], words[1:]
    return opt

def main():
    argv = sys.argv[1:]
    if argv and argv[0] in ("help", "-h", "--help"):
        sys.stdout.write(help_text("".join(argv[1:][-1:]), False))
        return 0
    # not an option and not listed: list gives every version
    if argv and argv[0] in ("--version", "version", "-v", "-V"):
        load_config()
        print("cloonix %s" % CFG_VERSION)
        return 0

    opt = options(argv)
    timeout = opt.wait if opt.wait is not None else WAIT_DEFAULT

    global CFG_ORIGIN
    nets, CFG_ORIGIN = load_config(opt.cfg)

    words = [opt.verb, *opt.args] if opt.verb else []
    if opt.completion or opt.complete or opt.complete_usage:
        return do_complete(nets, words, "hook" if opt.completion else
                           "usage" if opt.complete_usage else "words")

    direct = opt.server or opt.via_unix
    if words:
        words = expand(words, net=not direct)
        if words[2:] in (["apply"], ["test"]) and os.path.exists("lab.yml"):
            words.append("lab.yml")
        verb = help_asked(words, not direct)
        if verb is not None:
            sys.stdout.write(help_text(verb, words[0] == "cli"))
            return 0
    else:
        sys.stdout.write(usage())
    at = 1 if direct else 2
    if words[:1] == ["cli"] and words[at + 1:]:
        words[at + 1:] = tidy(words[at], words[at + 1:])
    line = meant(words, nets) if words and not direct else ""
    if sys.stdin.isatty() and sys.stdout.isatty() and not direct:
        if line:
            words, line = taken(line), ""
            if not words:
                return 2
            if words[0] in OPTIONS:
                sys.argv[1:] = words
                return main()
        comp = load_sibling("cloonix_completion")
        if comp and not comp.line_is_command(sys.modules[__name__], words):
            words = comp.guide(sys.modules[__name__], nets, words,
                               hinted=not words)
    if not words:
        return 2
    opt.verb, opt.args = words[0], words[1:]

    if opt.verb not in VERBS:
        sys.stderr.write("unknown verb '%s'%s\n" % (
            opt.verb, ", this one meant:\n" + line if line else
            "\n" + usage()))
        return 2

    if opt.verb == "list":
        try:
            wait = LIST_WAIT if not opt.args else \
                0 if opt.args[0] == "0" else seconds(opt.args[0])
        except ValueError:
            sys.stderr.write("list takes a number of seconds, got '%s'\n"
                             % opt.args[0])
            return 2
        return do_list(nets, wait, opt.server)

    if opt.verb == "check":
        if opt.args:
            sys.stderr.write("check takes nothing\n")
            return 2
        return needed("cloonix_check", "check").run(
            find_cloonfs(), nets, lambda n: probe_net(nets[n], 1.0)[0])

    if opt.verb == "report":
        return needed("cloonix_report", "report").run(sys.modules[__name__],
                                                      nets, opt.args)

    if opt.verb == "get":
        return needed("cloonix_get", "get").run(opt.args)

    if opt.verb == "try":
        return needed("cloonix_try", "try").run(sys.modules[__name__], nets,
                                                opt.args)

    if opt.verb == "learn":
        return needed("cloonix_learn", "learn").run(sys.modules[__name__],
                                                    nets, opt.args)

    if opt.verb == "start":
        return do_start(opt.args, nets)

    if opt.verb == "stop":
        if opt.server:
            net, rest = None, opt.args
        elif not opt.args:
            in_toy([], "stop")
            return no_net("stop", nets)
        else:
            net, rest = opt.args[0], opt.args[1:]
        if rest:
            sys.stderr.write("stop takes the net and nothing else\n" + "".join(
                "cloonix stop %s\n" % n for n in opt.args if n in nets))
            return 2
        if net is not None and nets and net not in nets:
            return fault("'%s' is not a net of the config%s"
                         % (net, near(net, nets)),
                         "the nets are: %s" % ", ".join(sorted(nets)))
        ctx_set(net=net, argv=["stop"])
        # the command of a toy asks its server so, then clears the rest
        if net and not os.environ.get("CLOONIX_TOY_STOP"):
            in_toy([net], "stop")
        ip, port, passwd = resolve(net, nets, opt.server)
        ctx_set(ip=ip, port=port)
        return do_msg(ip, port, passwd, ["stop"], timeout, opt.raw,
                      opt.wait, nets, net)

    rest = opt.args
    if not (opt.server or opt.via_unix):
        if not rest:
            return no_net("cli", nets)
        net, rest = rest[0], rest[1:]
    else:
        net = None
    if net is not None and nets and net not in nets:
        code = fault("'%s' is not a net of the config%s"
                     % (net, near(net, nets)),
                     "the nets are: %s" % ", ".join(sorted(nets)),
                     (line,) if line else ())
        if not rest:
            sys.stderr.write(cli_usage())
        return code
    ctx_set(net=net, nets=nets)
    if not rest:
        sys.stderr.write(cli_usage())
        return EXIT_LOCAL
    verb, rest = rest[0], rest[1:]
    ctx_set(argv=[verb] + list(rest))
    if verb not in CLI_VERBS:
        fit = [v for v in CLI_VERBS if verb and v.startswith(verb)]
        code = fault("no verb called '%s'" % verb,
                     ("a verb may be written short, three letters at least, "
                      "where they fit one verb only: '%s' fits %s"
                      % (verb, ", ".join(fit))) if fit else "",
                     (line,) if line else ())
        sys.stderr.write("  verbs : %s\n  each  : cloonix cli %s\n" % (
            " ".join(CLI_VERBS), net or "<net>"))
        return code

    if opt.via_unix:
        if verb not in ("ssh", "scp", "files"):
            sys.stderr.write("--via-unix is for ssh, scp and files\n")
            return 2
        mkleg_for = lambda _vm: (lambda: UnixLeg(opt.via_unix, timeout))
        if verb == "scp":
            return do_scp(mkleg_for, rest)
        if verb == "files":
            if len(rest) > 1:
                sys.stderr.write("--via-unix reaches one guest: files "
                                 "takes one name with it\n")
                return 2
            return do_files(mkleg_for, rest or ["unix"])
        return do_ssh(mkleg_for(None), rest)

    if verb == "demo":
        if not net:
            return fault("a demo names its net: cloonix cli <net> demo")
        return needed("cloonix_demo", "demo").run(net, rest)

    ip, port, passwd = resolve(net, nets, opt.server)
    ctx_set(ip=ip, port=port)

    if verb in ("ssh", "scp", "files") and not lab_line(verb, rest):
        mkleg_for = (lambda vm:
                     lambda: GuestLeg(ip, port, passwd, vm, timeout))
        if verb == "scp":
            return do_scp(mkleg_for, rest)
        if not rest:
            sys.stderr.write("%s wants a guest name\n%s" % (verb,
                                                            takes([verb])))
            return 2
        if verb == "files":
            return do_files(mkleg_for, rest)
        code = do_ssh(mkleg_for(rest[0]), rest[1:])
        asked = " ".join(rest[1:]).split()
        if code and len(asked) > 1 and asked[0] in BY_NAME and \
           asked[-1] in the_net()[0]:
            sys.stderr.write("cloonix: the machines do not know the names of "
                             "each other, their addresses only:\n%s\n"
                             % to_paste("why", rest[0], asked[-1]))
        return code

    # a lab as a file
    if verb == "apply" or (verb, rest[:1]) == ("dump", ["lab"]) or \
       verb == "test" and len(rest) == 1 and a_lab(rest[0]):
        return needed("cloonix_apply", verb).run(
            sys.modules[__name__], (ip, port, passwd, net), nets, opt.wait,
            verb, rest)

    # a container, in bulk; a kvm by the server
    if lab_line(verb, rest) or verb == "save" and len(rest) == 2 and \
       is_kind(ip, port, passwd, timeout, rest[0], "cnt"):
        return needed("cloonix_lab", "this line").run(
            sys.modules[__name__], (ip, port, passwd, net), opt.wait, verb,
            rest)

    # a machine alone is for the server
    if verb == "why" and len(rest) > 1:
        return needed("cloonix_why", "why").run(
            sys.modules[__name__], (ip, port, passwd, net), rest)

    if verb == "sniff":
        return do_sniff(ip, port, passwd, rest, nets, net)

    if verb == "dump" and rest == ["reach"]:
        return do_reach(ip, port, passwd, net, timeout)

    if verb == "trace":
        if rest[:1] == ["probe"]:
            if len(rest) < 2:
                sys.stderr.write("trace probe wants a guest name\n")
                return 2
            return do_probe(ip, port, passwd, rest[1], timeout)
        return do_trace(ip, port, passwd, rest, nets, net)

    if verb == "add" and rest[:1] == ["cnt"]:
        for i, word in enumerate(rest):
            if not word.startswith("docker:"):
                continue
            if not of_this_machine(ip):
                return fault("%s goes in the bulk of the machine of this net"
                             % word, "", ("cloonix get %s" % word,))
            name = needed("cloonix_get", word).ready(word)
            if not name:
                return EXIT_LOCAL
            rest = rest[:i] + [name] + rest[i+1:]

    if verb == "del" and any(c in w for w in rest for c in "*?"):
        import fnmatch
        there = [n for n, k in the_net()[0].items() if k not in ("lan", "air")]
        rest = list(dict.fromkeys(n for w in rest for n in
                                  fnmatch.filter(there, w) or [w]))
        sys.stderr.write("cloonix: del %s\n" % spoken(rest))

    if verb == "del" and len(rest) > 1:
        return max([do_msg(ip, port, passwd, [verb, one], timeout, opt.raw,
                           opt.wait, nets, net) for one in rest])

    # delay= is a key of a sat too
    lines = a2b_ways(rest[0], rest[1:]) if verb == "cnf" and rest else []
    if len(lines) > 1 and (rest[1] in A2B_DIR or
                           is_kind(ip, port, passwd, timeout, rest[0], "a2b")):
        for one in lines:
            a2b_cmd(one[1:])  # a wrong word stops here, nothing set
        for k, one in enumerate(lines):
            code = do_msg(ip, port, passwd, [verb] + one, timeout, opt.raw,
                          opt.wait, nets, net)
            if code:
                if k:
                    print("  set before it: %s" % ", ".join(
                        " ".join(x[1:]) for x in lines[:k]), file=sys.stderr)
                return code
        return 0

    return do_msg(ip, port, passwd, [verb] + rest, timeout, opt.raw,
                  opt.wait, nets, net)

def stdout_gone():
    """True when stdout is a pipe whose reader has closed: a broken pipe on
    it is the reader's choice, one on a socket is a failure to report."""
    import select
    try:
        poll = select.poll()
        poll.register(sys.stdout.fileno(), select.POLLOUT)
        return any(ev & select.POLLERR for _, ev in poll.poll(0))
    except (OSError, ValueError):
        return False


def reader_gone():
    """The reader of stdout has gone (head, less): what is left goes to
    /dev/null, so the flush at exit has nowhere to fail."""
    try:
        devnull = os.open(os.devnull, os.O_WRONLY)
        os.dup2(devnull, sys.stdout.fileno())
    except OSError:
        pass


def flush_out():
    """stdout flushed now, where a closed pipe is caught, not at exit."""
    try:
        sys.stdout.flush()
    except BrokenPipeError:
        reader_gone()
        sys.exit(0)
    except OSError as err:
        reader_gone()
        sys.exit(fault("the answer cannot be written", err))


def do_lines():
    """The lines of stdin one after the other in this client, as sh would do
    them each in its own: a wrong one does not stop the others, it gives the
    exit. What only a shell does is refused before any is done."""
    import re
    import shlex
    lines = []
    for nb, raw in enumerate(sys.stdin.read().split("\n"), 1):
        lex = shlex.shlex(raw, posix=True, punctuation_chars=True)
        lex.whitespace_split = True
        try:
            words = list(lex)
        except ValueError as err:
            return fault("line %d: %s" % (nb, err), raw)
        if not words:
            continue
        if words[0] != "cloonix" or words[1:] == ["-"] or \
           any(not w.strip("();<>|&") for w in words if w) or \
           re.search(r"[$`]|\s~", re.sub("'[^']*'", "", raw)):
            return fault("line %d is for a shell, nothing is done" % nb, raw,
                         ("cloonix cli <net> dump commands | cloonix -",))
        lines.append(words)
    asked, last = dict(CTX), 0
    for words in lines:
        CTX.update(asked)
        sys.argv = words
        try:
            run()
        except SystemExit as stop:
            last = stop.code or last
    return last


def run():
    """What the program cloonix does: main, and the end of every error."""
    # a stream the caller closed, 2>&-, is /dev/null
    for name, mode in (("stdin", "r"), ("stdout", "w"), ("stderr", "w")):
        if getattr(sys, name) is None:
            setattr(sys, name, open(os.devnull, mode))
    try:
        code = do_lines() if sys.argv[1:] == ["-"] else main()
        flush_out()
        sys.exit(code)
    except SystemExit as stop:
        if isinstance(stop.code, str):
            sys.exit(fault(stop.code))
        flush_out()
        raise
    except KeyboardInterrupt:
        sys.stderr.write("\ninterrupted\n")
        sys.exit(130)
    except OSError as err:
        # that of a socket is a failure
        if isinstance(err, BrokenPipeError) and stdout_gone():
            reader_gone()
            sys.exit(0)
        sys.exit(fault("the connection or a file failed", err,
                       () if err.errno == errno.ENOSPC else
                       (to_paste("dump commands"),)))
    except UnicodeEncodeError as err:
        sys.exit(fault("a character that %s has not" % err.encoding, ascii(
            err.object[err.start:err.end]), () if err.encoding == "utf-8" else
                       ("LC_ALL=C.UTF-8 cloonix ...",)))
    except Exception as err:
        code = fault("the client itself broke, which is a bug",
                     "%s: %s" % (type(err).__name__, err),
                     ("cloonix --raw ... to see the whole traceback",),
                     EXIT_BUG)
        if "--raw" in sys.argv:
            import traceback
            traceback.print_exc()
        sys.exit(code)


if __name__ == "__main__":
    run()
