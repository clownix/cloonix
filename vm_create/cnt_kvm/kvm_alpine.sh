#!/bin/bash
# Alpine Linux qcow2 image, built WITHOUT root privileges.
DISTRO="alpine"
ROOTDIR="/var/lib/cloonix/bulk/raw_alpine_dir"
DISK="/var/lib/cloonix/bulk/alpine_disk.img"
QCOW2="/var/lib/cloonix/bulk/alpine.qcow2"
REPO="http://127.0.0.1/alpine"
CNTREPO="http://10.117.0.1/alpine"
ARCH="x86_64"
MINIROOT_URL="${REPO}/releases/${ARCH}/alpine-minirootfs-latest-${ARCH}.tar.gz"
# Disk geometry.
. "$(dirname "$0")/disk_common.sh"
disk_begin "${REPO}/main/${ARCH}/ ${MINIROOT_URL}" tar
# STEP 1: unpack the minirootfs.
if [ "${KEEP_TREE}" = "1" ] && { [ -x ${WK}/sbin/apk ] || [ -x ${WK}/usr/bin/apk ]; }; then
echo "KEEP_TREE=1: skipping STEP 1 (tree already built)"
mkdir -p ${WK}/{dev,proc,sys,tmp}
else
mkdir -p ${WK}
# Fetched at each build: a kept copy would outlive an update of the mirror.
MINIROOT=$(mktemp --suffix=.tar.gz)
wget -q -O ${MINIROOT} "${MINIROOT_URL}" || \
  { rm -f ${MINIROOT}; echo "ERROR: could not fetch ${MINIROOT_URL}"; exit 1; }
tar xf ${MINIROOT} -C ${WK} || \
  { rm -f ${MINIROOT}; echo "ERROR: could not unpack ${MINIROOT_URL}"; exit 1; }
rm -f ${MINIROOT}
if [ ! -x ${WK}/sbin/apk ] && [ ! -x ${WK}/usr/bin/apk ]; then
  echo "ERROR: minirootfs did not unpack a usable apk in ${WK}"
  exit 1
fi
fi
mkdir -p ${WK}/{dev,proc,sys,tmp}
for d in dev sys proc; do
  if ! mountpoint -q ${WK}/${d}; then
    mount --rbind /${d} ${WK}/${d} 2>/dev/null || \
      echo "WARNING: could not mount ${WK}/${d}"
  fi
done
# apk appends /<arch> itself: stop at the repo name.
cat > ${WK}/etc/apk/repositories << EOF
${REPO}/main
${REPO}/community
EOF
cp -f /etc/resolv.conf ${WK}/etc/resolv.conf 2>/dev/null || true
if [ "${KEEP_TREE}" = "1" ] && { [ -x ${WK}/usr/sbin/grub-bios-setup ] || [ -x ${WK}/usr/lib/grub/i386-pc/grub-bios-setup ]; }; then
echo "KEEP_TREE=1: skipping STEP 2 (packages already installed)"
else
APK="apk --allow-untrusted"
${CHROOT} ${WK} sh -c "${CPATH}; ${APK} update"
# grub + grub-bios provide grub-mkimage and the i386-pc modules.
for p in musl musl-utils musl-locales tzdata linux-virt mkinitfs \
         grub grub-bios qemu-guest-agent openrc alpine-base kbd \
         kbd-bkeymaps dhcpcd openssh vim strace tcpdump iproute2 \
         net-tools e2fsprogs; do
  ${CHROOT} ${WK} sh -c "${CPATH}; ${APK} --no-cache add ${p}" || \
    echo "WARNING: apk add ${p} failed"
done
fi
# Sanity: the tools the rest of the script needs must be present.
for f in grub-mkimage; do
  ${CHROOT} ${WK} sh -c "${CPATH} command -v $f >/dev/null 2>&1" || \
    { echo "ERROR: $f missing from the rootfs (grub package)"; exit 1; }
done
[ -d ${WK}/usr/lib/grub/i386-pc ] || \
  { echo "ERROR: /usr/lib/grub/i386-pc missing (grub-bios package)"; exit 1; }
# grub-bios-setup may be on PATH or only inside the module directory,
# depending on how the distro splits the grub packages.
if ${CHROOT} ${WK} sh -c "${CPATH} command -v grub-bios-setup >/dev/null 2>&1"; then
  BIOS_SETUP="grub-bios-setup"
