#!/bin/bash
# rootfs_targz_store.sh: trixie_base_rootfs.tar.gz in the bulk of this host,
# from the debian repo: the root of the toy, its shell, its libraries and its
# small tools. The builds of the toys find it there.
HERE=$(cd "$(dirname "$0")" && pwd)
DISTRO="trixie"
REPO="http://127.0.0.1/trixie"
MMDEBSTRAP="/usr/bin/mmdebstrap"
TARGZ="/var/lib/cloonix/bulk"
WORK="${HERE}/work_base_rootfs"
SRC_ROOTFS_NAME="trixie_base_rootfs"
SRC_ROOTFS="${WORK}/${SRC_ROOTFS_NAME}"
DST_ROOTFS="${SRC_ROOTFS}/target_rootfs"
if [ ! -x ${MMDEBSTRAP} ]; then
  echo ${MMDEBSTRAP} not installed
  exit 1
fi
wget --delete-after ${REPO} 1>/dev/null 2>&1
if [ $? -ne 0 ]; then
  echo ${REPO} not reachable
  exit 1
fi
set -e
if [ -e ${WORK} ]; then
  unshare --map-root-user --user --map-auto --mount -- /bin/bash -c "chown -R root:root ${WORK}"
  rm -rf ${WORK}
fi
mkdir -vp ${WORK}
mkdir -p ${TARGZ}
fct_unshare_chroot() {
unshare --map-root-user --user --mount --wd "${SRC_ROOTFS}" \
        -- /bin/bash -c \
        "touch dev/zero; touch dev/null ; \
         mount -o rw,bind /dev/zero dev/zero ; \
         mount -o rw,bind /dev/null dev/null ; \
         /sbin/chroot . /bin/sh -c '$1'"
}
cd ${WORK}
set +e
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.

# The root of cloonix, not a guest: what cloonix runs (pthexec.c), rsyslog
# and a shell to look around with, and what the tests run in a container of
# self_rootfs, the root of the toy, the toy run taking no image of bulk. A
# tool a demo needs is in its image; a specialised toy takes from its image
# what its demos run.
LIST="adduser,rsyslog,bash-completion,vim-tiny,locales,"
LIST+="procps,iproute2,less,"
LIST+="iw,"
LIST+="iputils-ping,iperf3,tcpdump,netsniff-ng,hostapd,wpasupplicant"
# What the tests and the demos of a toy run in a container of self_rootfs,
# from those packages and from coreutils and procps, cloonix itself or not;
# debug/top_testitalltoy.sh checks a toy has them.
TEST_TOOLS="ip ping iperf3 tcpdump tc trafgen hostapd wpa_supplicant head md5sum pkill timeout tr"

unshare --map-root-user --user --map-auto --mount -- /bin/bash -c \
        "mount --rbind /proc proc ; \
         mount --rbind /sys sys ; \
         ${MMDEBSTRAP} \
                      --variant=minbase \
                      --include=${LIST} \
                      --aptopt='Acquire::Check-Valid-Until \"false\"' \
                      ${DISTRO} \
                      ${SRC_ROOTFS} \
                      \"deb ${REPO} ${DISTRO} main\" \
                      \"deb ${REPO} ${DISTRO}-updates main\" \
                      \"deb ${REPO}-security ${DISTRO}-security main\""
set -e
mkdir -p ${SRC_ROOTFS}/root
cp -f ${HERE}/../toolbox/copy_libs ${SRC_ROOTFS}/root
# The skeleton of the target, made here and on purpose.
mkdir -p ${DST_ROOTFS}/etc
DIR_SRC="${SRC_ROOTFS}/usr/lib/x86_64-linux-gnu/rsyslog"
DIR_DST="${DST_ROOTFS}/lib/x86_64-linux-gnu/rsyslog"
mkdir -p ${DIR_DST}
for i in "lmnet.so" "imklog.so" "imuxsock.so" ; do
  cp ${DIR_SRC}/${i} ${DIR_DST}
done

