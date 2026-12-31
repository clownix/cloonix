# deb_common.sh - sourced by kvm_trixie.sh and kvm_resolute.sh, which say
# DISTRO, TITLE, COMPONENTS, KERNEL, MORE (packages the other has not) and
# SECURITY, the address of -security after that of the mirror: their qcow2
# image, built WITHOUT root privileges.
# another name for the same image: seedbuilder.sh of build_tools/vmbuild
IMAGE_NAME="${IMAGE_NAME:-${DISTRO}}"
ROOTDIR="/var/lib/cloonix/bulk/raw_${IMAGE_NAME}_dir"
DISK="/var/lib/cloonix/bulk/${IMAGE_NAME}_disk.img"
QCOW2="/var/lib/cloonix/bulk/${IMAGE_NAME}.qcow2"
# Local mirror used during the build.
REPO="http://127.0.0.1/${DISTRO}"
# Mirror address written into the image, reachable from inside cloonix.
CNTREPO="http://10.117.0.1/${DISTRO}"
MMDEBSTRAP="/usr/bin/mmdebstrap"
. "$(dirname "$0")/disk_common.sh"
disk_begin ${REPO} mmdebstrap
if [ "${KEEP_TREE}" = "1" ] && [ -x ${WK}/usr/bin/bash ]; then
echo "KEEP_TREE=1: skipping STEP 1 (tree already built)"
mkdir -p ${WK}/{dev,proc,sys,tmp}
else
LIST="${KERNEL},grub-common,grub2-common,grub-pc-bin,"
LIST+="openssh-server,openssh-client,vim,zstd,bash-completion,net-tools,"
LIST+="file,qemu-guest-agent,locales,iperf3,htop,strace,console-setup,kbd,"
LIST+="keyboard-configuration,sudo,tcpdump,lsof,pciutils,iproute2,"
LIST+="${MORE},ifupdown,hostapd,wpasupplicant,iw,e2fsprogs"
${MMDEBSTRAP} --variant=important \
      --include="${LIST}" \
      --components="${COMPONENTS}" \
      --aptopt='Acquire::AllowInsecureRepositories "true"' \
      --aptopt='APT::Get::AllowUnauthenticated "true"' \
      --aptopt='Acquire::Check-Valid-Until "false"' \
      ${DISTRO} ${WK} \
      "deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO} ${COMPONENTS}" \
      "deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO}-updates ${COMPONENTS}" \
      "deb [ trusted=yes allow-insecure=yes ] ${REPO}${SECURITY} ${DISTRO}-security ${COMPONENTS}"
if [ ! -x ${WK}/usr/bin/bash ]; then
  echo "ERROR: mmdebstrap did not produce a usable rootfs in ${WK}"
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
# Sanity: the packages the rest of the script depends on must be present.
for f in vim ip tcpdump grub-mkimage; do
  ${CHROOT} ${WK} sh -c "${CPATH} command -v $f >/dev/null 2>&1" || \
    { echo "ERROR: $f missing from the rootfs"
      echo "       grub-mkimage comes from grub-common"
      exit 1; }
done
# The i386-pc module directory must exist, otherwise grub-mkimage has nothing
# to build a core image from.
[ -d ${WK}/usr/lib/grub/i386-pc ] || \
  { echo "ERROR: /usr/lib/grub/i386-pc missing (install grub-pc-bin)"; exit 1; }
# /usr/sbin/grub-bios-setup is a symlink made by grub-pc's postinst, absent here: use the one in /usr/lib/grub/i386-pc.
if ${CHROOT} ${WK} sh -c "${CPATH} command -v grub-bios-setup >/dev/null 2>&1"; then
  BIOS_SETUP="grub-bios-setup"
elif [ -x ${WK}/usr/lib/grub/i386-pc/grub-bios-setup ]; then
  BIOS_SETUP="/usr/lib/grub/i386-pc/grub-bios-setup"
else
  echo "ERROR: grub-bios-setup not found, neither on PATH nor in"
  echo "       /usr/lib/grub/i386-pc/ (is grub-pc-bin installed?)"
  exit 1
fi
echo "using bios-setup: ${BIOS_SETUP}"
# Only our entry.
rm -f ${WK}/etc/apt/sources.list.d/*.list \
      ${WK}/etc/apt/sources.list.d/*.sources 2>/dev/null || true
cat > ${WK}/etc/apt/sources.list << EOF
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO} ${DISTRO} ${COMPONENTS}
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO} ${DISTRO}-updates ${COMPONENTS}
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO}${SECURITY} ${DISTRO}-security ${COMPONENTS}
EOF
rm -rf ${WK}/var/lib/apt/lists/partial
rm -rf ${WK}/var/cache/apt/archives/partial
vmlinuz=$(cd ${WK}/boot && ls vmlinuz-* 2>/dev/null | tail -1)
[ -n "${vmlinuz}" ] || { echo "ERROR: no kernel in /boot"; exit 1; }
version=${vmlinuz#vmlinuz-}
echo "kernel version: ${version}"
# The drivers of a machine of cloonix, of an ide or nvme disk elsewhere, and
# no other: grub reads this file by small requests, five times less of them.
cat > ${WK}/etc/initramfs-tools/modules << EOF
virtio_pci
virtio_scsi
virtio_blk
virtio_console
virtio_net
sd_mod
sr_mod
ahci
nvme
xhci_pci
usbhid
ext4
EOF
sed -i 's/^MODULES=.*/MODULES=list/' ${WK}/etc/initramfs-tools/initramfs.conf \
  2>/dev/null || echo "MODULES=list" >> ${WK}/etc/initramfs-tools/initramfs.conf