elif [ -x ${WK}/usr/lib/grub/i386-pc/grub-bios-setup ]; then
  BIOS_SETUP="/usr/lib/grub/i386-pc/grub-bios-setup"
else
  echo "ERROR: grub-bios-setup not found, neither on PATH nor in"
  echo "       /usr/lib/grub/i386-pc/"
  exit 1
fi
echo "using bios-setup: ${BIOS_SETUP}"
mkdir -p ${WK}/etc/mkinitfs/modules.d
cat > ${WK}/etc/mkinitfs/modules.d/scsi << EOF
kernel/drivers/block/virtio*
kernel/drivers/virtio/virtio*
kernel/drivers/scsi/virtio*
kernel/drivers/net/virtio*
kernel/drivers/char/virtio*
EOF
cat >> ${WK}/etc/modules << EOF
virtio_console
virtio_scsi
virtio_pci
fuse
vhost-net
EOF
vmlinuz=$(cd ${WK}/boot && ls vmlinuz-* 2>/dev/null | tail -1)
[ -n "${vmlinuz}" ] || { echo "ERROR: no kernel in /boot (linux-virt)"; exit 1; }
# mkinitfs wants the version of /lib/modules, vmlinuz-<flavour> names none;
# its output is initramfs-<flavour>.
version=$(ls ${WK}/lib/modules)
[ "$(echo "${version}" | wc -w)" = "1" ] || { echo "ERROR: one kernel expected in /lib/modules, found: ${version:-none}"; exit 1; }
echo "kernel version: ${version}"
${CHROOT} ${WK} sh -c "${CPATH}; mkinitfs ${version}" || echo "WARNING: mkinitfs ${version} failed"
INITRD=$(cd ${WK}/boot && ls initramfs-* 2>/dev/null | tail -1)
[ -n "${INITRD}" ] || { echo "ERROR: no initramfs in /boot"; exit 1; }
echo "initramfs: ${INITRD}"
# STEP 4: filesystem UUID, chosen up front so grub.cfg and fstab can reference
# it before the filesystem exists.
FSUUID=$(cat /proc/sys/kernel/random/uuid)
echo "rootfs UUID: ${FSUUID}"
KERN="rw noquiet console=ttyS0 console=tty1 earlyprintk=serial net.ifnames=0"
# Alpine's initramfs needs modules= and root= on the kernel line.
KERN+=" modules=sd-mod,usb-storage,ext4,virtio_scsi,virtio_pci,virtio_blk"
KERN+=" rootfstype=ext4"
mkdir -p ${WK}/boot/grub
# root= is a UUID again.
cat > ${WK}/boot/grub/grub.cfg << EOF
insmod keystatus
if keystatus --shift; then
  set timeout=-1
else
  set timeout=0
