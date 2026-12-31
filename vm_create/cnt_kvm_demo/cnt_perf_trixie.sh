#!/bin/bash
# perf_trixie: ../cnt_kvm/cnt_trixie.sh plus the measurement tools and
# mptcpize, a program on Multipath TCP.
. "$(dirname "$0")/demo_common.sh"
demo_begin perf_trixie
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.
LIST="adduser,iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,tcpdump,iw,hostapd,wpasupplicant,"
LIST+="iperf3,mtr-tiny,socat,ethtool,curl,python3,mptcpize"

EXTRA="netcat-openbsd psmisc nload iputils-tracepath hping3"
demo_strap
for b in /usr/bin/iperf3 /usr/bin/mptcpize; do
  if [ ! -x "${TRIXIE}${b}" ]; then
    echo "ERROR: ${b} is not in ${TRIXIE}, the mirror does not carry it"
    exit 1
  fi
done
demo_apt
# Nothing to claim: no state, no dropped privileges.
# Say what is in the image.
echo "  perf_trixie: the measurement tools in place"
demo_end
