#!/bin/bash
# Debian trixie qcow2 image, built WITHOUT root privileges.
DISTRO="trixie"
TITLE="Debian GNU/Linux"
COMPONENTS="main"
KERNEL="linux-image-amd64"
MORE="isc-dhcp-client"
SECURITY="-security"
. "$(dirname "$0")/deb_common.sh"
