#!/bin/bash
# update_builder_rootfs.sh [image ...]: the images the specialised toys merge
# (toy_targz/lib/toy_images.sh), or those named, built again, each put in
# place of its image at its end: trixie by ../cnt_kvm/doitall.sh, the others
# by ./doitall.sh, both followed here. build_tools/vmbuild/builder.sh copies them into the
# builder. Nothing comes from internet: the pinned programs are looked for in
# the local repo, then linked, first and here, where sudo can ask, the builds
# being detached.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
TREE=$(cd "${HERE}/../.." && pwd)
GET=$(cd "${HERE}/../get_distro" && pwd)
TOYS=$("${TREE}/toy_targz/lib/toy_images.sh")
IMAGES=${*:-${TOYS}}
for i in ${IMAGES}; do
  echo "${TOYS}" | grep -qxF "${i}" || { echo "ERROR: ${i} is not an image of a toy: ${TOYS//$'\n'/ }"; exit 1; }
done
"${GET}/get_sources.sh" --here || exit 1
if ! "${GET}/check_www_links.sh" --links > /dev/null 2>&1; then
  sudo "${GET}/check_www_links.sh" --links | grep -v -E '^OK '
  [ "${PIPESTATUS[0]}" = 0 ] || { echo "ERROR: the links of /var/www/html not made"; exit 1; }
fi
RC=0
DEMO=""
for i in ${IMAGES}; do
  if [ "${i}" = "trixie" ]; then
    "${HERE}/../cnt_kvm/doitall.sh" --cnt --wait trixie || RC=1
  else
    # the container alone: a kvm of the same name is of no use to a toy
    DEMO="${DEMO} ${i}.tar.gz"
  fi
done
if [ -n "${DEMO}" ]; then
  "${HERE}/doitall.sh" --wait ${DEMO} || RC=1
fi
for i in ${IMAGES}; do
  [ -e "/var/lib/cloonix/bulk/${i}.tar.gz" ] || { echo "ERROR: no /var/lib/cloonix/bulk/${i}.tar.gz"; RC=1; }
done
if [ "${RC}" = 0 ]; then
  echo "the toy images are in /var/lib/cloonix/bulk, into the builder with:"
  echo "cd ${TREE}/build_tools/vmbuild && ./builder.sh"
fi
exit "${RC}"
