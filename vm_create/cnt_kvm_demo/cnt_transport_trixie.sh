#!/bin/bash
# transport_trixie: ../cnt_kvm/cnt_trixie.sh plus what the transport toy
# plays: haproxy and curl for HTTP/3, aioquic, iperf3, nftables, conntrack.
. "$(dirname "$0")/demo_common.sh"
demo_begin transport_trixie
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.
LIST="adduser,iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,tcpdump,iw,hostapd,wpasupplicant,"
LIST+="haproxy,curl,openssl,python3,python3-aioquic,iperf3,nftables,conntrack"

EXTRA="netcat-openbsd psmisc ethtool"
demo_strap
for b in /usr/sbin/haproxy /usr/bin/curl /usr/bin/iperf3; do
  if [ ! -x "${TRIXIE}${b}" ]; then
    echo "ERROR: ${b} is not in ${TRIXIE}, the mirror does not carry it"
    exit 1
  fi
done
if [ -z "$(ls -d ${TRIXIE}/usr/lib/python3/dist-packages/aioquic 2>/dev/null)" ]; then
  echo "ERROR: aioquic is not in ${TRIXIE}, the mirror does not carry"
  echo "       python3-aioquic"
  exit 1
fi
demo_apt
# HTTP/3 needs both: haproxy built with QUIC, curl with HTTP3.
fct_unshare_chroot "haproxy -vv 2>/dev/null | grep -q USE_QUIC=1" || \
  echo "  WARNING transport_trixie: haproxy without QUIC, http3.py will fail"
fct_unshare_chroot "curl -V | grep -q HTTP3" || \
  echo "  WARNING transport_trixie: curl without HTTP3, http3.py will fail"
# Say what is in the image.
echo "  transport_trixie: haproxy, curl, aioquic, iperf3 in place"
demo_end
