# disk_common.sh - sourced by the kvm_*.sh builders, ROOTDIR, DISK and QCOW2
# said before: what comes before and after the tree of a distro.
DISK_SIZE_G=32
P1_START=2048          # sectors
P1_SECTORS=2048        # 1 MiB BIOS boot partition (ef02)
P2_START=4096          # sectors
SECTOR=512
CORE_MAX=$((P1_SECTORS * SECTOR))
# sbin is not on a normal user's PATH on Debian.
CHROOT=/usr/sbin/chroot
[ -x ${CHROOT} ] || CHROOT=/sbin/chroot
SGDISK=/usr/sbin/sgdisk
[ -x ${SGDISK} ] || SGDISK=$(command -v sgdisk 2>/dev/null)
MKFS=/usr/sbin/mkfs.ext4
[ -x ${MKFS} ] || MKFS=$(command -v mkfs.ext4 2>/dev/null)
CPATH="PATH=/usr/sbin:/usr/bin:/sbin:/bin"
# the arguments of the script, which disk_begin starts again
DISK_ARGS=("$@")

# disk_begin "<url> ..." [tool ...]: the checks, then the script again as the uid 0
# of a namespace of its own; WK its tree, KEEP_TREE=1 that of the run before.
disk_begin()
{
local urls="$1" t d
shift
if [ -z "${CLOONIX_IN_USERNS}" ]; then
  for t in wget unshare openssl truncate dd od flock "$@"; do
    command -v $t >/dev/null 2>&1 || { echo "ERROR: $t required"; exit 1; }
  done
  "$(dirname "$0")/raw_to_qcow2.sh" || exit 1
  for t in "${CHROOT}" "${SGDISK}" "${MKFS}"; do
    [ -n "$t" ] && [ -x "$t" ] || { echo "ERROR: missing $t"; exit 1; }
  done
  ${MKFS} -V 2>&1 | grep -qE 'mke2fs 1\.(4[3-9]|[5-9][0-9])' || \
    echo "WARNING: mkfs.ext4 may be too old for -d (need e2fsprogs >= 1.43)"
  rm -f ${DISK} 2>/dev/null || true
  if [ -e ${ROOTDIR} ]; then
    if [ "${KEEP_TREE}" = "1" ]; then
      echo "KEEP_TREE=1: reusing the existing tree in ${ROOTDIR}"
    else
      echo "removing previous tree ${ROOTDIR}"
      # Built with --map-auto: files are chowned to system accounts that land
      # as high subuids the login user cannot unlink.
      unshare --map-root-user --user --map-auto -- rm -rf ${ROOTDIR} 2>/dev/null || \
        rm -rf ${ROOTDIR} 2>/dev/null || true
      [ -e ${ROOTDIR} ] && { echo "ERROR: could not remove ${ROOTDIR}"; exit 1; }
    fi
  fi
  if [ -e ${QCOW2} ]; then
    echo "note: ${QCOW2} exists and will be replaced when the build succeeds"
  fi
  for t in ${urls}; do
    wget -q --spider --timeout=20 --tries=2 ${t} || \
      { echo "ERROR: ${t} not reachable: vm_create/get_distro mirrors it, its"
        echo "       check_www_links.sh publishes it"
        exit 1; }
  done
  mkdir -p $(dirname ${ROOTDIR}) 2>/dev/null || true
  # These builders must NOT run concurrently.
  LOCKFILE=/var/lib/cloonix/bulk
  mkdir -p ${LOCKFILE} 2>/dev/null; exec 9<${LOCKFILE}
  if ! flock -n 9; then
    echo "ERROR: another cloonix image build is already running."
    echo "       These builders cannot run concurrently - wait for it to"
    echo "       finish (the lock is held on ${LOCKFILE})."
    exit 1
  fi
  export CLOONIX_IN_USERNS=1
  exec unshare --map-root-user --user --map-auto --mount -- "$0" "${DISK_ARGS[@]}"
fi
# uid 0 inside a private user+mount namespace from here on.
set -e
WK="${ROOTDIR}"
for d in tmp/disk.img tmp/grubdir dev proc sys; do
  umount -l ${WK}/${d} 2>/dev/null || true
done
rm -f ${WK}/tmp/disk.img 2>/dev/null || true
rmdir ${WK}/tmp/grubdir 2>/dev/null || true
}

