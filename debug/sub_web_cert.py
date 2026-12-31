#!/usr/bin/env python3
"""sub_web_cert - the certificate of the web port as browsers meet it, and
how fast a page connects:

  served     the certificate served, trusted as a browser trusts it once
             accepted: it verifies for 127.0.0.1, in its dates, more than
             30 days left; the one of /usr/share/cloonix/cert when that is
             readable, so the bundle and the toys of a machine serve one
  refused    5 clients refusing it with the alert of firefox (bad
             certificate) and 5 with that of curl (unknown ca): no ERROR,
             one WARNING at most, naming its alert; proxymous and the gui
             server back to their descriptors
  http       http:// on the port: a 302 to https:// at the same host, and
             to the address it came to when it names none
  probe      /favicon.ico, what the page asks before it opens its
             websockets again: a 204, no KERR
  ahead      20 connections that send nothing, as a browser opens ahead: a
             page served beside them in under a second
  timing     the tls handshake, the page and the first frame of /topo, the
             median of 10 each: under 0.5 s, 1 s and 1 s
"""
import os
import re
import socket
import ssl
import statistics
import time
from sublib import *

INSTALLED = "/usr/share/cloonix/cert/cloonix_cert.pem"
DAYS_MIN = 30
RENEW = """sudo rm -f /usr/share/cloonix/cert/cloonix_*.pem
sudo /usr/libexec/cloonix/cloonfs/bin/make_cloonix_cert /usr/share/cloonix/cert
sudo chmod 644 /usr/share/cloonix/cert/cloonix_key.pem
cloonix stop %s
cloonix start %s""" % (NET, NET)


def tcp(w, timeout=15):
    return socket.create_connection(("127.0.0.1", int(w.port)), timeout=timeout)


def kerr_lines(mark, where):
    stamp = ("KERR: %s " % NET).encode()
    return not_the_host(l for l in ti.syslog_after(mark).splitlines()
                        if stamp in l and where.encode() in l)


def counts():
    return {"cloonix-proxymous": ti.fds_of("cloonix-proxymous"),
            "cloonix-gui-server": ti.fds_of("cloonix-gui-server",
                                            "/%s/" % NET)}


def descriptors():
    """the descriptors of the binaries of the web, the connections to the
    web port and what proxymous holds, then"""
    return counts(), ti.web_conns(), ti.fds_kinds("cloonix-proxymous")


def back(before, what, slack=2, timeout=10):
    fds, seen, kinds = before
    end = time.time() + timeout
    while True:
        now = counts()
        aside = ti.web_aside(seen)
        over = ["%s %d -> %d" % (b, fds[b], now[b]) for b in fds
                if now[b] > fds[b] + slack + aside]
        kept = len(ti.web_conns("08"))
        if kept:
            over.append("%d connection(s) of the web port closed by their "
                        "client, kept by proxymous" % kept)
        if not over:
            if aside:
                print("      %d descriptors set aside for another client "
                      "of the web port, a browser tab" % aside)
            return
        if time.time() > end:
            raise Fail("%s: descriptors not back: %s\n  proxymous held: "
                       "%s\n  proxymous holds: %s"
                       % (what, ", ".join(over), kinds,
                          ti.fds_kinds("cloonix-proxymous")))
        time.sleep(0.2)


def trusting(pem):
    """A client that trusts pem as a browser does once it is accepted: not
    the stricter checks python adds since 3.13."""
    ctx = ssl.create_default_context(cadata=pem)
    ctx.verify_flags &= ~ssl.VERIFY_X509_STRICT
    return ctx


def served(w):
    show("openssl s_client -connect %s -verify_ip 127.0.0.1 -CAfile <the "
         "certificate it serves>" % w.host)
    s = w._sock()
    try:
        der = s.getpeercert(binary_form=True)
    finally:
        s.close()
    pem = ssl.DER_cert_to_PEM_cert(der)
    ctx = trusting(pem)
    s = tcp(w)
    try:
        t = ctx.wrap_socket(s, server_hostname="127.0.0.1")
    except ssl.SSLCertVerificationError as err:
        s.close()
        raise Fail("the certificate served, trusted, does not verify for "
                   "127.0.0.1: %s; a new one:\n%s" % (err.verify_message,
                                                      RENEW))
    cert = t.getpeercert()
    t.close()
    left = (ssl.cert_time_to_seconds(cert["notAfter"]) - time.time()) / 86400
    if left < DAYS_MIN:
        raise Fail("the certificate served expires in %.0f day(s), %s: "
                   "browsers refuse it then; a new one:\n%s"
                   % (left, cert["notAfter"], RENEW))
    print("      served: %.0f days left (until %s), names %s"
          % (left, cert["notAfter"], ", ".join(
              "%s %s" % kv for kv in cert.get("subjectAltName", ()))))
    if not os.access(INSTALLED, os.R_OK):
        print("      (no %s readable here)" % INSTALLED)
    elif ssl.PEM_cert_to_DER_cert(open(INSTALLED).read()) != der:
        raise Fail("the web port serves another certificate than %s: a "
                   "browser that took one refuses the other on this port"
                   % INSTALLED)
    else:
        print("      the one of %s" % INSTALLED)
    return pem


