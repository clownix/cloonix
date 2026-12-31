#!/bin/bash
# openSUSE Leap container rootfs (directory, no kernel/grub).
releasever="16.1"
. "$(dirname "$0")/cnt_common.sh"
WK=$(cnt_common_tree leap)
# Local mirror.
SUSE_OSS="http://127.0.0.1/leap/${releasever}/repo/oss"
CNT_OSS="http://10.117.0.1/leap/${releasever}/repo/oss"
PKGCACHE=/tmp/suse-cnt-pkgs
cnt_common_begin "${SUSE_OSS}/" dnf rpm
fct_mount_pseudo_fs(){
  for d in sys proc; do
    mountpoint -q ${WK}/${d} || mount --rbind /${d} ${WK}/${d}
  done
  rpm_dev_mount ${WK}
}
# The host dnf unpacks the bootstrap; leap has no dnf, zypper does the rest.
REPO_ARGS="--repofrompath=oss,${SUSE_OSS} --repo=oss"
DNF_COMMON="--releasever=${releasever} --nogpgcheck --setopt=sslverify=0"
DNF_COMMON+=" --setopt=install_weak_deps=False"
ZYP_IN="install --no-recommends --auto-agree-with-licenses"
. "$(dirname "$0")/rpm_common.sh"
REPO_LOCAL=("oss|openSUSE Leap ${releasever} OSS|${SUSE_OSS}")
mkdir -p ${WK}/{dev,proc,sys}
fct_mount_pseudo_fs
rm -rf "${PKGCACHE}"; mkdir "${PKGCACHE}" || exit 1
# Leap-release named: the product otherwise resolves to Leap_immutable-release
dnf ${DNF_COMMON} --installroot=${WK} ${REPO_ARGS} \
    --downloadonly --downloaddir="${PKGCACHE}" \
    -y install filesystem aaa_base rpm zypper Leap-release
if ls "${PKGCACHE}"/Leap_immutable-release-*.rpm >/dev/null 2>&1; then
  echo "ERROR: the bootstrap resolved to Leap_immutable-release, not Leap-release"
  exit 1
fi
# excludepath=/dev : mknod is not permitted in a user namespace.
RPM_BOOT=(rpm --root=${WK} --noscripts --nodeps --replacepkgs --excludepath=/dev)
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/aaa_base-*.rpm 2>/dev/null || \
  "${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/filesystem-*.rpm
