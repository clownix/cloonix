#!/bin/bash
# def_v2x_trixie.sh - v2x_trixie, read by cnt_v2x_trixie.sh and
# kvm_v2x_trixie.sh: gpsd and socktap of Vanetza, the ETSI ITS-G5 stack of
# the cars. Vanetza is not in trixie: vanetza_build.sh compiles socktap in a
# build root of the same mirror, from the vanetza tree get_sources.sh
# fills (demo_deb).
DEF_NAME="v2x_trixie"
DEF_DEB="vanetza vanetza.tar.gz"
DEF_LIST="iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,"
DEF_LIST+="tcpdump,iw,gpsd,gpsd-clients,python3"
DEF_CHECK="/usr/bin/socktap /usr/sbin/gpsd /usr/bin/gpspipe /usr/sbin/iw"
DEF_SAY="socktap and gpsd in place"
# the qcow2 only, it boots systemd: the gpsd of the package, started by its
# socket on 2947, masked; the demo starts its own on the fixes of the map
DEF_MASK="gpsd.socket gpsd.service"
