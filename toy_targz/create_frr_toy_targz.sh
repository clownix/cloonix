#!/bin/bash
# cloonix-frr-toy.tar.xz: the toy without kvm, frr_trixie merged into its
# root, the frr demos of routing/ and the examples of the FRR User Guide of
# frr_demo/.
NAME="frr"
IMAGE="frr_trixie"
KEEP="routing/frrspider.py routing/frrspider_bgp.py routing/frrmix.py"
# pathd_pcep.py speaks to pola 1.4: an image made before get_sources.sh fetched
# it is told here, in seconds, not by the failed demo of a long run
BULK="/var/lib/cloonix/bulk/${IMAGE}.tar.gz"
if [ -r ${BULK} ] && ! tar -xzOf ${BULK} --wildcards "*/usr/local/bin/pola" \
     2>/dev/null | grep -qa "no-sid-validate"; then
  echo "${BULK} has no pola 1.4: it is older than frr_demo/pathd_pcep.py."
  echo "Make it again and put it in the builder:"
  echo "cd vm_create/cnt_kvm_demo"
  echo "./update_builder_rootfs.sh ${IMAGE}"
  exit 1
fi
. "$(dirname "$0")/lib/special_toy.sh"
