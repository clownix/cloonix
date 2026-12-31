#!/bin/bash
# Ubuntu qcow2 image, built WITHOUT root privileges.
DISTRO="resolute"
TITLE="Ubuntu"
# Ubuntu splits packages across components; main alone is not enough.
COMPONENTS="main universe multiverse"
KERNEL="linux-generic"
MORE="initramfs-tools"
SECURITY=""
. "$(dirname "$0")/deb_common.sh"
