#!/usr/bin/env python3
r"""nginx - a port of the host that arrives inside a container.

    ./nginx.py [net]          the net defaults to nemo

One container, one wire, one nat::

                    published: HOSTPORT -> 80
                            |
    Cnt1 ---- lan1 ---- [nat1] ---- the host
  10.117.0.10        10.117.0.1
   nginx :80          = the host

A cloonix network is isolated and its nat is egress only; a published port
is the one way in, spelled as docker spells it, publish=HOSTPORT:80.

  ACT 1  the container, the nat, the wire.
  ACT 2  nginx started inside Cnt1, serving one page, read from inside.
  ACT 3  the same page asked for from the host, with nothing published.
  ACT 4  the port published, and the same question answered.
  ACT 5  the port moved, then taken away, nginx never told of it.

Image: proxy_trixie (nginx-light and curl)
Size:  1 container, 1 lan, 1 nat

THE PACKET TO CATCH
-------------------
  The interface of the container, with the port published:

    cloonix cli nemo cnf Cnt1 eth0 sniff=on
    cloonix cli nemo sniff Cnt1 eth0 --dump tcp port 80

  The connection leaves the host as HOSTPORT and arrives on this wire as
  80: a filter on HOSTPORT catches nothing. During ACT 3, nothing being
  published, nothing appears either: the connection is never carried, so
  there is nothing to drop.

Important
  The address is set by hand, 10.117.0.10 and its gateway 10.117.0.1, by
  two commands, where a dhcp client costs a hundred lines;
  demos/cloonix/nat.py shows the dhcp exchange.

  The host port is asked of the kernel, not fixed, so a second run does not
  meet the port of the first; it is printed, to put in a browser.

  A cnf changes the ports and cuts nothing: the connections already open
  through that nat go on, those of a port taken away too.

WHAT A PUBLISHED PORT IS
------------------------
A nat has its sockets from cloonix-proxymous, a process of the host with no
privilege. A published port is a port that process holds on the host, and
the nat carries what arrives there to the container. No firewall rule is
written, no privilege taken, and the port goes with the nat. docker reaches
the same result with an iptables DNAT rule and a userland proxy, both root,
both able to outlive their container:

    cloonix cli nemo add nat nat1 publish=8080:80
    cloonix cli nemo cnf nat1 publish=9090:80
    cloonix cli nemo cnf nat1 publish=none

publish=5353:53/udp does the same for udp; each cnf replaces the whole list.
"""
import os
import socket
import sys
import time

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, need_image, needs_subuid, put,
    reached, run, step, story, wait_answer)

def pause(what):
    """Stop until a key comes, where somebody can press one.

    A terminal is one place, the Demo panel of the canvas another: there
    every key typed in the log reaches this stdin as a line, and the panel
    says so with CLOONIX_DEMO_KEY=1. Run from a script, or by
    debug/demo_test.py, nobody is there and the demo goes on.
    """
    print()
    print("    %s" % what)
    if sys.stdin.isatty() or os.environ.get("CLOONIX_DEMO_KEY") == "1":
        print("    press Enter here to go on")
        sys.stdin.readline()
    print()

NGINX_CONF = """user root;
worker_processes 1;
error_log /var/log/nginx/error.log;
pid /tmp/nginx.pid;
events { worker_connections 64; }
http {
    access_log /var/log/nginx/access.log;
    server {
        listen PORT default_server;
        root /var/www/html;
        index index.html;
    }
}
"""

def knock(port, timeout=4):
    """Open the published port from the HOST and say what came back.

    A socket rather than curl: the demo must run where curl is not
    installed, and what is wanted here is the plain answer to "did the
    connection open at all", answered by the name of an exception rather
    than by the exit code of a tool.
    """
    try:
        with socket.create_connection(("127.0.0.1", port), timeout) as sk:
            sk.sendall(b"GET / HTTP/1.0\r\nHost: cnt1\r\n\r\n")
            sk.settimeout(timeout)
            got = b""
            while len(got) < 4096:
                more = sk.recv(1024)
                if not more:
                    break
                got += more
        return got.decode("utf-8", "replace")
    except OSError as err:
        return "no connection: %s" % err.__class__.__name__

def port_is_free(port):
    """True when nothing on this host has the port."""
    s = socket.socket()
    try:
        s.bind(("127.0.0.1", port))
        return True
    except OSError:
        return False
    finally:
        s.close()

def free_host_port():
    """A port nothing on this host is using, asked of the kernel."""
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port

def body_of(said):
    """What came after the http headers, or the whole thing if there are none."""
    return said.split("\r\n\r\n", 1)[1].strip() if "\r\n\r\n" in said \
        else said.strip()


