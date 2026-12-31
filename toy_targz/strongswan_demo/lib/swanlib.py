"""swanlib - the talk to strongSwan of the strongswan_demo demos: the network
of the strongSwan test environment, its CA on winnetou, strongswan.conf with
its plugins named, charon-systemd started and waited for, swanctl. The rest
is toylib.py.

Every demo plays one page of the strongSwan documentation on the hosts and
addresses of testing/testing.conf of strongSwan: moon and sun, the gateways,
on 192.168.0.0/24; alice and venus behind moon on 10.1.0.0/16; bob behind
sun on 10.2.0.0/16; carol and dave, the roadwarriors; winnetou, the CA. The
certificates are made at the start of each demo on winnetou, with the
commands of the Certificates Quickstart, and travel to the hosts through the
demo, as files must travel outside the VPN. Standard library only.
"""
import re
import time
import __main__ as DEMO
from demolib import Tap, count_on, in_parallel, parse_bytes_line, ssh
from toylib import forwarding, opening, ping, proof, put_any, until, verdict

# What the demos import from here, toylib re-exported with it.
__all__ = ["forwarding", "opening", "ping", "proof", "put_any", "until",
           "verdict", "ADDR", "CA", "CA_DIR", "hosts", "ca_make", "cert_make",
           "cert_give", "pki_print", "charon_start", "swanctl", "sas",
           "ike_count", "child_up", "wait_child", "vip_of", "child_spis",
           "ike_spis", "log_of", "reached", "masquerade", "neigh_fix", "counts", "times_on"]

# testing.conf of strongSwan: each host, its address on its first network.
ADDR = {"moon": "192.168.0.1", "sun": "192.168.0.2", "carol": "192.168.0.100",
        "dave": "192.168.0.200", "winnetou": "192.168.0.150",
        "alice": "10.1.0.10", "venus": "10.1.0.20", "bob": "10.2.0.10"}

CA = "winnetou"
CA_DIR = "/root/ca"
CA_DN = "C=CH, O=strongSwan, CN=strongSwan Root CA"
CHARON = "/usr/sbin/charon-systemd"
VICI = "/var/run/charon.vici"

# The plugins charon-systemd loads, by their files: the toy keeps these.
PLUGINS = ("/usr/lib/ipsec/plugins/libstrongswan-random.so",
           "/usr/lib/ipsec/plugins/libstrongswan-nonce.so",
           "/usr/lib/ipsec/plugins/libstrongswan-openssl.so",
           "/usr/lib/ipsec/plugins/libstrongswan-pem.so",
           "/usr/lib/ipsec/plugins/libstrongswan-pkcs1.so",
           "/usr/lib/ipsec/plugins/libstrongswan-pkcs8.so",
           "/usr/lib/ipsec/plugins/libstrongswan-x509.so",
           "/usr/lib/ipsec/plugins/libstrongswan-revocation.so",
           "/usr/lib/ipsec/plugins/libstrongswan-constraints.so",
           "/usr/lib/ipsec/plugins/libstrongswan-kernel-netlink.so",
           "/usr/lib/ipsec/plugins/libstrongswan-socket-default.so",
           "/usr/lib/ipsec/plugins/libstrongswan-vici.so",
           "/usr/lib/ipsec/plugins/libstrongswan-eap-md5.so",
           "/usr/lib/ipsec/plugins/libstrongswan-eap-identity.so")

def plugin_names(files):
    """load list of strongswan.conf: libstrongswan-<n>.so gives n."""
    return " ".join(f.rsplit("libstrongswan-", 1)[1][:-3] for f in files)

# /etc/strongswan.conf of every machine: the three programs each load the
# plugins named, the log of charon in a file, EXTRA what a demo adds.
STRONGSWAN_CONF = """\
charon-systemd {
  load = %s
  filelog {
    charon {
      path = /var/log/charon.log
      time_format = %%b %%e %%T
      ike_name = yes
      flush_line = yes
      default = 1
    }
  }
EXTRA}
swanctl {
  load = pem pkcs1 pkcs8 x509 openssl revocation constraints
}
pki {
  load = random nonce openssl pem pkcs1 pkcs8 x509
}
""" % plugin_names(PLUGINS)

def hosts():
    """The names of the test environment in /etc/hosts of every machine,
    moon.strongswan.org and the others: remote_addrs of a roadwarrior is a
    name. No resolv.conf: no name server here."""
    names = "127.0.0.1 localhost\n" + "".join(
        "%s %s.strongswan.org\n" % (a, n) for n, a in sorted(ADDR.items()))
    def one(node):
        put_any(node, "/etc/hosts", names)
        ssh(node, "rm -f /etc/resolv.conf")
    in_parallel(one, list(DEMO.ALL), "hosts")

