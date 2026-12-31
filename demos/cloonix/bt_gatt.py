#!/usr/bin/env python3
"""bt_gatt - GATT between two virtual machines on a Bluetooth air: k1
serves a characteristic, k2 connects, reads it, writes it, reads it again.

    ./bt_gatt.py [net]      the net defaults to nemo

      k1  - - -  bt1  - - -  k2
     x=0    a connection    x=5
     GATT server            GATT client

GATT is how the devices of Bluetooth Low Energy speak once connected: a
server holds services, each a set of characteristics, a value each, and a
client reads and writes them by their UUID; a heart rate belt, a lock or
a sensor is a GATT server. Here bluetoothd, the daemon of BlueZ, does it
on both sides: in k1 a python script registers a service of one
characteristic with bluetoothd on D-Bus, and btmgmt has k1 advertise,
connectable; in k2 a python script asks bluetoothd on D-Bus to find k1,
to connect to it, and to read and write the characteristic. Under them
the kernels of the two guests send ATT in L2CAP over the connection the
air cloonix-bt-air holds between their controllers.

Image: bt_trixie.qcow2
Size:  2 kvm, 1 bt

THE PACKET TO CATCH
-------------------
  The CONNECT_IND of k2, then the ATT of the read and the write, decoded
  by the webshark:

      cloonix cli nemo cnf bt1 sniff=on
      cloonix cli nemo sniff bt1
"""
import os
import re
import sys

# What every demo shares is in demos/lib/demolib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, guarded, hold, need_image, put, run, step, story,
    unavailable, wait_answer, wait_said)

# The service of k1, registered with bluetoothd on D-Bus: one
# characteristic read and written, its value the last one written.
SERVER = """#!/usr/bin/env python3
import sys
import time
import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

SERVICE = "12345678-1234-5678-1234-56789abc0000"
CHAR = "12345678-1234-5678-1234-56789abc0001"
APP = "/cloonix"
SVC = "/cloonix/service0"
CHR = "/cloonix/service0/char0"
PROPS = "org.freedesktop.DBus.Properties"
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SystemBus()
value = list(b"hello from k1")


def svc_props():
    return {"UUID": SERVICE, "Primary": dbus.Boolean(True)}


def chr_props():
    return {"UUID": CHAR, "Service": dbus.ObjectPath(SVC),
            "Flags": dbus.Array(["read", "write"], signature="s")}


class App(dbus.service.Object):
    @dbus.service.method("org.freedesktop.DBus.ObjectManager",
                         out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {dbus.ObjectPath(SVC): {"org.bluez.GattService1": svc_props()},
                dbus.ObjectPath(CHR): {"org.bluez.GattCharacteristic1":
                                       chr_props()}}


class Service(dbus.service.Object):
    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return svc_props()


class Characteristic(dbus.service.Object):
    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return chr_props()

    @dbus.service.method("org.bluez.GattCharacteristic1",
                         in_signature="a{sv}", out_signature="ay")
    def ReadValue(self, options):
        print("read:", bytes(value).decode(), flush=True)
        start = int(options.get("offset", 0))
        return dbus.Array([dbus.Byte(b) for b in value[start:]],
                          signature="y")

    @dbus.service.method("org.bluez.GattCharacteristic1",
                         in_signature="aya{sv}")
    def WriteValue(self, new, options):
        value[:] = [int(b) for b in new]
        print("written:", bytes(value).decode(), flush=True)


def has_hci0():
    try:
        root = dbus.Interface(bus.get_object("org.bluez", "/"),
                              "org.freedesktop.DBus.ObjectManager")
        return "/org/bluez/hci0" in root.GetManagedObjects()
    except dbus.exceptions.DBusException:
        return False


end = time.time() + 30
while not has_hci0():
    if time.time() > end:
        sys.exit("no hci0 in bluetoothd after 30 s")
    time.sleep(0.5)
App(bus, APP)
Service(bus, SVC)
Characteristic(bus, CHR)
loop = GLib.MainLoop()


def refused(err):
    print("RegisterApplication refused:", err, flush=True)
    loop.quit()


dbus.Interface(bus.get_object("org.bluez", "/org/bluez/hci0"),
               "org.bluez.GattManager1").RegisterApplication(
    APP, {}, reply_handler=lambda: print("GATT application registered",
                                         flush=True),
    error_handler=refused)
loop.run()
"""

