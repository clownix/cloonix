#!/usr/bin/env python3
"""sub_guest_users - a simple user of a guest, a container and a kvm each,
gets nothing more by what cloonix runs in it: the exec server, which gives a
shell of root, takes the call of root alone; so does the socket by which its
lines go to the syslog of the net; and nothing a simple user can write lies in
/cloonixmnt. In a toy run, which makes no kvm, a second container stands for
the kvm."""
import shlex
from sublib import *

C, K = "tisubGuc", "tisubGuk"
SOCK = "/cloonixmnt/tmp/unix_cloonix_"

# "id -u" asked by a frame of cxp_wire.h: its length, OP_EXEC, a json
CALL = r"""use Socket;
my ($at, $type) = @ARGV;
socket(my $s, PF_UNIX, $type, 0) or die "socket: $!\n";
if (!connect($s, sockaddr_un($at))) { print "refused\n"; exit; }
if ($type == 2) { print "taken\n"; exit; }
my $body = "{\"cmd\":\"id -u\"}";
syswrite($s, pack("NC", length($body) + 1, 1) . $body);
my ($all, $b) = ("", "");
$all .= $b while (sysread($s, $b, 4096));
print(($all =~ /(\d+)\n/) ? "runs as $1\n" : "nothing\n");
"""


def users(name):
    ssh(name, "echo %s > /tmp/call.pl; chmod 644 /tmp/call.pl"
        % shlex.quote(CALL))
    socks = (("cxp_sock", 1, "runs as 0"), ("kerr_sock", 2, "taken"))
    if "perl" not in ssh(name, "command -v perl", check=False):
        skipped("the sockets of the agent of %s" % name,
                "no perl in its image, as in a toy")
        socks = ()
    for sock, kind, root in socks:
        ask = "perl /tmp/call.pl %s%s %d" % (SOCK, sock, kind)
        said = ssh(name, ask, check=False).strip()
        if said != root:
            raise Fail("%s: root calls %s: %r, %r expected"
                       % (name, sock, said, root))
        said = ssh(name, "su -s /bin/sh nobody -c '%s'" % ask,
                   check=False).strip()
        if said != "refused":
            raise Fail("%s: a simple user calls %s: %s" % (name, sock, said))
    said = ssh(name, "su -s /bin/sh nobody -c 'find /cloonixmnt -writable "
                     "! -type l 2>/dev/null'", check=False).strip()
    if said:
        raise Fail("%s: a simple user writes in %s" % (name, said))
    print("      %-12s nobody has nothing to write in /cloonixmnt%s"
          % (name, ", the sockets of the agent refuse him" if socks else ""))


def sub_guest_users():
    clean(C, K)
    try:
        add_cnt(C, "s")
        kvm_or_cnt(K)
        for name in C, K:
            wait_answer(name)
            users(name)
    finally:
        clean(C, K)


if __name__ == "__main__":
    run("the users of a guest", sub_guest_users)