def ca_make(ca=CA):
    """The CA of the Certificates Quickstart: an Ed25519 key and its
    self-signed certificate, 10 years."""
    ssh(ca, "mkdir -p %s /etc/swanctl" % CA_DIR)
    put_any(ca, "/etc/strongswan.conf", STRONGSWAN_CONF.replace("EXTRA", ""))
    ssh(ca, "cd %s && pki --gen --type ed25519 --outform pem > strongswanKey.pem"
        % CA_DIR)
    ssh(ca, "cd %s && pki --self --ca --lifetime 3652 --in strongswanKey.pem "
            "--dn '%s' --outform pem > strongswanCert.pem" % (CA_DIR, CA_DN))

def cert_make(stem, ident, serial, ca=CA):
    """A key, the request with ident as CN and subjectAltName, the
    certificate the CA issues from it: <stem>Key.pem, <stem>Cert.pem."""
    ssh(ca, "cd %s && pki --gen --type ed25519 --outform pem > %sKey.pem"
        % (CA_DIR, stem))
    ssh(ca, "cd %s && pki --req --type priv --in %sKey.pem "
            "--dn 'C=CH, O=strongSwan, CN=%s' --san %s --outform pem > %sReq.pem"
        % (CA_DIR, stem, ident, ident, stem))
    ssh(ca, "cd %s && pki --issue --cacert strongswanCert.pem --cakey "
            "strongswanKey.pem --type pkcs10 --in %sReq.pem --serial %s "
            "--lifetime 1826 --outform pem > %sCert.pem"
        % (CA_DIR, stem, serial, stem))

def cert_give(node, stems=(), ca=CA):
    """The CA certificate, and the certificate and key of each stem, from
    the CA into the directories of swanctl on node."""
    ssh(node, "mkdir -p /etc/swanctl/x509ca /etc/swanctl/x509 "
              "/etc/swanctl/private /etc/swanctl/x509crl")
    files = [("strongswanCert.pem", "/etc/swanctl/x509ca/")]
    for s in stems:
        files += [("%sCert.pem" % s, "/etc/swanctl/x509/"),
                  ("%sKey.pem" % s, "/etc/swanctl/private/")]
    for name, where in files:
        put_any(node, where + name, ssh(ca, "cat %s/%s" % (CA_DIR, name)))
    if stems:
        ssh(node, "chmod 600 /etc/swanctl/private/*")

def pki_print(path, crl=False, ca=CA):
    return ssh(ca, "pki --print %s--in %s/%s 2>&1"
               % ("--type crl " if crl else "", CA_DIR, path), check=False)

def charon_start(node, conf, extra=""):
    """strongswan.conf and swanctl.conf written, charon-systemd started, its
    vici socket waited for, swanctl --load-all; its output back."""
    ssh(node, "mkdir -p /etc/swanctl/x509ca /etc/swanctl/x509 "
              "/etc/swanctl/private /etc/swanctl/x509crl /var/run /var/log")
    put_any(node, "/etc/strongswan.conf", STRONGSWAN_CONF.replace("EXTRA", extra))
    put_any(node, "/etc/swanctl/swanctl.conf", conf)
    ssh(node, "nohup %s </dev/null >/var/log/charon.out 2>&1 &" % CHARON)
    if not until(lambda: ssh(node, "test -S %s && echo up" % VICI,
                             check=False).strip() == "up", 20, 0.5):
        raise RuntimeError("charon-systemd did not start on %s:\n%s" % (node, ssh(
            node, "tail -n 20 /var/log/charon.out /var/log/charon.log 2>&1",
            check=False)))
    stats = swanctl(node, "--stats")
    loaded = re.search(r"^loaded plugins: (.*)$", stats, re.M)
    missing = set(plugin_names(PLUGINS).split()) - set(
        loaded.group(1).split() if loaded else ())
    if missing:
        raise RuntimeError("charon-systemd on %s lacks the plugin(s) %s:\n%s"
                           % (node, " ".join(sorted(missing)), log_of(node, "plugin")))
    out = swanctl(node, "--load-all")
    if not out.rstrip().endswith("rc=0"):
        raise RuntimeError("swanctl --load-all refused on %s:\n%s" % (node, out))
    return out.rstrip()[:-len("rc=0")].rstrip()