# The client of k2, bluetoothd driven on D-Bus: k1 found by its
# advertising, connected, its characteristic read, written, read again.
CLIENT = """#!/usr/bin/env python3
import sys
import time
import dbus

CHAR = "12345678-1234-5678-1234-56789abc0001"
PROPS = "org.freedesktop.DBus.Properties"
addr, text = sys.argv[1].upper(), sys.argv[2]
bus = dbus.SystemBus()
root = dbus.Interface(bus.get_object("org.bluez", "/"),
                      "org.freedesktop.DBus.ObjectManager")


def until(what, test, secs):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = test()
        except dbus.exceptions.DBusException:
            got = None
        if got:
            return got
        time.sleep(0.5)
    sys.exit("gatt: " + what + " not seen in " + str(secs) + " s")


def of_k1(objects):
    return [p for p, i in objects.items() if p.startswith(path) and
            str(i.get("org.bluez.GattCharacteristic1", {}).get("UUID", ""))
            == CHAR]


until("hci0 in bluetoothd",
      lambda: "/org/bluez/hci0" in root.GetManagedObjects(), 30)
hci = bus.get_object("org.bluez", "/org/bluez/hci0")
dbus.Interface(hci, PROPS).Set("org.bluez.Adapter1", "Powered",
                               dbus.Boolean(True))
adapter = dbus.Interface(hci, "org.bluez.Adapter1")
adapter.SetDiscoveryFilter({"Transport": "le"})
path = "/org/bluez/hci0/dev_" + addr.replace(":", "_")
adapter.StartDiscovery()
until("the advertising of " + addr,
      lambda: path in root.GetManagedObjects(), 30)
adapter.StopDiscovery()
print("gatt: found", addr, flush=True)
dev = bus.get_object("org.bluez", path)
for attempt in (1, 2):
    try:
        dbus.Interface(dev, "org.bluez.Device1").Connect(timeout=45)
        break
    except dbus.exceptions.DBusException as err:
        print("gatt: connect, attempt", attempt, err.get_dbus_message(),
              flush=True)
        time.sleep(2)
props = dbus.Interface(dev, PROPS)
until("the connection to " + addr,
      lambda: props.Get("org.bluez.Device1", "Connected"), 10)
print("gatt: connected", flush=True)
until("the services of " + addr,
      lambda: props.Get("org.bluez.Device1", "ServicesResolved"), 30)
found = until("the characteristic " + CHAR,
              lambda: of_k1(root.GetManagedObjects()), 10)
char = dbus.Interface(bus.get_object("org.bluez", found[0]),
                      "org.bluez.GattCharacteristic1")
print("gatt: read", bytes(char.ReadValue({})).decode(), flush=True)
char.WriteValue(dbus.Array([dbus.Byte(b) for b in text.encode()],
                           signature="y"), {})
print("gatt: written", text, flush=True)
print("gatt: read", bytes(char.ReadValue({})).decode(), flush=True)
dbus.Interface(dev, "org.bluez.Device1").Disconnect()
"""


def evidence():
    """What the air and the two kvm say, given with a failure."""
    text = run(f"cloonix cli {NET} cnf bt1 show", check=False,
               quiet=True).stdout
    for kvm in ("k1", "k2"):
        r = run(f'''
cloonix cli {NET} ssh {kvm} "btmgmt --index 0 info; journalctl -u bluetooth --no-pager -n 15; dmesg | tail -n 10"
''', check=False, quiet=True, hang=60)
        text += "\n--- %s\n%s%s" % (kvm, r.stdout, r.stderr)
    return text


def address_of(kvm):
    """The address of the controller of a kvm, as the air shows it."""
    out = run(f"cloonix cli {NET} cnf bt1 show", quiet=True).stdout
    m = re.search(r"\n\s+%s (02:cb:[0-9a-f:]{11})" % kvm, out)
    return m.group(1) if m else ""


def main():
    need_image("bt_trixie.qcow2")
    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf k1 x=-150 y=0
cloonix cli {NET} cnf bt1 x=0 y=-90
cloonix cli {NET} cnf k2 x=150 y=0
""")

    step("the air bt1, two kvm, a controller each on it")
    run(f"""
