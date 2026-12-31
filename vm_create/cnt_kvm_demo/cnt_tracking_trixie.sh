#!/bin/bash
# tracking_trixie: ../cnt_kvm/cnt_trixie.sh plus readsb, the decoder of the
# ADS-B of aircraft, and gpsd with its clients, the decoder of the AIS of
# ships: the receivers of tracking/adsb.py and tracking/ais.py.
. "$(dirname "$0")/demo_common.sh"
demo_begin tracking_trixie
LIST="adduser,iputils-ping,net-tools,procps,iproute2,"
LIST+="rsyslog,strace,vim,kmod,tcpdump,readsb,gpsd,gpsd-clients,python3"
demo_strap
demo_apt
for b in /usr/bin/readsb /usr/sbin/gpsd /usr/bin/gpspipe; do
  if [ ! -x ${TRIXIE}${b} ]; then
    echo "ERROR: ${b} is not in ${TRIXIE}, the mirror does not carry it"
    exit 1
  fi
done
echo "  tracking_trixie: readsb and gpsd in place"
demo_end