"${RPM_BOOT[@]}" -Uvh "${PKGCACHE}"/*.rpm
if [ ! -x ${WK}/usr/bin/rpm ] || [ ! -x ${WK}/usr/bin/bash ]; then
  echo "ERROR: bootstrap unpack failed; no usable rootfs in ${WK}"
  exit 1
fi
# zypper reads the copy in /etc/zypp/repos.d.
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}"
cp -f /etc/resolv.conf ${WK}/etc/resolv.conf
[ -s ${WK}/etc/passwd ] || echo 'root:x:0:0:root:/root:/bin/bash' > ${WK}/etc/passwd
[ -s ${WK}/etc/group ]  || echo 'root:x:0:'                      > ${WK}/etc/group
# ldconfig BEFORE any in-chroot rpm/zypper: the bootstrap ran no scriptlet, a
# soname link only ldconfig makes resolves once /etc/ld.so.cache is built.
${CHROOT} ${WK} sh -c "${CPATH}; ldconfig || /sbin/ldconfig || /usr/sbin/ldconfig" || \
  echo "WARNING: ldconfig failed in the new root"
mkdir -p ${WK}/tmp
cp -f "${PKGCACHE}"/filesystem-*.rpm "${PKGCACHE}"/aaa_base-*.rpm ${WK}/tmp/ || \
  echo "WARNING: the filesystem packages could not be copied into the new root"
${CHROOT} ${WK} rpm -Uvh --replacepkgs --nodeps --excludepath=/dev \
       /tmp/filesystem-*.rpm /tmp/aaa_base-*.rpm || \
  echo "WARNING: the filesystem packages could not be installed again from inside the new root"
rm -f ${WK}/tmp/filesystem-*.rpm ${WK}/tmp/aaa_base-*.rpm
${CHROOT} ${WK} sh -c "${CPATH}; ldconfig" || \
  echo "WARNING: ldconfig failed in the new root"
set +e
list_pkt="iputils procps net-tools iproute2 systemd dbus-broker rsyslog "
list_pkt+="strace vim kmod tcpdump shadow sudo which"
zypp_run "${WK}" refresh || { echo "ERROR: zypper refresh failed"; exit 1; }
zypp_run "${WK}" ${ZYP_IN} ca-certificates || \
  echo "WARNING: ca-certificates could not be installed"
${CHROOT} ${WK} sh -c "${CPATH}; if command -v update-ca-certificates >/dev/null 2>&1; then update-ca-certificates; fi" || \
  echo "WARNING: update-ca-certificates failed in the new root"
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}" || exit 1
rpm_check_repos_local "${WK}" || exit 1
zypp_run "${WK}" ${ZYP_IN} ${list_pkt} || \
  { echo "ERROR: package install failed"; exit 1; }
# Sanity: the chroot steps must have produced the tools we asked for.
for f in vim ip tcpdump; do
  ${CHROOT} ${WK} sh -c "${CPATH} command -v $f >/dev/null 2>&1" || \
    { echo "ERROR: $f missing, install did not run"; exit 1; }
done
# Scriptlets that need real root, best effort.
rpm_dev_umount ${WK}
${CHROOT} ${WK} sh -c "${CPATH}; if command -v systemd-sysusers >/dev/null 2>&1; then systemd-sysusers; fi" || \
  echo "WARNING: systemd-sysusers failed in the new root"
${CHROOT} ${WK} sh -c "${CPATH}; if command -v systemd-tmpfiles >/dev/null 2>&1; then systemd-tmpfiles --create; fi" || \
  echo "WARNING: systemd-tmpfiles failed in the new root"
# passwd(1) needs PAM and real root, so write the hash directly.
HASH=$(openssl passwd -6 root)
if [ -f ${WK}/etc/shadow ] && grep -q '^root:' ${WK}/etc/shadow; then
  sed -i "s|^root:[^:]*:|root:${HASH}:|" ${WK}/etc/shadow
else
  echo "root:${HASH}:20000:0:99999:7:::" > ${WK}/etc/shadow
  chmod 000 ${WK}/etc/shadow
fi
# Point the container at the mirror address reachable from inside cloonix.
rpm_local_repo_only "${WK}" "${REPO_LOCAL[@]}"
zypp_local_repo_only "${WK}" || exit 1
sed -i -e "s|${SUSE_OSS}|${CNT_OSS}|" ${WK}/etc/yum.repos.d/cloonix-local.repo \
       ${WK}/etc/zypp/repos.d/cloonix-local.repo || exit 1
rpm_check_repos_local "${WK}" || exit 1
rpm_one_db ${WK}
rm -rf ${WK:?}/var/cache/dnf/* ${WK}/var/cache/zypp/*
for d in proc sys; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/*
for i in "dev" "proc" "sys"; do chmod 755 ${WK}/${i}; done
chmod 700 ${WK}/root
for d in dev proc sys run; do umount -l ${WK}/${d} 2>/dev/null || true; done
rm -rf ${WK:?}/dev/* ${WK}/proc/* ${WK}/sys/* 2>/dev/null || true
set +e
chown -R --no-dereference 0:0 ${WK}
chmod -R u+w ${WK}
set -e
# rsyslog, locale, hosts and the accounts: written into the image here, not by
# cloonixsbininit at every boot.
cnt_common_config "${WK}" || exit 1
echo "rootfs ready in ${WK}"
cnt_common_pack "${WK}" || exit 1
