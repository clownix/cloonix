#!/bin/bash
# kvm_demo_common.sh - sourced by the kvm_<name>.sh of a definition,
# def_<name>.sh read first: the qcow2 twin of its container. trixie.qcow2
# booted in the net bake (desk_common.sh), the packages of the definition
# from the mirror, its .deb built as for the container (demo_deb) copied in
# and installed, the files it must hold checked, the units of DEF_MASK
# masked; <name>.qcow2 put in place in one rename at the end.
. "$(dirname "$0")/demo_common.sh"
VMNAME="pod"
SRC="trixie.qcow2"
BULK="/var/lib/cloonix/bulk"
QCOW2="${DEF_NAME}.qcow2"
GUEST_REPO="http://10.117.0.1/trixie"
APT="DEBIAN_FRONTEND=noninteractive DEBCONF_NONINTERACTIVE_SEEN=true \
     apt-get -o Dpkg::Options::=--force-confdef \
     -o Acquire::Check-Valid-Until=false \
     --allow-unauthenticated --assume-yes"
. "$(dirname "$0")/../cnt_kvm/desk_common.sh"

demo_kvm()
{
local f p=${DEF_DEB%% *}
demo_begin kvm_${DEF_NAME}
demo_deb ${DEF_DEB}
trap 'rm -f "${DEB}"' EXIT
desk_start
desk_ssh "the mirror could not be made the apt source" "cat > /etc/apt/sources.list << EOF2
deb [ trusted=yes allow-insecure=yes ] ${GUEST_REPO} trixie main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${GUEST_REPO} trixie-updates main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] ${GUEST_REPO}-security trixie-security main contrib non-free non-free-firmware
EOF2"
desk_ssh "apt update failed" "${APT} update"
desk_ssh "the packages of ${DEF_NAME} could not be installed" \
         "${APT} install --no-install-recommends $(echo ${DEF_LIST} | tr ',' ' ')"
cloonix cli ${NET} scp ${DEB} ${VMNAME}:/tmp/${p}.deb || \
  desk_fatal "${DEB} could not be copied into ${VMNAME}"
rm -f ${DEB}
desk_ssh "the .deb of ${p} could not be installed" \
         "${APT} install --no-install-recommends /tmp/${p}.deb"
desk_ssh "/tmp/${p}.deb could not be removed" "rm -f /tmp/${p}.deb"
for f in ${DEF_CHECK}; do
  desk_ssh "${f} is not in ${VMNAME}" "test -e ${f}"
done
[ -z "${DEF_MASK}" ] || \
  desk_ssh "${DEF_MASK} could not be masked" "systemctl mask --now ${DEF_MASK}"
desk_ssh "/etc/resolv.conf could not be removed" "rm -f /etc/resolv.conf"
echo "  ${QCOW2}: ${DEF_SAY}"
desk_stop
}
