#!/bin/bash
# openSUSE Leap qcow2 image, built WITHOUT root privileges.
releasever="16.1"
ROOTDIR="/var/lib/cloonix/bulk/raw_leap_dir"
DISK="/var/lib/cloonix/bulk/leap_disk.img"
QCOW2="/var/lib/cloonix/bulk/leap.qcow2"
PKGCACHE="/tmp/leap-kvm-pkgs"
SUSE_OSS="http://127.0.0.1/leap/${releasever}/repo/oss"
CNT_OSS="http://10.117.0.1/leap/${releasever}/repo/oss"
. "$(dirname "$0")/disk_common.sh"
disk_begin ${SUSE_OSS}/ dnf rpm
# The host dnf unpacks the bootstrap; leap has no dnf, zypper does the rest.
REPO_ARGS="--repofrompath=oss,${SUSE_OSS} --repo=oss"
DNF_COMMON="--releasever=${releasever} --nogpgcheck --setopt=sslverify=0"
DNF_COMMON+=" --setopt=tsflags=nocontexts --setopt=install_weak_deps=False"
ZYP_IN="install --no-recommends --auto-agree-with-licenses"
. "$(dirname "$0")/rpm_common.sh"
REPO_LOCAL=("oss|openSUSE Leap ${releasever} OSS|${SUSE_OSS}")
if [ "${KEEP_TREE}" = "1" ] && [ -x ${WK}/usr/bin/bash ]; then
echo "KEEP_TREE=1: skipping STEP 1 and STEP 2 (tree already built)"
mkdir -p ${WK}/{dev,proc,sys,tmp}
for d in sys proc; do
  mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
done
rpm_dev_mount ${WK}
else
# STEP 1: bootstrap a minimal tree, same proven sequence as cnt_rocky.sh
mkdir -p ${WK}/{dev,proc,sys}
for d in sys proc; do
  mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
done
rpm_dev_mount ${WK}
rm -rf "${PKGCACHE}"; mkdir "${PKGCACHE}" || exit 1
# Leap-release named: the product otherwise resolves to Leap_immutable-release
dnf ${DNF_COMMON} --installroot=${WK} ${REPO_ARGS} \
    --downloadonly --downloaddir="${PKGCACHE}" \
    -y install filesystem aaa_base rpm zypper Leap-release
if ls "${PKGCACHE}"/Leap_immutable-release-*.rpm >/dev/null 2>&1; then
  echo "ERROR: the bootstrap resolved to Leap_immutable-release, not Leap-release"
  exit 1