def refused(w, pem):
    before = descriptors()
    mark = ti.syslog_mark()
    for who, ctx, host in (
            ("firefox, alert bad certificate",
             trusting(pem), "cloonix-refused.invalid"),
            ("curl, alert unknown ca", ssl.create_default_context(),
             "127.0.0.1")):
        show("5 clients refusing the certificate as %s" % who)
        for _ in range(5):
            s = tcp(w)
            try:
                ctx.wrap_socket(s, server_hostname=host).close()
                raise Fail("%s: the handshake went through" % who)
            except ssl.SSLCertVerificationError:
                pass
            finally:
                s.close()
    time.sleep(1)
    lines = kerr_lines(mark, "proxy_tls.c:")
    errors = [l for l in lines if " ERROR " in l]
    if errors:
        raise Fail("10 refusals of the certificate: %d ERROR line(s):\n  %s"
                   % (len(errors), "\n  ".join(errors[:3])))
    said = [l for l in lines if "refused the certificate" in l]
    if len(said) > 1:
        raise Fail("10 refusals of the certificate: %d WARNING lines, one "
                   "in ten minutes at most" % len(said))
    if said and not re.search(r"alert (bad certificate|unknown ca)", said[0]):
        raise Fail("the WARNING of a refusal names no alert: %s" % said[0])
    back(before, "after 10 refusals of the certificate")
    print("      10 refusals: %s, descriptors back"
          % ("one WARNING, %s" % re.search(r"alert [a-z ]+", said[0]).group(0)
             if said else "no line, one said in the last ten minutes"))


def plain_http(w):
    mark = ti.syslog_mark()
    want = "https://127.0.0.1:%s/" % w.port
    for host in ("127.0.0.1:%s" % w.port, None):
        show("printf 'GET / HTTP/1.1\\r\\n%s\\r\\n' | nc 127.0.0.1 %s"
             % ("Host: %s\\r\\n" % host if host else "", w.port))
        s = tcp(w, timeout=5)
        got = b""
        try:
            s.sendall(("GET / HTTP/1.1\r\n%s\r\n" % ("Host: %s\r\n" % host
                                                      if host else "")).encode())
            while True:
                chunk = s.recv(4096)
                if not chunk:
                    break
                got += chunk
        except socket.timeout:
            pass
        finally:
            s.close()
        head = got.decode(errors="replace").split("\r\n")
        loc = [h[10:] for h in head if h.lower().startswith("location: ")]
        if not head[0].startswith("HTTP/1.1 302") or loc != [want]:
            raise Fail("http:// %s on the web port: %r, a 302 to %s wanted"
                       % ("with Host" if host else "with no Host", got[:160],
                          want))
    if len(kerr_lines(mark, "plain http from")) > 1:
        raise Fail("two plain http requests: more than one WARNING")
    print("      http:// sent to %s, with a Host and with none" % want)


def probe(w):
    mark = ti.syslog_mark()
    st, _ = w.request("GET", "/favicon.ico")
    st_no, _ = w.request("GET", "/favicon.ico", auth=False)
    if st != 204 or st_no != 401:
        raise Fail("/favicon.ico: %d and %d with no credentials, 204 and "
                   "401 wanted" % (st, st_no))
    time.sleep(0.5)
    said = kerr_lines(mark, "cloonix-gui-server")
    if said:
        raise Fail("/favicon.ico, the probe of the page, left a KERR: %s"
                   % said[0])
    print("      /favicon.ico 204, 401 with no credentials, no KERR")


def ahead(w):
    before = descriptors()
    show("20 connections to %s that send nothing, a page beside them"
         % w.host)
    socks = [tcp(w) for _ in range(20)]
    try:
        t = time.time()
        st, _ = w.request("GET", "/", quiet=True)
        dt = time.time() - t
    finally:
        for s in socks:
            s.close()
    if st != 200 or dt > 1:
        raise Fail("beside 20 silent connections the page: %d in %.2f s, "
                   "200 under 1 s wanted" % (st, dt))
    back(before, "after 20 silent connections")
    print("      the page beside 20 silent connections: %.0f ms" % (dt * 1000))


def timing(w):
    show("10 times: a tls handshake, the page, the first frame of /topo")
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    hs, page, topo = [], [], []
    for _ in range(10):
        t = time.time()
        s = ctx.wrap_socket(tcp(w))
        hs.append(time.time() - t)
        s.close()
        t = time.time()
        st, _ = w.request("GET", "/", quiet=True)
        if st != 200:
            raise Fail("the page: %d" % st)
        page.append(time.time() - t)
        t = time.time()
        ws = w.ws("/topo", quiet=True)
        try:
            if not ws.frames(5, first=True):
                raise Fail("/topo: no frame in 5 s")
        finally:
            ws.close()
        topo.append(time.time() - t)
    med = [statistics.median(x) for x in (hs, page, topo)]
    print("      medians of 10: handshake %.0f ms, page %.0f ms, first frame "
          "of /topo %.0f ms" % tuple(1000 * m for m in med))
    for what, m, most in zip(("handshake", "page", "first frame of /topo"),
                             med, (0.5, 1, 1)):
        if m > most:
            raise Fail("the %s takes %.2f s, under %.1f s wanted"
                       % (what, m, most))


def sub_web_cert():
    w = Web()
    pem = served(w)
    refused(w, pem)
    plain_http(w)
    probe(w)
    ahead(w)
    timing(w)


if __name__ == "__main__":
    run("the certificate of the web port", sub_web_cert)
