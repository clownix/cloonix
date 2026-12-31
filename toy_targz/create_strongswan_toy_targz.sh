#!/bin/bash
# cloonix-strongswan-toy.tar.xz: the toy without kvm, strongswan_trixie merged
# into its root, with libreswan_trixie for the Libreswan end of
# security/ipsec.py, that demo and the examples of the strongSwan
# documentation of strongswan_demo/.
NAME="strongswan"
IMAGE="strongswan_trixie libreswan_trixie"
KEEP="security/ipsec.py"
. "$(dirname "$0")/lib/special_toy.sh"