fi
set default=0
insmod part_gpt
insmod ext2
insmod search_fs_uuid
insmod linux
search --no-floppy --fs-uuid --set=root ${FSUUID}
menuentry 'Alpine Linux' {
    linux /boot/${vmlinuz} root=UUID=${FSUUID} ${KERN}
    initrd /boot/${INITRD}
}
EOF
mkdir -p ${WK}/etc/default
printf "GRUB_CMDLINE_LINUX_DEFAULT=\"%s\"\n" "${KERN}" > ${WK}/etc/default/grub
# STEP 6: GRUB core image.
GDIR=${WK}/boot/grub/i386-pc
mkdir -p ${GDIR}
cp -f ${WK}/usr/lib/grub/i386-pc/*.img ${GDIR}/ 2>/dev/null || true
cp -f ${WK}/usr/lib/grub/i386-pc/*.mod ${GDIR}/ 2>/dev/null || true
${CHROOT} ${WK} sh -c "${CPATH} grub-mkimage -O i386-pc \
    -p '(hd0,gpt2)/boot/grub' -o /boot/grub/i386-pc/core.img \
    biosdisk part_gpt ext2 search search_fs_uuid normal linux echo \
    configfile boot minicmd"
CORE=${GDIR}/core.img
[ -s ${CORE} ] || { echo "ERROR: grub-mkimage produced nothing"; exit 1; }
CORE_SIZE=$(stat -c %s ${CORE})
echo "core.img: ${CORE_SIZE} bytes (limit ${CORE_MAX})"
[ ${CORE_SIZE} -le ${CORE_MAX} ] || \
  { echo "ERROR: core.img exceeds the BIOS boot partition"; exit 1; }
for f in boot.img diskboot.img; do
  [ -s ${GDIR}/${f} ] || { echo "ERROR: ${GDIR}/${f} missing"; exit 1; }
done
# STEP 7: fstab, root password, keymap.
cat > ${WK}/etc/fstab << EOF
UUID=${FSUUID}  /            ext4     defaults                      0 0
proc            /proc        proc     nosuid,noexec,nodev           0 0
sysfs           /sys         sysfs    nosuid,noexec,nodev           0 0
devpts          /dev/pts     devpts   nosuid,noexec,gid=5,mode=620  0 0
tmpfs           /run         tmpfs    defaults                      0 0
devtmpfs        /dev         devtmpfs mode=0755,nosuid              0 0
EOF
HASH=$(openssl passwd -6 root)
if [ -f ${WK}/etc/shadow ] && grep -q '^root:' ${WK}/etc/shadow; then
  sed -i "s|^root:[^:]*:|root:${HASH}:|" ${WK}/etc/shadow
else
  echo "root:${HASH}:20000:0:99999:7:::" > ${WK}/etc/shadow
  chmod 640 ${WK}/etc/shadow
fi
echo "alpine" > ${WK}/etc/hostname
for i in mount-ro killprocs savecache; do
  ${CHROOT} ${WK} sh -c "${CPATH}; rc-update add ${i} shutdown" || \
    echo "WARNING: rc-update add ${i} shutdown failed"
done
# "networking" is deliberately NOT in this list; "loopback" is: without it
# lo stays down, and 127.0.0.1 is unreachable in the guest.
for i in hwclock modules sysctl hostname bootmisc syslog loopback; do
  ${CHROOT} ${WK} sh -c "${CPATH}; rc-update add ${i} boot" || \
    echo "WARNING: rc-update add ${i} boot failed"
done
for i in devfs dmesg mdev hwdrivers cgroups; do
  ${CHROOT} ${WK} sh -c "${CPATH}; rc-update add ${i} sysinit" || \
    echo "WARNING: rc-update add ${i} sysinit failed"
done
# qemu-guest-agent exits if its port node is not there yet: wait for it.
if [ -f ${WK}/etc/init.d/qemu-guest-agent ]; then
  if ! grep -q '^depend()' ${WK}/etc/init.d/qemu-guest-agent; then
    cat >> ${WK}/etc/init.d/qemu-guest-agent << 'EOF'

depend() {
	need dev
	after modules hwdrivers
}
EOF
  fi
fi
${CHROOT} ${WK} sh -c "${CPATH}; rc-update add qemu-guest-agent default" || \
  echo "WARNING: rc-update add qemu-guest-agent default failed"
${CHROOT} ${WK} sh -c "${CPATH}; rc-update add sshd default" || \
  echo "WARNING: sshd could not be added to the default runlevel"
# Confirm the agent really is in a runlevel: without it cloonix cannot reach
# the guest at all.
QGA_RL=$(cd ${WK}/etc/runlevels 2>/dev/null && ls */qemu-guest-agent 2>/dev/null | cut -d/ -f1 | head -1)
if [ -n "${QGA_RL}" ]; then
  echo "qemu-guest-agent: enabled in runlevel ${QGA_RL}"
  [ "${QGA_RL}" = "sysinit" ] && \
    echo "  WARNING: sysinit runs before the virtio port node exists"
else
  echo "WARNING: qemu-guest-agent is in no runlevel, cloonix will not reach the guest"
fi
if [ -f ${WK}/etc/inittab ]; then
  grep -q '^ttyS0:' ${WK}/etc/inittab || \
    echo 'ttyS0::respawn:/sbin/getty -L 115200 ttyS0 vt100' >> ${WK}/etc/inittab
fi
${CHROOT} ${WK} sh -c "${CPATH}; setup-keymap fr fr" 2>/dev/null || \
  echo "note: setup-keymap skipped"
# Point the image at the mirror address reachable from inside cloonix.
cat > ${WK}/etc/apk/repositories << EOF
${CNTREPO}/main
${CNTREPO}/community
EOF
# STEP 9: detach pseudo filesystems BEFORE mkfs, otherwise mkfs.ext4 -d would
# copy the host's /dev, /proc and /sys into the image.
for d in dev proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/* ${WK}/proc/* ${WK}/sys/* 2>/dev/null || true
mkdir -p ${WK}/dev ${WK}/proc ${WK}/sys ${WK}/tmp
rm -rf ${WK}/var/cache/apk/* 2>/dev/null || true
disk_end
