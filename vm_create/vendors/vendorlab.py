"""vendorlab - what the labs of vm_create/vendors share: the demolib of the
demos, the image got when bulk has it not, and what to read of a router that
does not start."""
import os
import subprocess
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "demos", "lib"))
from demolib import CLOONIX, NET, check_net, run


def vendor_image(image, script):
    """image is in bulk, or its script gets it now."""
    check_net()
    has = run(f"cloonix cli {NET} dump images", check=False, quiet=True).stdout
    names = [n for line in has.splitlines() for n in line.split()[1:2]]
    if image in names or image + ".tar.gz" in names:
        return
    print("%s is not in bulk, %s gets it" % (image, script), flush=True)
    if subprocess.call([os.path.join(HERE, script)]):
        sys.exit("no image %s, the lab cannot run" % image)


def report(node, commands):
    """What a router that is not ready says of itself, in a file to send."""
    path = os.path.join(os.path.expanduser("~"), node + "_report.txt")
    with open(path, "w") as out:
        for cmd in commands:
            out.write("\n===== %s\n" % cmd)
            try:
                r = subprocess.run(CLOONIX + ["cli", NET, "ssh", node, cmd],
                                   capture_output=True, text=True, timeout=30,
                                   errors="replace", stdin=subprocess.DEVNULL)
                out.write((r.stdout + r.stderr)[-40000:])
            except subprocess.TimeoutExpired:
                out.write("no answer in 30 s\n")
    sys.exit("%s is not ready. What it says of itself is in\n%s"
             % (node, path))


COMMON = ("cat /proc/1/cmdline | tr '\\0' ' '", "ps axfww || ps",
          "ip addr", "ulimit -a", "cat /proc/1/status /proc/self/uid_map",
          "cat /cloonixmnt/tmp/cloonix_sbin_init.log",
          "cat /proc/sys/fs/inotify/max_user_instances", "df -h", "free -m")