def swanctl(node, args):
    """One swanctl command, its output and rc=<status> last; never raises."""
    return ssh(node, "swanctl %s 2>&1; echo rc=$?" % args, check=False)

def sas(node):
    return ssh(node, "swanctl --list-sas 2>&1", check=False)

def ike_count(out, name):
    """The IKE_SAs of connection name ESTABLISHED in a --list-sas."""
    return len(re.findall(r"^%s: #\d+, ESTABLISHED" % re.escape(name), out, re.M))

def child_up(out, name):
    """A CHILD_SA name INSTALLED in a --list-sas."""
    return re.search(r"^\s+%s: #\d+, reqid \d+, INSTALLED" % re.escape(name),
                     out, re.M) is not None

def wait_child(node, name, timeout=30):
    return until(lambda: child_up(sas(node), name), timeout, 1)

def vip_of(out):
    """The virtual IP on the local line of a --list-sas, '' when none."""
    m = re.search(r"^\s+local\s.*\[(\d+\.\d+\.\d+\.\d+)\]\s*$", out, re.M)
    return m.group(1) if m else ""

def child_spis(out, name):
    """(in, out) SPIs of CHILD_SA name in a --list-sas."""
    m = re.search(r"^\s+%s: #\d+, reqid \d+, INSTALLED.*?\n\s+in\s+([0-9a-f]+)"
                  r".*?\n\s+out\s+([0-9a-f]+)" % re.escape(name), out, re.S | re.M)
    return (m.group(1), m.group(2)) if m else ("", "")

def ike_spis(out, name):
    """The two SPIs of the IKE_SA of connection name."""
    m = re.search(r"^%s: #\d+, ESTABLISHED, IKEv2, ([0-9a-f]+_i\*?) ([0-9a-f]+_r\*?)"
                  % re.escape(name), out, re.M)
    return m.groups() if m else ("", "")

def log_of(node, word=""):
    """The lines of the log of charon holding word."""
    return ssh(node, "grep -F -- '%s' /var/log/charon.log 2>/dev/null" % word
               if word else "cat /var/log/charon.log 2>/dev/null", check=False)

def reached(out):
    """A ping that lost nothing."""
    return " 0% packet loss" in out

def masquerade(node, out_if, src):
    """The NAT of a home router: what leaves out_if from src takes the
    address of out_if, nftables."""
    put_any(node, "/root/nat.nft", """\
table ip nat {
  chain postrouting {
    type nat hook postrouting priority srcnat; policy accept;
    oifname "%s" ip saddr %s masquerade
  }
}
""" % (out_if, src))
    ssh(node, "nft -f /root/nat.nft")

def neigh_fix(node, ip, peer, num=0):
    """The mac of peer eth<num> given to node for ip, permanent: an a2b that
    drops everything one way drops the answers to arp too."""
    mac = ssh(peer, "cat /sys/class/net/eth%d/address" % num).strip()
    ssh(node, "ip neigh replace %s lladdr %s dev eth0 nud permanent" % (ip, mac))

def counts(taps, do_it):
    """[(node, num, filter)] counted at once while do_it runs: the counts in
    order, -1 for a capture that would not start, and what do_it gave."""
    if not taps:
        return [], do_it()
    node, num, filt = taps[0]
    got = count_on(node, num, filt, lambda: counts(taps[1:], do_it))
    if not got:
        return [-1] * len(taps), None
    inner, out = got["out"]
    return [got["count"]] + inner, out


class Times(Tap):
    """A Tap that keeps the time of each packet."""

    def __init__(self, node, num, filt=""):
        self.times = []
        Tap.__init__(self, node, num, filt)

    def _drain(self):
        for line in self.proc.stdout:
            line = line.rstrip("\n")
            if line.startswith("# waiting"):
                self.live = True
                self.ready_evt.set()
                continue
            pkt = parse_bytes_line(line) if line.startswith("pkt ") else None
            if pkt:
                with self.lock:
                    self.count += 1
                    self.times.append(pkt["when"])
        self.ready_evt.set()

def times_on(node, num, filt, do_it, settle=2.0):
    """The times of the packets matching filt on one interface while do_it
    runs, and what do_it gave."""
    tap = Times(node, num, filt)
    if not tap.ready():
        tap.stop()
        return [], None
    time.sleep(1.0)
    out = do_it()
    time.sleep(settle)
    with tap.lock:
        got = list(tap.times)
    tap.stop()
    return got, out
