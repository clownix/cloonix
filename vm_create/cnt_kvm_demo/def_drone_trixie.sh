#!/bin/bash
# def_drone_trixie.sh - drone_trixie, read by cnt_drone_trixie.sh and
# kvm_drone_trixie.sh: arducopter, the copter of ArduPilot in sitl, and
# pymavlink for a ground station. ArduPilot is not in trixie:
# ardupilot_build.sh compiles it in a build root of the same mirror, from
# the ardupilot tree get_sources.sh fills (demo_deb).
DEF_NAME="drone_trixie"
DEF_DEB="ardupilot ardupilot.tar.gz"
DEF_LIST="iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,"
DEF_LIST+="tcpdump,iw,hostapd,wpasupplicant,python3"
DEF_CHECK="/usr/bin/arducopter /usr/share/ardupilot/copter.parm"
DEF_CHECK+=" /usr/lib/python3/dist-packages/pymavlink/mavutil.py"
DEF_CHECK+=" /usr/sbin/hostapd /usr/sbin/wpa_supplicant"
DEF_SAY="arducopter and pymavlink in place"
