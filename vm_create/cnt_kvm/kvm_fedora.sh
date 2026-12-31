#!/bin/bash
# Fedora qcow2 image of the release given, built WITHOUT root privileges,
# called by kvm_fedora<release>.sh.
releasever="$1"
case "${releasever}" in
  [1-9][0-9]) : ;;
  *) echo "usage: $0 <fedora release number>, as kvm_fedora45.sh calls it"; exit 1 ;;
esac
ROOTDIR="/var/lib/cloonix/bulk/raw_fedora${releasever}_dir"
DISK="/var/lib/cloonix/bulk/fedora${releasever}_disk.img"
QCOW2="/var/lib/cloonix/bulk/fedora${releasever}.qcow2"
PKGCACHE="/tmp/fedora-kvm-pkgs"
# Local mirror.
MIRROR="http://127.0.0.1/fedora"
CNT_MIRROR="http://10.117.0.1/fedora"
FEDORA_MAIN="${MIRROR}/releases/${releasever}/Everything/x86_64/os"
FEDORA_UPDATES="${MIRROR}/updates/${releasever}/Everything/x86_64"
CNT_MAIN="${CNT_MIRROR}/releases/${releasever}/Everything/x86_64/os"
CNT_UPDATES="${CNT_MIRROR}/updates/${releasever}/Everything/x86_64"
. "$(dirname "$0")/disk_common.sh"
disk_begin ${FEDORA_MAIN}/ dnf rpm
REPO_ARGS="--repofrompath=fedora,${FEDORA_MAIN}"
REPO_ARGS+=" --repofrompath=updates,${FEDORA_UPDATES}"
REPO_ARGS+=" --repo=fedora --repo=updates"
DNF_COMMON="--releasever=${releasever} --nogpgcheck --setopt=sslverify=0"
DNF_COMMON+=" --setopt=tsflags=nocontexts --setopt=install_weak_deps=False"
# The chroot dnf is pinned to the local mirror by id, not by hoping the repo
# files are right.
. "$(dirname "$0")/rpm_common.sh"
REPO_LOCAL=("fedora|Fedora ${releasever} Everything|${FEDORA_MAIN}"
            "updates|Fedora ${releasever} updates|${FEDORA_UPDATES}")
DNF_CHROOT="${DNF_COMMON} $(rpm_dnf_repo_args fedora updates)"
if [ "${KEEP_TREE}" = "1" ] && [ -x ${WK}/usr/bin/bash ]; then
echo "KEEP_TREE=1: skipping STEP 1 and STEP 2 (tree already built)"
mkdir -p ${WK}/{dev,proc,sys,tmp}
for d in dev sys proc; do
  mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
done
else
# STEP 1: bootstrap a minimal tree, same proven sequence as cnt_rocky.sh
mkdir -p ${WK}/{dev,proc,sys}
for d in dev sys proc; do
  mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
done
rm -rf "${PKGCACHE}"; mkdir "${PKGCACHE}" || exit 1
dnf ${DNF_COMMON} --installroot=${WK} ${REPO_ARGS} \
    --downloadonly --downloaddir="${PKGCACHE}" \
    -y install filesystem setup rpm dnf fedora-gpg-keys