${CHROOT} ${WK} sh -c "${CPATH} update-initramfs -u -k ${version}" || \
${CHROOT} ${WK} sh -c "${CPATH} update-initramfs -c -k ${version}"
[ -s ${WK}/boot/initrd.img-${version} ] || \
  { echo "ERROR: no initramfs produced"; exit 1; }
# STEP 3: filesystem UUID, chosen up front so grub.cfg and fstab can reference
# it before the filesystem exists.
FSUUID=$(cat /proc/sys/kernel/random/uuid)
echo "rootfs UUID: ${FSUUID}"
KERN="rw noquiet console=ttyS0 console=tty1 earlyprintk=serial net.ifnames=0"
mkdir -p ${WK}/boot/grub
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
insmod all_video
set gfxpayload=1024x768x32,text
search --no-floppy --fs-uuid --set=root ${FSUUID}
menuentry '${TITLE} ${DISTRO}' {
    linux /boot/vmlinuz-${version} root=UUID=${FSUUID} ${KERN}
    initrd /boot/initrd.img-${version}
}
EOF
printf "\nGRUB_CMDLINE_LINUX_DEFAULT=\"%s\"\n" "${KERN}" \
        >> ${WK}/etc/default/grub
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
sed -i 's/^# *fr_FR.UTF-8 UTF-8/fr_FR.UTF-8 UTF-8/' ${WK}/etc/locale.gen 2>/dev/null || true
grep -q '^fr_FR.UTF-8 UTF-8' ${WK}/etc/locale.gen 2>/dev/null || \
  echo 'fr_FR.UTF-8 UTF-8' >> ${WK}/etc/locale.gen
grep -q '^en_US.UTF-8 UTF-8' ${WK}/etc/locale.gen 2>/dev/null || \
  echo 'en_US.UTF-8 UTF-8' >> ${WK}/etc/locale.gen
cat > ${WK}/etc/default/locale << EOF
LANG=fr_FR.UTF-8
EOF
cat > ${WK}/etc/default/keyboard << EOF
XKBMODEL="pc105"
XKBLAYOUT="fr"
XKBVARIANT="latin9"
XKBOPTIONS=""
BACKSPACE="guess"
EOF
cat > ${WK}/etc/default/console-setup << EOF
ACTIVE_CONSOLES="/dev/tty[1-6]"
CHARMAP="UTF-8"
CODESET="Lat15"
FONTFACE="Fixed"
FONTSIZE="8x16"
EOF
# locale-gen only writes files, so it does work in the namespace.
${CHROOT} ${WK} sh -c "${CPATH} locale-gen" || \
  echo "WARNING: locale-gen failed, locales may be incomplete"
# STEP 7: fstab, users, and the services cloonix needs.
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
  chmod 640 ${WK}/etc/shadow
fi
UHASH=$(openssl passwd -6 user)
if ! grep -q '^user:' ${WK}/etc/passwd 2>/dev/null; then
  echo 'user:x:1000:1000:user:/home/user:/bin/bash' >> ${WK}/etc/passwd
  echo 'user:x:1000:' >> ${WK}/etc/group
  echo "user:${UHASH}:20000:0:99999:7:::" >> ${WK}/etc/shadow
  mkdir -p ${WK}/home/user
  chown 1000:1000 ${WK}/home/user 2>/dev/null || true
  chmod 755 ${WK}/home/user
fi
echo "source /etc/bash_completion" >> ${WK}/root/.bashrc
# cloonix talks to the guest over a virtserialport named
# org.qemu.guest_agent.0, so qemu-guest-agent MUST be running.
WANTS=${WK}/etc/systemd/system/multi-user.target.wants
mkdir -p ${WANTS}
for svc in qemu-guest-agent ssh systemd-networkd; do
  if [ -f ${WK}/lib/systemd/system/${svc}.service ]; then
    ln -sf /lib/systemd/system/${svc}.service ${WANTS}/${svc}.service
    echo "enabled: ${svc}.service"
  elif [ -f ${WK}/usr/lib/systemd/system/${svc}.service ]; then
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
# Serial console: cloonix attaches -serial chardev:char0.
mkdir -p ${WK}/etc/systemd/system/getty.target.wants
for d in lib usr/lib; do
  if [ -f ${WK}/${d}/systemd/system/serial-getty@.service ]; then
    ln -sf /${d}/systemd/system/serial-getty@.service \
       ${WK}/etc/systemd/system/getty.target.wants/serial-getty@ttyS0.service
    break
  fi
done
DEFVIM=$(ls ${WK}/usr/share/vim/vim*/defaults.vim 2>/dev/null | head -n1)
if [ -n "${DEFVIM}" ] && [ -f "${DEFVIM}" ]; then
  sed -i s"/filetype plugin/\"filetype plugin/" "${DEFVIM}"
  sed -i s"/set mouse/\"set mouse/" "${DEFVIM}"
fi
# The caches of /etc and /var are those of /usr: each machine, new, would
# make them again at its first boot.
${CHROOT} ${WK} sh -c "${CPATH} ldconfig"
touch -r ${WK}/usr ${WK}/etc/.updated ${WK}/var/.updated
# STEP 8: detach pseudo filesystems BEFORE mkfs, otherwise mkfs.ext4 -d would
# copy the host's /dev, /proc and /sys into the image.
for d in dev proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/* ${WK}/proc/* ${WK}/sys/* 2>/dev/null || true
mkdir -p ${WK}/dev ${WK}/proc ${WK}/sys ${WK}/tmp
rm -rf ${WK}/var/cache/apt/archives/*.deb 2>/dev/null || true
disk_end
