#!/bin/bash
# bt_trixie.qcow2: trixie.qcow2 plus BlueZ and python3, for the kvm of a
# Bluetooth air (demos/cloonix/bt.py and bt_gatt.py): bluetoothd, btmgmt,
# bluetoothctl, the python of dbus and of GLib for a GATT service on D-Bus;
# hci_vhci is a module of the kernel of trixie, the agent of cloonix loads
# it.
DISTRO="trixie"
VMNAME="pod"
SRC="trixie.qcow2"
BULK="/var/lib/cloonix/bulk"
QCOW2="bt_${DISTRO}.qcow2"
REPO="http://10.117.0.1/${DISTRO}"
APT="DEBIAN_FRONTEND=noninteractive DEBCONF_NONINTERACTIVE_SEEN=true \
     apt-get -o Dpkg::Options::=--force-confdef \
     -o Acquire::Check-Valid-Until=false \
     --allow-unauthenticated --assume-yes"
. "$(dirname "$0")/../cnt_kvm/desk_common.sh"
desk_start
desk_ssh "the mirror could not be made the apt source" "cat > /etc/apt/sources.list << EOF2
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO} main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO}-updates main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${REPO}-security ${DISTRO}-security main contrib non-free non-free-firmware
EOF2"
desk_ssh "apt update failed" "${APT} update"
desk_ssh "bluez could not be installed" \
         "${APT} install --no-install-recommends bluez python3 python3-dbus python3-gi kmod"
desk_ssh "no btmgmt in the guest" "test -x /usr/bin/btmgmt"
desk_ssh "no bluetoothctl in the guest" "test -x /usr/bin/bluetoothctl"
desk_ssh "no bluetoothd as a service in the guest" \
         "systemctl cat bluetooth.service >/dev/null"
desk_ssh "no python of dbus and GLib in the guest" \
         "python3 -c \"import dbus.mainloop.glib, dbus.service; from gi.repository import GLib\""
desk_ssh "no hci_vhci in the kernel of the guest" \
         "modinfo hci_vhci >/dev/null"
desk_ssh "/etc/resolv.conf could not be removed" "rm -f /etc/resolv.conf"
desk_stop
