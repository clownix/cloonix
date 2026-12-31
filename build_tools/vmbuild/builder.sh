#!/bin/bash
# builder.sh: the machine that compiles, seedbuilder_big.qcow2, made of
# seedbuilder_small.qcow2. All it installs is of the local repo, 10.117.0.1:
# nothing here goes to internet.
set -x
HERE=`pwd`
DISTRO="trixie"
RAW="seedbuilder_small.qcow2"
QCOW2="seedbuilder_big.qcow2"
NET="mito"
NAME="dev"
BULK="/var/lib/cloonix/bulk"
REPO="http://10.117.0.1/${DISTRO}"
if [ ! -e ${BULK}/${RAW} ]; then
  echo "ERROR ${BULK}/${RAW} not found: ./seedbuilder.sh makes it"
  exit 1
fi
# The images of the toys are those of the bulk of this host, the ones the
# demos run, all built again by update_builder_rootfs.sh of
# vm_create/cnt_kvm_demo; a missing one is built by it first.
TREE=$(cd ${HERE}/../.. && pwd)
IMAGES=$(${TREE}/toy_targz/lib/toy_images.sh)
MISS=""
for i in ${IMAGES}; do
  [ -e ${BULK}/${i}.tar.gz ] || MISS="${MISS} ${i}"
done
if [ -n "${MISS}" ]; then
  ${TREE}/vm_create/cnt_kvm_demo/update_builder_rootfs.sh ${MISS} || exit 1
fi
grep -q "^CLOONIX_NET: bake" /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg || \
  echo "WARNING the cloonix installed here is older than this tree: install its bundle, a kvm image of vm_create does not build with this one"
is_started=$(cloonix cli $NET dump pid |grep cloonix_server)
if [ "x$is_started" == "x" ]; then
  printf "\nServer Not started, launching:"
  printf "\ncloonix start $NET:\n"
  cloonix start $NET
else
  cloonix cli $NET del all
fi
echo cp -f ${BULK}/${RAW} ${BULK}/${QCOW2}
cp -f ${BULK}/${RAW} ${BULK}/${QCOW2} || exit 1
sync
PARAMS="ram=8000 cpu=4 eth=1"
cloonix cli ${NET} add kvm ${NAME} ${PARAMS} ${QCOW2} --persistent
sleep 3
cloonix cli ${NET} plug ${NAME} eth0 lan1
tries=0
while ! cloonix cli ${NET} ssh ${NAME} "echo" 2>/dev/null; do
  tries=$((tries+1))
  [ ${tries} -lt 60 ] || { echo "ERROR ${NAME} never answered"; exit 1; }
  echo ${NAME} not ready, waiting 5 sec
  sleep 5
done
cloonix cli ${NET} add nat nat
sleep 5
cloonix cli ${NET} plug nat lan1
cloonix cli ${NET} ssh ${NAME} "cat > /etc/apt/sources.list << EOF
deb ${REPO} ${DISTRO} main contrib non-free non-free-firmware
deb ${REPO} ${DISTRO}-updates main contrib non-free non-free-firmware
deb ${REPO}-security ${DISTRO}-security main contrib non-free non-free-firmware
EOF"
cloonix cli ${NET} ssh ${NAME} "dhcpcd eth0"
cloonix cli ${NET} ssh ${NAME} "DEBIAN_FRONTEND=noninteractive \
                        DEBCONF_NONINTERACTIVE_SEEN=true \
                        apt-get -o Dpkg::Options::=--force-confdef \
                        -o Acquire::Check-Valid-Until=false \
                        --allow-unauthenticated --assume-yes update"
cloonix cli ${NET} ssh ${NAME} "DEBIAN_FRONTEND=noninteractive \
                        DEBCONF_NONINTERACTIVE_SEEN=true \
                        apt-get -o Dpkg::Options::=--force-confdef \
                         -o Acquire::Check-Valid-Until=false \
                         --allow-unauthenticated --assume-yes install \
  build-essential pkg-config git xorriso \
  libssl-dev sudo locales rsyslog \
  util-linux tar unzip zip bzip2 xz-utils curl wget rsync lsof strace gdb \
  python3 arping iproute2 tcpdump iputils-tracepath iperf3" || \
  { echo "ERROR the packages of the build not installed in ${NAME}"; exit 1; }
# The images of the specialised toys into the bulk of the builder.
cloonix cli ${NET} ssh ${NAME} "mkdir -p ${BULK}"
for i in ${IMAGES}; do
  cloonix cli ${NET} scp ${BULK}/${i}.tar.gz ${NAME}:${BULK} || \
    { echo "ERROR ${i}.tar.gz not copied into ${NAME}"; exit 1; }
done
cloonix cli ${NET} ssh ${NAME} "sync"
cloonix cli ${NET} ssh ${NAME} "sync"
# Stopped from the host: poweroff in the guest cannot reach systemd from an
# ssh session of cloonix. The syncs above put seedbuilder_big.qcow2 on disk.
cloonix cli ${NET} del ${NAME}
