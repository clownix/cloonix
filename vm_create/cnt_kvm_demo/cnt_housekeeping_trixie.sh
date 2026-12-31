#!/bin/bash
# housekeeping_trixie: ../cnt_kvm/cnt_trixie.sh plus what the housekeeping
# toy plays: lldpd, linuxptp, avahi with its D-Bus and nss-mdns.
. "$(dirname "$0")/demo_common.sh"
demo_begin housekeeping_trixie
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.
LIST="adduser,iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,tcpdump,iw,hostapd,wpasupplicant,"
LIST+="lldpd,linuxptp,avahi-daemon,avahi-utils,libnss-mdns,dbus,curl,python3"

EXTRA="psmisc ethtool"
demo_strap
for b in /usr/sbin/lldpd /usr/sbin/ptp4l /usr/sbin/avahi-daemon /usr/bin/dbus-daemon; do
  if [ ! -x "${TRIXIE}${b}" ]; then
    echo "ERROR: ${b} is not in ${TRIXIE}, the mirror does not carry it"
    exit 1
  fi
done
demo_apt
# Say what is in the image.
echo "  housekeeping_trixie: lldpd, linuxptp, avahi in place"
demo_end
