#!/bin/bash
# python_trixie.qcow2: trixie.qcow2 plus python3, for a guest that runs the
# cloonix client itself (demos/cloonix/realnet).
DISTRO="trixie"
VMNAME="pod"
SRC="trixie.qcow2"
BULK="/var/lib/cloonix/bulk"
QCOW2="python_${DISTRO}.qcow2"
REPO="http://10.117.0.1/${DISTRO}"
APT="DEBIAN_FRONTEND=noninteractive DEBCONF_NONINTERACTIVE_SEEN=true \
     apt-get -o Dpkg::Options::=--force-confdef \
     -o Acquire::Check-Valid-Until=false \
     --allow-unauthenticated --assume-yes"
. "$(dirname "$0")/../cnt_kvm/desk_common.sh"
desk_start
desk_ssh "the mirror could not be made the apt source" "cat > /etc/apt/sources.list << EOF
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO} main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO}-updates main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${REPO}-security ${DISTRO}-security main contrib non-free non-free-firmware
EOF"
desk_ssh "apt update failed" "${APT} update"
desk_ssh "python3 could not be installed" "${APT} install --no-install-recommends python3"
desk_ssh "no python3 in the guest" "python3 --version"
desk_ssh "/etc/resolv.conf could not be removed" "rm -f /etc/resolv.conf"
desk_stop