fi
RPM_BOOT=(rpm --root=${WK} --noscripts --nodeps --replacepkgs --excludepath=/dev)
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/aaa_base-*.rpm 2>/dev/null || \
  "${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/filesystem-*.rpm
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/*.rpm
if [ ! -x ${WK}/usr/bin/rpm ] || [ ! -x ${WK}/usr/bin/bash ]; then
  echo "ERROR: bootstrap failed"; exit 1
fi
# zypper reads the copy in /etc/zypp/repos.d.
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}"
cp -f /etc/resolv.conf ${WK}/etc/resolv.conf
[ -s ${WK}/etc/passwd ] || echo 'root:x:0:0:root:/root:/bin/bash' > ${WK}/etc/passwd
[ -s ${WK}/etc/group ]  || echo 'root:x:0:' > ${WK}/etc/group
${CHROOT} ${WK} sh -c "${CPATH}; command -v ldconfig >/dev/null 2>&1 && ldconfig || /sbin/ldconfig" || \
  echo "WARNING: ldconfig failed in the new root"
mkdir -p ${WK}/tmp
cp -f "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/aaa_base-*.rpm ${WK}/tmp/ || \
  echo "WARNING: the filesystem packages could not be copied into the new root"
${CHROOT} ${WK} rpm -Uvh --replacepkgs --nodeps --excludepath=/dev \
       /tmp/filesystem-*.rpm /tmp/aaa_base-*.rpm || \
  echo "WARNING: the filesystem packages could not be installed again from inside the new root"
rm -f ${WK}/tmp/filesystem-*.rpm ${WK}/tmp/aaa_base-*.rpm
# Re-run ldconfig: the bootstrap ran no scriptlet, a soname link only
# ldconfig makes resolves once /etc/ld.so.cache is populated.
${CHROOT} ${WK} sh -c "${CPATH}; ldconfig" || \
  echo "WARNING: ldconfig failed in the new root"
# STEP 2: install the VM package set (kernel, grub modules, tools)
list_pkt="kernel-default grub2 grub2-i386-pc openssh "
list_pkt+="iputils NetworkManager sudo kbd vim net-tools "
list_pkt+="dracut qemu-guest-agent shadow e2fsprogs"
zypp_run "${WK}" refresh
zypp_run "${WK}" ${ZYP_IN} ca-certificates || \
  echo "WARNING: ca-certificates could not be installed"
${CHROOT} ${WK} sh -c "${CPATH}; if command -v update-ca-certificates >/dev/null 2>&1; then update-ca-certificates; fi" || \
  echo "WARNING: update-ca-certificates failed in the new root"
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}"
rpm_check_repos_local "${WK}" || exit 1
zypp_run "${WK}" ${ZYP_IN} ${list_pkt}
fi
vmlinuz=$(cd ${WK}/boot && ls vmlinuz-* 2>/dev/null | tail -1)
[ -n "${vmlinuz}" ] || { echo "ERROR: no kernel in /boot"; exit 1; }
version=${vmlinuz#vmlinuz-}
echo "kernel version: ${version}"
DRV="virtio_scsi virtio_blk virtio_console virtio_net virtio_pci"
${CHROOT} ${WK} sh -c "${CPATH}; dracut --no-hostonly --add-drivers \"${DRV}\" \
       --force /boot/initramfs-${version}.img ${version}"
[ -s ${WK}/boot/initramfs-${version}.img ] || { echo "ERROR: dracut produced no initramfs"; exit 1; }
FSUUID=$(cat /proc/sys/kernel/random/uuid)
echo "rootfs UUID: ${FSUUID}"
KERN="rw noquiet console=ttyS0 console=tty1 earlyprintk=serial net.ifnames=0"
KERN+=" selinux=0"
mkdir -p ${WK}/boot/grub2
cat > ${WK}/boot/grub2/grub.cfg << EOF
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
menuentry 'openSUSE Leap ${releasever}' {
    linux /boot/vmlinuz-${version} root=UUID=${FSUUID} ${KERN}
    initrd /boot/initramfs-${version}.img
}
EOF
printf "GRUB_CMDLINE_LINUX_DEFAULT=\"%s\"\n" "${KERN}" > ${WK}/etc/default/grub
GDIR=${WK}/boot/grub2/i386-pc
mkdir -p ${GDIR}
# grub2-bios-setup needs boot.img and diskboot.img alongside core.img.
GRUB_SRC=""
for d in /usr/share/grub2/i386-pc /usr/lib/grub2/i386-pc \
         /usr/lib/grub/i386-pc /usr/share/grub/i386-pc; do
  if [ -f ${WK}${d}/boot.img ]; then GRUB_SRC=${d}; break; fi
done
[ -n "${GRUB_SRC}" ] || \
  { echo "ERROR: grub i386-pc module dir with boot.img not found in the rootfs"
    echo "       looked under /usr/share/grub2, /usr/lib/grub2, /usr/lib/grub"
    exit 1; }
echo "grub module dir: ${GRUB_SRC}"
cp -f ${WK}${GRUB_SRC}/*.img ${GDIR}/ 2>/dev/null || true
cp -f ${WK}${GRUB_SRC}/*.mod ${GDIR}/ 2>/dev/null || true
${CHROOT} ${WK} sh -c "${CPATH}; grub2-mkimage -O i386-pc \
    -p '(hd0,gpt2)/boot/grub2' -o /boot/grub2/i386-pc/core.img \
    biosdisk part_gpt ext2 search search_fs_uuid normal linux echo \
    configfile boot minicmd"
CORE=${GDIR}/core.img
[ -s ${CORE} ] || { echo "ERROR: grub2-mkimage produced nothing"; exit 1; }
CORE_SIZE=$(stat -c %s ${CORE})
echo "core.img: ${CORE_SIZE} bytes (limit ${CORE_MAX})"
[ ${CORE_SIZE} -le ${CORE_MAX} ] || \
  { echo "ERROR: core.img exceeds the BIOS boot partition"; exit 1; }
for f in boot.img diskboot.img; do
  [ -s ${GDIR}/${f} ] || { echo "ERROR: ${GDIR}/${f} missing"; exit 1; }
done
# STEP 7: fstab and root password Force virtio_console to load in the booted
# system.
mkdir -p ${WK}/etc/modules-load.d
cat > ${WK}/etc/modules-load.d/virtio.conf << EOF
virtio_console
virtio_scsi
virtio_pci
virtio_net
EOF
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
  chmod 000 ${WK}/etc/shadow
fi
${CHROOT} ${WK} sh -c "${CPATH}; if command -v systemd-sysusers >/dev/null 2>&1; then systemd-sysusers; fi" || \
  echo "WARNING: systemd-sysusers failed in the new root"
mkdir -p ${WK}/etc/sysconfig
cat > ${WK}/etc/sysconfig/qemu-ga << 'EOF'
FILTER_RPC_ARGS="--allow-rpcs=guest-exec,guest-exec-status,guest-file-open,guest-file-close,guest-file-read,guest-file-write,guest-sync,guest-sync-delimited,guest-ping,guest-info,guest-shutdown"
EOF
# Enable the services cloonix needs.
QGA_WANTS=$(ls -d ${WK}/etc/systemd/system/dev-virtio*org.qemu.guest_agent.0.device.wants 2>/dev/null | head -1)
if [ -n "${QGA_WANTS}" ] && [ -e "${QGA_WANTS}/qemu-guest-agent.service" ]; then
  echo "qemu-guest-agent: device-activated wiring present"
elif [ -f ${WK}/usr/lib/systemd/system/qemu-guest-agent.service ]; then
  echo "qemu-guest-agent: device wiring absent, creating it"
  QGA_DIR="${WK}/etc/systemd/system/dev-virtio\\x2dports-org.qemu.guest_agent.0.device.wants"
  mkdir -p "${QGA_DIR}"
  ln -sf /usr/lib/systemd/system/qemu-guest-agent.service \
         "${QGA_DIR}/qemu-guest-agent.service"
else
  echo "WARNING: qemu-guest-agent.service not found, cloonix will not reach the guest"
fi
WANTS=${WK}/etc/systemd/system/multi-user.target.wants
mkdir -p ${WANTS}
for svc in sshd NetworkManager; do
  if [ -f ${WK}/usr/lib/systemd/system/${svc}.service ]; then
    ln -sf /usr/lib/systemd/system/${svc}.service ${WANTS}/${svc}.service
    echo "enabled: ${svc}.service"
  else
    echo "WARNING: ${svc}.service not found, not enabled"
  fi
done
# Mask the *-wait-online units.
for u in NetworkManager-wait-online systemd-networkd-wait-online \
         systemd-networkd-wait-online@; do
  for d in usr/lib lib; do
    if [ -f ${WK}/${d}/systemd/system/${u}.service ]; then
      ln -sf /dev/null ${WK}/etc/systemd/system/${u}.service
      echo "masked: ${u}.service"
    fi
  done
done
mkdir -p ${WK}/etc/systemd/system/getty.target.wants
if [ -f ${WK}/usr/lib/systemd/system/serial-getty@.service ]; then
  ln -sf /usr/lib/systemd/system/serial-getty@.service \
         ${WK}/etc/systemd/system/getty.target.wants/serial-getty@ttyS0.service
fi
# Point the VM at the mirror address reachable from inside cloonix.
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}"
sed -i -e "s|${SUSE_OSS}|${CNT_OSS}|" ${WK}/etc/yum.repos.d/cloonix-local.repo \
       ${WK}/etc/zypp/repos.d/cloonix-local.repo
rpm_check_repos_local "${WK}" || exit 1
# STEP 8: detach pseudo filesystems BEFORE mkfs, otherwise mkfs.ext4 -d would
# try to copy the host's /dev, /proc and /sys into the image.
rpm_dev_umount ${WK}
for d in dev proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/* ${WK}/proc/* ${WK}/sys/* 2>/dev/null || true
# keep the mountpoints themselves so step 10b can remount over them
mkdir -p ${WK}/dev ${WK}/proc ${WK}/sys ${WK}/tmp
rpm_one_db ${WK}
rm -rf ${WK:?}/var/cache/dnf/* ${WK}/var/cache/zypp/*
BIOS_SETUP="grub2-bios-setup"
disk_end
