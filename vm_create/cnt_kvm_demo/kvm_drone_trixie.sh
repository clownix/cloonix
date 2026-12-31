#!/bin/bash
# drone_trixie.qcow2: trixie.qcow2 with what def_drone_trixie.sh names, for
# the kvm twin of the drone (demos/wifi/kvm_drone.py).
. "$(dirname "$0")/def_drone_trixie.sh"
. "$(dirname "$0")/kvm_demo_common.sh"
demo_kvm