DIR_SRC="${SRC_ROOTFS}/usr/sbin"
DIR_DST="${DST_ROOTFS}/sbin"
mkdir -p ${DIR_DST}
for i in "sysctl" "nologin" "rsyslogd" "chroot" "iw"; do
  cp ${DIR_SRC}/${i} ${DIR_DST}
done

DIR_SRC="${SRC_ROOTFS}/usr/bin"
DIR_DST="${DST_ROOTFS}/bin"
mkdir -p ${DIR_DST}
cp -f 'trixie_base_rootfs/usr/bin/[' ${DIR_DST}
cp -f ${DIR_SRC}/which.debianutils  ${DIR_DST}/which
for i in "mawk" "bash" "cat" "chmod" "chown" "clear" "cmp" "cp" \
         "cut" "date" "dd" "df" "diff" "dir" "dirname" "du" \
         "echo" "env" "false" "find" "fmt" "free" "getconf" "getent" \
         "getopt" "gunzip" "gzip" "grep" "groups" "xargs" "wc" \
         "vim.tiny" "hostname" "id" "kill" "ldd" "less" "link" "ln" \
         "locale" "logger" "ls" "lsns" "mkdir" "mkfifo" "mknod" \
         "mktemp" "more" "mount" "mountpoint" "mv" "nohup" "nice" \
         "nproc" "nsenter" "paste" "pgrep" "pidwait" "printenv" \
         "printf" "ps" "pwd" "rm" "rmdir" "sed" "sleep" "sort" \
         "split" "ss" "stat" "stty" "sync" "tail" "tar" "tee" "test" \
         "top" "touch" "true" "truncate" "tty" "umount" "uname" \
         "unlink" "unshare" "yes" "zcat" ; do
  cp ${DIR_SRC}/${i} ${DIR_DST}
done
# TEST_TOOLS, in cloonfs where their package puts them.
for i in ${TEST_TOOLS}; do
  if [ -e ${SRC_ROOTFS}/usr/sbin/${i} ]; then
    cp ${SRC_ROOTFS}/usr/sbin/${i} ${DST_ROOTFS}/sbin
  else
    cp ${DIR_SRC}/${i} ${DIR_DST}
  fi
done
DIR_SRC="${SRC_ROOTFS}/usr/lib/locale"
DIR_DST="${DST_ROOTFS}/lib/locale"
mkdir -p ${DIR_DST}
cp -Lrf ${DIR_SRC}/C.utf8 ${DIR_DST}
DIR_SRC="${SRC_ROOTFS}/usr/share/bash-completion/completions"
DIR_DST="${DST_ROOTFS}/share/bash-completion/completions"
mkdir -p ${DIR_DST}
for i in "sysctl" "ps" "ss" "mount" "tar" "nsenter" "find" "umount" \
         "lsns" "pgrep" "pwd"; do
  cp ${DIR_SRC}/${i} ${DIR_DST}
done
DIR_SRC="${SRC_ROOTFS}/usr/share/bash-completion"
DIR_DST="${DST_ROOTFS}/share/bash-completion"
cp ${DIR_SRC}/bash_completion ${DIR_DST}
DIR_SRC="${SRC_ROOTFS}/usr/lib/x86_64-linux-gnu"
DIR_DST="${DST_ROOTFS}/lib64"
mkdir -p ${DIR_DST}
cp ${DIR_SRC}/ld-linux-x86-64.so.2 ${DIR_DST}
DIR_DST="${DST_ROOTFS}/etc"
cat > ${DIR_DST}/rsyslog.conf << "EOF"
module(load="imuxsock") 
$FileOwner root
$FileGroup root
$FileCreateMode 0640
$DirCreateMode 0755
$Umask 0022
$WorkDirectory /var/spool/rsyslog
*.*;auth,authpriv.none          -/var/log/syslog
EOF