CARD = r"""
                    published: HOSTPORT -> 80
                            |
    Cnt1 ---- lan1 ---- [nat1] ---- the host
  10.117.0.10        10.117.0.1
   nginx :80          = the host

  One container, one wire, one nat. Nothing is routed and nothing is
  bridged: the whole demo is the arrow above, a port of the machine you
  are sitting at carried to port 80 of a container that has no address
  on any network you can reach.
"""

def main():
    needs_subuid()
    step("checking the net and the image")
    need_image("proxy_trixie")
    story(CARD)

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf Cnt1 x=-250 y=0
cloonix cli {NET} cnf lan1 x=0 y=0
cloonix cli {NET} cnf nat1 x=250 y=0
cloonix cli {NET} cnf Cnt1 eth0 angle=90
""")

    step("ACT 1: the container, the nat, the wire")
    story()
    run(f"""
cloonix cli {NET} add cnt Cnt1 eth=1 proxy_trixie
cloonix cli {NET} add nat nat1
cloonix cli {NET} plug Cnt1 eth0 lan1
cloonix cli {NET} plug nat1 lan1
""")
    wait_answer("Cnt1")
    run(f"""
cloonix cli {NET} ssh Cnt1 "ip addr add 10.117.0.10/24 dev eth0"
cloonix cli {NET} ssh Cnt1 "ip link set dev eth0 up"
cloonix cli {NET} ssh Cnt1 "ip route add default via 10.117.0.1"
""")
    story()
    story('    Cnt1 is 10.117.0.10, and that is its only address: the one the')
    story('    published ports of a nat go to, set by hand here, so there is')
    story("    no dhcp to wait for.")
    story()
    # The nat learns the guest from its frames: a first ping to the gateway
    # is the proof it carries traffic outward, and what a later publish
    # carries inward is delivered to a guest it has seen.
    out = run(f'cloonix cli {NET} ssh Cnt1 "ping -c 3 -W 1 10.117.0.1"', check=False).stdout
    story("    %s reaches its gateway: %s" %
          ("Cnt1", "yes" if reached(out) else "no"))
    story()

    step("ACT 2: nginx inside the container")
    story()
    # the page and the configuration, then nginx in the background
    put("Cnt1", "/etc/nginx/nginx.conf", NGINX_CONF.replace("PORT", "80"))
    run(f'cloonix cli {NET} ssh Cnt1 "mkdir -p /var/www/html /var/log/nginx"')
    put("Cnt1", "/var/www/html/index.html", "hello from cloonix container Cnt1\n")
    said = run(f'cloonix cli {NET} ssh Cnt1 "nginx -t 2>&1"', check=False).stdout
    if "successful" not in said:
        failed("nginx refused its configuration:\n%s" % said)
    run(f"""