# disk_end: the tree on a disk that boots by BIOS_SETUP, then its qcow2.
# FSUUID, GDIR, version and CORE_SIZE said by the script.
disk_end()
{
local d
rm -f ${DISK}
truncate --size ${DISK_SIZE_G}G ${DISK}
${SGDISK} --clear \
  --new 1:${P1_START}:+1M --typecode=1:ef02 --change-name=1:'BIOS' \
  --new 2:${P2_START}:-0  --typecode=2:8300 --change-name=2:'Linux' ${DISK}
# Filesystem size in 4k blocks: the partition runs from P2_START to the end of
# the disk, less the 1 MiB the GPT backup header needs.
FS_SECTORS=$(( DISK_SIZE_G * 1024 * 1024 * 1024 / SECTOR - P2_START - 2048 ))
FS_BLOCKS=$(( FS_SECTORS * SECTOR / 4096 ))
${MKFS} -F -L cloonix -U ${FSUUID} -b 4096 \
        -O ^orphan_file,^metadata_csum_seed \
        -E offset=$(( P2_START * SECTOR )) \
        -d ${WK} ${DISK} ${FS_BLOCKS}
# STEP 10: the partition table is already written above; the GPT survives the
# mkfs because the filesystem starts at the partition offset.
for d in dev proc sys; do
  mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
done
mkdir -p ${WK}/tmp/grubdir
mount -t tmpfs /tmp ${WK}/tmp/grubdir
cp -f ${GDIR}/*.img ${WK}/tmp/grubdir/
cp -f ${GDIR}/*.mod ${WK}/tmp/grubdir/ 2>/dev/null || true
: > ${WK}/tmp/disk.img
mount --bind ${DISK} ${WK}/tmp/disk.img
set +e
${CHROOT} ${WK} sh -c "${CPATH}; ${BIOS_SETUP} \
    --directory=/tmp/grubdir \
    --device-map=/dev/null \
    --skip-fs-probe \
    /tmp/disk.img"
RC=$?
set -e
umount ${WK}/tmp/disk.img 2>/dev/null || true
rm -f ${WK}/tmp/disk.img
umount ${WK}/tmp/grubdir 2>/dev/null || true
rmdir ${WK}/tmp/grubdir 2>/dev/null || true
for d in dev proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
[ ${RC} -eq 0 ] || { echo "ERROR: ${BIOS_SETUP} failed (rc=${RC})"; exit 1; }
# Sanity: the MBR must carry the 0x55AA signature and the ef02 partition must
# not be empty.
SIG=$(dd if=${DISK} bs=1 skip=510 count=2 status=none | od -An -tx1 | tr -d ' \n')
[ "${SIG}" = "55aa" ] || \
  { echo "ERROR: boot signature missing (got ${SIG})"; exit 1; }
EMB=$(dd if=${DISK} bs=${SECTOR} skip=${P1_START} count=1 status=none | \
      od -An -tx1 | tr -d ' \n' | tr -d '0')
[ -n "${EMB}" ] || \
  { echo "ERROR: BIOS boot partition is empty, embedding did not happen"; exit 1; }
echo "${BIOS_SETUP}: MBR signature ok, core embedded at sector ${P1_START}"
if [ -e ${QCOW2} ]; then mv -f ${QCOW2} ${QCOW2}.prev; fi
"$(dirname "$0")/raw_to_qcow2.sh" ${DISK} ${QCOW2}
rm -f ${DISK}
[ -e ${QCOW2}.prev ] && echo "previous image kept as ${QCOW2}.prev" || true
echo "----------------------------------------------------------------"
echo "qcow2 ready: ${QCOW2}"
echo "rootfs UUID: ${FSUUID}"
echo "kernel     : ${version}"
[ -z "${INITRD}" ] || echo "initramfs  : ${INITRD}"
echo "core.img   : ${CORE_SIZE} bytes"
if [ "${KEEP_TREE}" = "1" ]; then
  echo "build tree kept in ${ROOTDIR} (KEEP_TREE=1)"
else
  rm -rf ${ROOTDIR}
fi
echo "----------------------------------------------------------------"
}
