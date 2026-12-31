#!/bin/bash
# raw_to_qcow2.sh <raw image> <new qcow2>: by the cloonix-kvm of this machine,
# by qemu-img where no cloonix is installed. With no argument: is one here?
KVM=/usr/libexec/cloonix/cloonfs/bin/cloonix-kvm
if [ -x ${KVM} ]; then
  [ $# -eq 0 ] || exec ${KVM} copy "$1" "$2"
elif command -v qemu-img >/dev/null 2>&1; then
  [ $# -eq 0 ] || exec qemu-img convert -O qcow2 -S 4k "$1" "$2"
else
  echo "ERROR: cloonix (its bundle) or qemu-img required to write a qcow2"
  exit 1
fi
