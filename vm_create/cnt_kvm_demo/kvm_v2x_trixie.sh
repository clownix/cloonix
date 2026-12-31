#!/bin/bash
# v2x_trixie.qcow2: trixie.qcow2 with what def_v2x_trixie.sh names, for the
# kvm twins of the cars (demos/wifi/kvm_v2x.py, kvm_denm.py).
. "$(dirname "$0")/def_v2x_trixie.sh"
. "$(dirname "$0")/kvm_demo_common.sh"
demo_kvm