# Fedora 42+ rpm 6 uses a sqlite rpmdb; the host rpm 4.x must be told so.
RPM_BOOT=(rpm --root=${WK} --noscripts --nodeps --replacepkgs --excludepath=/dev
          --define '_db_backend sqlite')
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/setup-*.rpm
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/*.rpm
if [ ! -x ${WK}/usr/bin/rpm ] || [ ! -x ${WK}/usr/bin/bash ]; then
  echo "ERROR: bootstrap failed"; exit 1
fi
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
cp -f /etc/resolv.conf ${WK}/etc/resolv.conf
[ -s ${WK}/etc/passwd ] || echo 'root:x:0:0:root:/root:/bin/bash' > ${WK}/etc/passwd
[ -s ${WK}/etc/group ]  || echo 'root:x:0:' > ${WK}/etc/group
${CHROOT} ${WK} sh -c "${CPATH}; command -v ldconfig >/dev/null 2>&1 && ldconfig || /sbin/ldconfig" || \
  echo "WARNING: ldconfig failed in the new root"
# rpm refuses packages of a key it has not imported from Fedora 45 on.
KEY=""
for k in /usr/share/pki/rpm-gpg /etc/pki/rpm-gpg; do
  for n in x86_64 primary; do
    f="${k}/RPM-GPG-KEY-fedora-${releasever}-${n}"
    [ -z "${KEY}" ] && [ -f "${WK}${f}" ] && KEY="${f}"
  done
done
[ -n "${KEY}" ] || { echo "ERROR: no RPM-GPG-KEY-fedora-${releasever} in the new root"; exit 1; }
${CHROOT} ${WK} rpm --import "${KEY}"
echo "imported ${KEY}"
mkdir -p ${WK}/tmp
cp -f "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/setup-*.rpm ${WK}/tmp/ || \
  echo "WARNING: the filesystem packages could not be copied into the new root"
${CHROOT} ${WK} rpm -Uvh --replacepkgs --nodeps --excludepath=/dev \
       /tmp/filesystem-*.rpm /tmp/setup-*.rpm || \
  echo "WARNING: the filesystem packages could not be installed again from inside the new root"
rm -f ${WK}/tmp/filesystem-*.rpm ${WK}/tmp/setup-*.rpm
# STEP 2: install the VM package set (kernel, grub modules, tools)
list_pkt="kernel grub2-pc grub2-tools grub2-pc-modules openssh-server "
list_pkt+="openssh-clients iputils NetworkManager sudo kbd vim net-tools "
list_pkt+="dracut qemu-guest-agent passwd e2fsprogs dhcp-client"
# Re-applied after every transaction: dnf reads its config once at start.
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
${CHROOT} ${WK} dnf ${DNF_CHROOT} clean packages
${CHROOT} ${WK} dnf ${DNF_CHROOT} -y install ca-certificates || \
  echo "WARNING: ca-certificates could not be installed"
${CHROOT} ${WK} sh -c "${CPATH}; if command -v update-ca-certificates >/dev/null 2>&1; then update-ca-certificates; fi" || \
  echo "WARNING: update-ca-certificates failed in the new root"
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
rpm_check_repos_local "${WK}" || exit 1
${CHROOT} ${WK} dnf ${DNF_CHROOT} -y install ${list_pkt}
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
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
# selinux=0 on the kernel line too: built with tsflags=nocontexts, no file has a label.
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
menuentry 'Fedora ${releasever}' {
    linux /boot/vmlinuz-${version} root=UUID=${FSUUID} ${KERN}
    initrd /boot/initramfs-${version}.img
}
EOF
printf "GRUB_CMDLINE_LINUX_DEFAULT=\"%s\"\n" "${KERN}" > ${WK}/etc/default/grub
GDIR=${WK}/boot/grub2/i386-pc
mkdir -p ${GDIR}
# grub2-bios-setup needs boot.img and diskboot.img alongside core.img.
cp -f ${WK}/usr/lib/grub/i386-pc/*.img ${GDIR}/ 2>/dev/null || true
cp -f ${WK}/usr/lib/grub/i386-pc/*.mod ${GDIR}/ 2>/dev/null || true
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
# STEP 7: fstab and root password Force virtio_console to load at boot.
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
# SELinux disabled: enforcing, qemu-ga cannot create and launch a script as root.
mkdir -p ${WK}/etc/sysconfig
cat > ${WK}/etc/sysconfig/selinux << EOF
SELINUX=disabled
SELINUXTYPE=targeted
EOF
cp -f ${WK}/etc/sysconfig/selinux ${WK}/etc/selinux/config 2>/dev/null || true
# qemu-ga blocks the file and exec RPCs by default.
cat > ${WK}/etc/sysconfig/qemu-ga << 'EOF'
# cloonix pushes its agent script into the guest and runs it, which needs
# the file and exec RPCs that qemu-ga filters out by default.
FILTER_RPC_ARGS="guest-file-open,guest-file-close,guest-file-read,guest-file-write,guest-exec-status,guest-exec"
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
         systemd-networkd-wait-online@ wicked-wait-online; do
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
sed -i -e "s|${FEDORA_MAIN}|${CNT_MAIN}|" \
       -e "s|${FEDORA_UPDATES}|${CNT_UPDATES}|" \
       ${WK}/etc/yum.repos.d/cloonix-local.repo
rpm_check_repos_local "${WK}" || exit 1
# STEP 8: detach pseudo filesystems BEFORE mkfs, otherwise mkfs.ext4 -d would
# try to copy the host's /dev, /proc and /sys into the image.
for d in dev proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/* ${WK}/proc/* ${WK}/sys/* 2>/dev/null || true
# keep the mountpoints themselves so step 10b can remount over them
mkdir -p ${WK}/dev ${WK}/proc ${WK}/sys ${WK}/tmp
rm -rf ${WK}/var/cache/dnf/* 2>/dev/null || true
BIOS_SETUP="grub2-bios-setup"
disk_end