cloonix cli {NET} add bt bt1
cloonix cli {NET} add kvm k1 ram=1000 cpu=2 eth=1 bt_trixie.qcow2
cloonix cli {NET} add kvm k2 ram=1000 cpu=2 eth=1 bt_trixie.qcow2
""")
    wait_answer("k1", 180)
    wait_answer("k2", 180)
    run(f"""
cloonix cli {NET} cnf k1 map x=0 y=0
cloonix cli {NET} cnf k2 map x=5 y=0
cloonix cli {NET} cnf k1 bt=bt1
cloonix cli {NET} cnf k2 bt=bt1
cloonix cli {NET} ssh k1 "systemctl start bluetooth"
cloonix cli {NET} ssh k2 "systemctl start bluetooth"
""")
    addr = address_of("k1")
    if not addr:
        sys.exit("the show of bt1 has no address of k1:\n" + evidence())
    r = run(f"""
cloonix cli {NET} ssh k1 "python3 -c 'import dbus.mainloop.glib; from gi.repository import GLib'"
""", check=False)
    if r.returncode:
        unavailable("bt_trixie.qcow2 has no python3-gi, made before it was "
                    "added; rebuild it:\n"
                    "vm_create/cnt_kvm_demo/doitall.sh bt\n" + r.stderr)

    step("k1, a GATT server: its service on D-Bus, its advertising "
         "connectable")
    put("k1", "/root/gatt_server.py", SERVER)
    put("k2", "/root/gatt_client.py", CLIENT)
    run(f"""
cloonix cli {NET} ssh k1 "nohup python3 /root/gatt_server.py </dev/null >/tmp/gatt_server.log 2>&1 &"
""")
    ok, out = wait_said(f'cloonix cli {NET} ssh k1 "cat /tmp/gatt_server.log"',
                        "GATT application registered", 45)
    if not ok:
        failed("the service of k1 not registered with bluetoothd in 45 s:\n"
               + out + evidence())
        return
    # after bluetoothd took hci0, so that its start does not undo them
    run(f"""
cloonix cli {NET} ssh k1 "btmgmt --index 0 name cloonix-k1"
cloonix cli {NET} ssh k1 "btmgmt --index 0 power on"
cloonix cli {NET} ssh k1 "btmgmt --index 0 connectable on"
cloonix cli {NET} ssh k1 "btmgmt --index 0 advertising on"
""")
    story()
    story("  k1 serves the characteristic 12345678-...-56789abc0001, "
          "\"hello from k1\"")

    step("k2, a GATT client: k1 found, connected, read, written, read again")
    r = run(f"""
cloonix cli {NET} ssh k2 "python3 /root/gatt_client.py {addr} hello-from-k2"
""", check=False, hang=240)
    out = r.stdout + r.stderr
    story(out.rstrip())
    reads = [x.strip() for x in re.findall(r"gatt: read (.*)", out)]
    if reads != ["hello from k1", "hello-from-k2"]:
        failed("k2 did not read hello from k1, then its own hello-from-k2: "
               "reads %s\n%s%s" % (reads, out, evidence()))
        return
    r = run(f'cloonix cli {NET} ssh k1 "cat /tmp/gatt_server.log"')
    if "written: hello-from-k2" not in r.stdout:
        failed("the server of k1 did not log the write of k2:\n" + r.stdout
               + evidence())
        return
    story()
    story("  k2 read \"hello from k1\", wrote \"hello-from-k2\", read it back")
    story()
    story("""
    k2 found k1 by its advertising, connectable, and connected: its
    controller sent CONNECT_IND, both controllers then meet on the
    data channels at each connection event. bluetoothd of k2 asked
    the services of k1 by ATT, found the characteristic by its UUID,
    read it, wrote it and read it again; bluetoothd of k1 answered
    from the service of the python script, which logged the write.""")
    hold()
    story(f"""
The two kvm are left on the air bt1, the server of k1 running. Things to
try:
cloonix cli {NET} cnf bt1 sniff=on
cloonix cli {NET} sniff bt1
cloonix cli {NET} ssh k2 "python3 /root/gatt_client.py {addr} again"
cloonix cli {NET} cnf bt1 show""")


guarded(main, ["k1", "k2"])