# The accounts the packages created are kept and root is only made sure of.
DIR_DST="${DST_ROOTFS}/etc"
if ! grep -q "^root:" ${DIR_DST}/passwd 2>/dev/null; then
  echo "root:x:0:0:root:/root:/bin/bash" >> ${DIR_DST}/passwd
fi
if ! grep -q "^nobody:" ${DIR_DST}/passwd 2>/dev/null; then
  echo "nobody:x:65534:65534:nobody:/nonexistent:/usr/sbin/nologin" \
       >> ${DIR_DST}/passwd
fi
DIR_DST="${DST_ROOTFS}/etc"
if ! grep -q "^root:" ${DIR_DST}/group 2>/dev/null; then
  echo "root:x:0:" >> ${DIR_DST}/group
fi
if ! grep -q "^nogroup:" ${DIR_DST}/group 2>/dev/null; then
  echo "nogroup:x:65534:" >> ${DIR_DST}/group
fi
# tcpdump drops to the account its package made
for i in "passwd" "group"; do
  grep "^tcpdump:" ${SRC_ROOTFS}/etc/${i} >> ${DIR_DST}/${i} || \
    { echo "no tcpdump account in ${SRC_ROOTFS}/etc/${i}"; exit 1; }
done
DIR_DST="${DST_ROOTFS}/etc"
cat > ${DIR_DST}/locale.conf << "EOF"
LANG=C
EOF
DIR_DST="${DST_ROOTFS}/etc"
cat > ${DIR_DST}/hosts << "EOF"
127.0.0.1   localhost
EOF
DIR_DST="${DST_ROOTFS}/bin"
cd ${DIR_DST}
ln -s bash sh
ln -s mawk awk
ln -s mawk nawk
ln -s vim.tiny vi
ln -s vim.tiny vim
DIR_DST="${DST_ROOTFS}/usr"
mkdir -p ${DIR_DST}
cd ${DIR_DST}
for i in "bin" "sbin" "lib" "lib64" "share" ; do
  ln -s ../${i} ${i}
done
mkdir -p ${DIR_DST}/local
cd ${DIR_DST}/local
for i in "bin" "sbin" "lib" ; do
  ln -s ../../${i} ${i}
done
cd ${WORK}
DIR_DST="${DST_ROOTFS}/var"
for i in "log" "spool/rsyslog" "lib/cloonix/cache" \
         "lib/cloonix/bulk" ; do
  mkdir -p ${DIR_DST}/${i}
done
DIR_DST="${DST_ROOTFS}/share"
for i in "terminfo" "locale" ; do
  mkdir -p ${DIR_DST}/${i}
done
DIR_DST="${DST_ROOTFS}"
for i in "dev/net" "lib/x86_64-linux-gnu/gconv"; do
  mkdir -p ${DIR_DST}/${i}
done
DIR_SRC="${SRC_ROOTFS}/usr"
DIR_DST="${DST_ROOTFS}"
cp -Lrf ${DIR_SRC}/share/terminfo/l ${DIR_DST}/share/terminfo
cp -Lrf ${DIR_SRC}/share/terminfo/t ${DIR_DST}/share/terminfo
cp -Lrf ${DIR_SRC}/share/terminfo/x ${DIR_DST}/share/terminfo
cp -Lrf ${DIR_SRC}/share/locale/locale.alias ${DIR_DST}/share/locale
cd ${WORK}
fct_unshare_chroot "/root/copy_libs /target_rootfs"
${HERE}/../toolbox/licences.py ${DST_ROOTFS} ${SRC_ROOTFS}
cd ${DST_ROOTFS}
unshare -rm tar zcvf ${TARGZ}/${SRC_ROOTFS_NAME}.tar.gz.part .
mv -f ${TARGZ}/${SRC_ROOTFS_NAME}.tar.gz.part ${TARGZ}/${SRC_ROOTFS_NAME}.tar.gz
unshare --map-root-user --user --map-auto --mount -- /bin/bash -c "chown -R root:root ${WORK}"
rm -rf ${WORK}
echo "${TARGZ}/${SRC_ROOTFS_NAME}.tar.gz made"