cloonix cli {NET} ssh Cnt1 "pkill nginx; true"
cloonix cli {NET} ssh Cnt1 "nginx </dev/null >/tmp/nginx.log 2>&1 &"
""", check=False)
    time.sleep(2)
    inside = run(f'cloonix cli {NET} ssh Cnt1 "curl -sS -m 5 http://127.0.0.1/ 2>&1"', check=False).stdout.strip()
    story()
    story('    read from INSIDE Cnt1, before any claim about the host:')
    story("      %s" % (inside or "(nothing)"))
    ok_inside = "hello from cloonix container Cnt1" in inside
    if not ok_inside:
        said = run(f'cloonix cli {NET} ssh Cnt1 "cat /tmp/nginx.log /var/log/nginx/error.log 2>&1"', check=False).stdout
        raise RuntimeError("nginx is not serving inside the container:\n%s"
                           % (said.strip() or "it logged nothing"))
    story()

    step("ACT 3: the same page, asked from the HOST, nothing published")
    story()
    host_port = free_host_port()
    story("    the host port for this run is %d, asked of the kernel so a"
          % host_port)
    story("    second run does not fight the first for a fixed number.")
    story()
    said = knock(host_port)
    ok_closed = "hello from cloonix container Cnt1" not in said
    story("      http://127.0.0.1:%d/  ->  %s"
          % (host_port, said.strip().split("\n")[0] or "(nothing)"))
    story()
    story("    Refused, and that is the demonstration. nginx is running and")
    story("    listening; the container is up and cabled; the nat is up and")
    story("    carrying traffic outward. A nat is egress only until it is")
    story("    asked, so there is nothing carrying this connection in.")
    story()

    step("ACT 4: the port published")
    story()
    r = run(f'cloonix cli {NET} cnf nat1 publish={host_port}:80', check=False)
    ok_published = (r.returncode == 0)
    if not ok_published:
        story("      the server would not take it: %s"
              % ((r.stdout + r.stderr).strip() or "it said nothing"))
    else:
        time.sleep(1)
        said = knock(host_port)
        story()
        story("      http://127.0.0.1:%d/  ->  %s"
              % (host_port, body_of(said) or "(nothing)"))
        # A knock that opened but got nothing is retried a while: the log
        # then says whether the published port was slow or never answered.
        waited = 0
        while ("hello from cloonix container Cnt1" not in said) and ("Timeout" in said) and (waited < 30):
            time.sleep(3)
            waited += 3
            said = knock(host_port)
        if waited:
            story("      the port answered after %ds more: %s"
                  % (waited, "yes" if "hello from cloonix container Cnt1" in said else "no"))
        ok_published = "hello from cloonix container Cnt1" in said
    story()
    story('    Nothing inside Cnt1 changed between the two knocks. The same')
    story("    nginx was listening on port 80 for both, it was never")
    story("    reloaded and never told anything. What changed is that cloonix")
    story("    holds port %d of the host now, and carries what arrives there"
          % host_port)
    story("    to port 80 of the container.")
    story()
    pause("open http://127.0.0.1:%d/ in a browser now, a new tab of this "
          "one does: the page comes from the container" % host_port)

    step("ACT 5: moved, then taken away")
    story()
    second_port = free_host_port()
    run(f'cloonix cli {NET} cnf nat1 publish={second_port}:80', check=False)
    time.sleep(1)
    moved = knock(second_port)
    # A knock that opened but got nothing is retried a while: the log then
    # says whether the moved port was slow or never answered.
    waited = 0
    while ("hello from cloonix container Cnt1" not in moved) and ("Timeout" in moved) and (waited < 30):
        time.sleep(3)
        waited += 3
        moved = knock(second_port)
    if waited:
        story("      the new port answered after %ds more: %s"
              % (waited, "yes" if "hello from cloonix container Cnt1" in moved else "no"))
    gone = knock(host_port)
    story()
    story("      the new port %-6d -> %s"
          % (second_port, body_of(moved) or "(nothing)"))
    story("      the old port %-6d -> %s"
          % (host_port, gone.strip().split("\n")[0] or "(nothing)"))
    ok_moved = ("hello from cloonix container Cnt1" in moved) and ("hello from cloonix container Cnt1" not in gone)
    story()
    story("    Each cnf replaces the whole list, so a nat publishes what the")
    story("    last one said and nothing else -- which is why the old port")
    story("    went away without being mentioned.")
    story()
    run(f'cloonix cli {NET} cnf nat1 publish=none', check=False)
    time.sleep(1)
    said = knock(second_port)
    ok_closed_again = "hello from cloonix container Cnt1" not in said
    story()
    story("      with nothing published again: %s"
          % (said.strip().split("\n")[0] or "(nothing)"))
    story()
    story("    And nginx, which was never part of any of this, is still")
    story("    serving the same page to whoever is inside:")
    inside = run(f'cloonix cli {NET} ssh Cnt1 "curl -sS -m 5 http://127.0.0.1/ 2>&1"', check=False).stdout.strip()
    story("      %s" % (inside or "(nothing)"))
    story()

    bad = []
    if not ok_inside:
        bad.append("nginx never served the page inside the container, so"
                   " nothing after act 2 means anything")
    if not ok_closed:
        bad.append("the host reached the container with nothing published,"
                   " so act 3 shows nothing: a nat is egress only until"
                   " asked")
    if not ok_published:
        bad.append("the published port did not carry the connection in")
    if not ok_moved:
        bad.append("moving the port with a second cnf did not work: the new"
                   " port did not answer, or the old one still did")
    if not ok_closed_again:
        bad.append("publish=none left the port open, so what a nat"
                   " publishes cannot be taken back")
    if bad:
        failed("\n" + "\n".join("  " + b for b in bad))

    last = 8080 if port_is_free(8080) else free_host_port()
    run(f'cloonix cli {NET} cnf nat1 publish={last}:80', check=False)
    time.sleep(1)
    said = knock(last)
    story()
    story("      http://127.0.0.1:%d/  ->  %s"
          % (last, body_of(said).strip().split("\n")[0] or "(nothing)"))

    story(f"""
the network is left up, with the port published. Things to try:

  read the page in a browser on this machine:
    http://127.0.0.1:{last}/

  watch the connection arrive on the wire of the container, and note the
  port: it leaves the host as {last} and gets here as 80.
cloonix cli {NET} cnf Cnt1 eth0 sniff=on
cloonix cli {NET} sniff Cnt1 eth0 --dump tcp port 80

  change the page and reload the browser, nginx serving it from the
  container the whole time:
cloonix cli {NET} ssh Cnt1 "echo hello again > /var/www/html/index.html"

  take it away, and watch the browser stop being able to reach it:
cloonix cli {NET} cnf nat1 publish=none
""")

if __name__ == "__main__":
    guarded(main, ["Cnt1", "nat1"])
