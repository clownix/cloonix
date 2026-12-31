#!/bin/bash
# cloonix-transport-toy.tar.xz: the toy without kvm, transport_trixie merged
# into its root, and the demos of transport_demo/: QUIC and HTTP/3 with
# haproxy, curl and aioquic, Multipath TCP, SCTP, CUBIC and BBR.
NAME="transport"
IMAGE="transport_trixie"
KEEP=""
. "$(dirname "$0")/lib/special_toy.sh"
