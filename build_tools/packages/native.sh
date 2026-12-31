#!/bin/bash
# native.sh <dest>: cloonix compiled with the libraries of this distro and
# put in dest, as its package holds it. Nothing imported. The recipes of this
# directory all call it.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "${HERE}/../.." && pwd)
DEST=$1
[ -n "${DEST}" ] || { sed -n '2,5p' "$0"; exit 1; }
LIBEXEC=${DEST}/usr/libexec/cloonix
SHARE=${DEST}/usr/share/cloonix
${ROOT}/build_tools/build_cloonfs ${ROOT}
mkdir -p ${LIBEXEC}/setup ${SHARE}/cert \
         ${DEST}/usr/bin ${DEST}/etc/cloonix ${DEST}/var/lib/cloonix/bulk
${ROOT}/build_tools/layout_cloonfs ${ROOT} ${LIBEXEC}
mv ${LIBEXEC}/cloonfs/share/cloonix/demos ${SHARE}/demos
rm -r ${LIBEXEC}/cloonfs/share
mkdir -p ${SHARE}/pcap
mv ${LIBEXEC}/cloonfs/etc/cloonix.cfg ${DEST}/etc/cloonix/cloonix.cfg
ln -s /etc/cloonix/cloonix.cfg ${LIBEXEC}/cloonfs/etc/cloonix.cfg
ln -s ../libexec/cloonix/cloonfs/bin/cloonix ${DEST}/usr/bin/cloonix
install -Dm644 ${HERE}/cloonix.1 ${DEST}/usr/share/man/man1/cloonix.1
install -Dm644 ${HERE}/cloonix.desktop ${DEST}/usr/share/applications/cloonix.desktop
install -Dm644 ${ROOT}/httpdoc/img/cloonix128.png \
        ${DEST}/usr/share/icons/hicolor/128x128/apps/cloonix.png
cp ${HERE}/pre.sh ${HERE}/post.sh ${HERE}/remove.sh ${LIBEXEC}/setup
find ${DEST} -name __pycache__ -prune -exec rm -rf {} +
chmod -R u+rwX,go+rX,go-w ${DEST}
chmod 644 ${DEST}/etc/cloonix/cloonix.cfg
chmod 1777 ${DEST}/var/lib/cloonix ${SHARE}/demos ${SHARE}/pcap
chmod 777 ${DEST}/var/lib/cloonix/bulk
# the only setuid program of cloonix
chmod 4755 ${LIBEXEC}/cloonfs/bin/cloonix-suid-power
