#!/bin/bash
# get_srlinux.sh - Nokia SR Linux as an image for add cnt. Its image is public,
# free, with no account and no licence: without one a router carries 1000
# packets a second and starts again every week.
#
# ./get_srlinux.sh             the version the lab was written for
# ./get_srlinux.sh 26.7.2      another one
#
# add cnt srl1 eth=3 srlinux: eth0 is ethernet-1/1, eth1 is ethernet-1/2...
VERSION=${1:-25.10.1}
cd "$(dirname "$0")" || exit 1
if ! grep -qw ssse3 /proc/cpuinfo; then
  echo "ERROR: SR Linux needs a cpu with ssse3; in a virtual machine, give it"
  echo "       the cpu of the host"
  exit 1
fi
cloonix get --again "docker:ghcr.io/nokia/srlinux:${VERSION}" name=srlinux \
            start=./srlinux_start.sh || exit 1
echo "about 2 GB of memory a router; a lab with it:"
echo "$(pwd)/lab_srlinux.py nemo"
