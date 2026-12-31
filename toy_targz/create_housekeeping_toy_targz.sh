#!/bin/bash
# cloonix-housekeeping-toy.tar.xz: the toy without kvm, housekeeping_trixie
# merged into its root, and the demos of housekeeping_demo/: LLDP with
# lldpd, PTP with linuxptp, mDNS and DNS-SD with Avahi.
NAME="housekeeping"
IMAGE="housekeeping_trixie"
KEEP=""
. "$(dirname "$0")/lib/special_toy.sh"
