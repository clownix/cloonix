#!/bin/bash
# cloonix-ovs-toy.tar.xz: the toy without kvm, ovs_trixie merged into its
# root, and the tutorials of the Open vSwitch documentation and the chapters
# of the Ryu book of ovs_demo/, os-ken the controller.
NAME="ovs"
IMAGE="ovs_trixie"
KEEP=""
. "$(dirname "$0")/lib/special_toy.sh"
