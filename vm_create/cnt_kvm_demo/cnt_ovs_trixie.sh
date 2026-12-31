#!/bin/bash
# ovs_trixie: ../cnt_kvm/cnt_trixie.sh plus open vswitch and the os-ken
# controller, for the demos of toy_targz/ovs_demo.
. "$(dirname "$0")/demo_common.sh"
demo_begin ovs_trixie
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.
LIST="adduser,iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,tcpdump,iw,hostapd,wpasupplicant,"
LIST+="openvswitch-switch,openvswitch-common,python3,python3-os-ken,curl"

EXTRA="iperf3 netcat-openbsd psmisc ethtool conntrack"
demo_strap
if [ ! -x "${TRIXIE}/usr/bin/ovs-ofctl" ]; then
  echo "ERROR: /usr/bin/ovs-ofctl is not in ${TRIXIE}, the mirror does not"
  echo "       carry openvswitch-common"
  exit 1
fi
if [ ! -x "${TRIXIE}/usr/bin/osken-manager" ]; then
  echo "ERROR: /usr/bin/osken-manager is not in ${TRIXIE}, the mirror does not"
  echo "       carry python3-os-ken"
  exit 1
fi
demo_apt
# openvswitch trees: claimed for uid 0 (ovsdb database, vswitchd socket).
fct_unshare_chroot "mkdir -p /etc/openvswitch /var/lib/openvswitch /var/log/openvswitch"
for i in "/etc/openvswitch" "/var/lib/openvswitch" "/var/log/openvswitch" "/var/run/openvswitch" ; do
  if [ -e "${TRIXIE}${i}" ]; then
    fct_unshare_all "chown -R 0:0 ${TRIXIE}${i}"
    fct_unshare_all "chmod -R u+rwX ${TRIXIE}${i}"
  fi
done
# Say what is in the image.
echo "  ovs_trixie: ovs and os-ken in place"
demo_end
