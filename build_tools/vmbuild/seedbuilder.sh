#!/bin/bash
# seedbuilder.sh: seedbuilder_small.qcow2 of bulk, the machine builder.sh
# starts from: the trixie of vm_create/cnt_kvm, under this name.
export IMAGE_NAME=seedbuilder_small
exec "$(dirname "$0")/../../vm_create/cnt_kvm/kvm_trixie.sh"
