#!/bin/bash
# demo_common.sh - sourced by the cnt_<name>_trixie.sh builders, the trixie
# base by mmdebstrap and what every one of them does around its own part:
#   demo_begin <name>; LIST and EXTRA; demo_strap; its checks; demo_apt;
#   its config; its summary echo; demo_end
# A program trixie does not carry: demo_deb before, demo_deb_put after the
# demo_strap of the image. An image with a qcow2 twin is a definition,
# def_<name>.sh, made a container by demo_cnt and a qcow2 by demo_kvm of
# kvm_demo_common.sh.
# Guest userns: uid 0 is the cloonix user, 1..n subuids; files of an unmapped
# owner are claimed for uid 0.

# cnt_common_tree, cnt_common_config, cnt_common_pack
. "$(dirname "$0")/../cnt_kvm/cnt_common.sh"

# Root of the rootfs in a user namespace, /proc, /sys and /dev bound, chrooted.
# /dev: without it /dev/null is a plain file that keeps what is written to it.
fct_unshare_chroot() {
unshare --map-root-user --user --mount --wd "${TRIXIE}" \
        -- /bin/bash -c \
        "mount --rbind /proc proc ; \
         mount --rbind /sys sys ; \
         mount --rbind /dev dev ; \
         /sbin/chroot . /bin/bash -c '$1'"
}
# Same, with the whole subuid window mapped instead of root alone.
fct_unshare_all() {
unshare --map-root-user --user --map-auto -- /bin/bash -c "$1"
}

# The checks, then the names every step below uses.
demo_begin()
{
NAME="$1"
HERE=`pwd`
DISTRO="trixie"
TRIXIE=$(cnt_common_tree ${NAME})
REPO="http://127.0.0.1/trixie"
CNTREPO="http://10.117.0.1/trixie"
MMDEBSTRAP="/usr/bin/mmdebstrap"
if [ ! -x ${MMDEBSTRAP} ]; then
  echo ${MMDEBSTRAP} not installed
  exit 1
fi
wget -q --spider ${REPO}
if [ $? -ne 0 ]; then
  echo ${REPO} not reachable
  exit 1
fi
}

# The base: LIST from the mirror, the local key unknown so trusted=yes.
demo_strap()
{
unshare --map-root-user --user --map-auto --mount -- /bin/bash -c \
        "${MMDEBSTRAP} --variant=minbase \
               --include=${LIST} \
               --aptopt='Acquire::AllowInsecureRepositories \"true\"' \
               --aptopt='APT::Get::AllowUnauthenticated \"true\"' \
               --aptopt='Acquire::Check-Valid-Until \"false\"' \
               ${DISTRO} ${TRIXIE} \
               \"deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO} main\" \
               \"deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO}-updates main\" \
               \"deb [ trusted=yes allow-insecure=yes ] ${REPO}-security ${DISTRO}-security main\""
if [ ! -d "${TRIXIE}" ] || [ ! -x "${TRIXIE}/usr/bin/bash" ]; then
  echo "ERROR: mmdebstrap did not produce a usable rootfs in ${TRIXIE}"
  exit 1
fi
}

# demo_deb <program> <file ...>: <program>_build.sh compiles it in a build
# root of the mirror from the files of http://127.0.0.1/<program>, which
# get_distro/get_sources.sh has filled: looked for in the local repo alone,
# then linked into the web server, sudo asked when the link is missing; DEB its .deb, the build root removed.
demo_deb()
{
local p=$1 url="http://127.0.0.1/$1" image=${TRIXIE} f args="" get
get=$(cd "$(dirname "$0")/../get_distro" && pwd)
shift
${get}/get_sources.sh --here ${p} || exit 1
for f in "$@"; do
  wget -q --spider ${url}/${f} && continue
  ${get}/check_www_links.sh --links > /dev/null 2>&1 || \
    sudo ${get}/check_www_links.sh --links | grep -v -E '^OK '
  if ! wget -q --spider ${url}/${f}; then
    echo "ERROR: ${url}/${f} not served"
    exit 1
  fi
done
TRIXIE=${image}_build
if [ -e ${TRIXIE} ]; then
  fct_unshare_all "rm -rf ${TRIXIE}"
fi
LIST=$(bash "$(dirname "$0")/${p}_build.sh" deps)
demo_strap
for f in "$@"; do
  if ! wget -q -O ${TRIXIE}/root/${f} ${url}/${f}; then
    echo "ERROR: ${url}/${f} not fetched"
    exit 1
  fi
  args+=" /root/${f}"
done
cp -f "$(dirname "$0")/${p}_build.sh" "$(dirname "$0")/deb_build.sh" ${TRIXIE}/root/
if ! fct_unshare_chroot "bash /root/${p}_build.sh${args} /root/${p}.deb"; then
  echo "ERROR: ${p} not built in ${TRIXIE}"
  exit 1
fi
DEB=$(mktemp --suffix=.deb)
cp -f ${TRIXIE}/root/${p}.deb ${DEB}
fct_unshare_all "rm -rf ${TRIXIE}"
TRIXIE=${image}
}

# demo_deb_put <program>: the .deb of demo_deb into the image, installed by
# demo_apt through apt, its Depends from the mirror, then removed.
demo_deb_put()
{
cp -f ${DEB} ${TRIXIE}/tmp/$1.deb
rm -f ${DEB}
EXTRA="${EXTRA:-} /tmp/$1.deb"
}

# EXTRA one by one, a missing one skipped and told, then the image made
# to point at the mirror the guests reach, and the common config.
demo_apt()
{
build_srcs="cat > /etc/apt/sources.list <<EOF
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO} main
deb [ trusted=yes allow-insecure=yes ] ${REPO} ${DISTRO}-updates main
deb [ trusted=yes allow-insecure=yes ] ${REPO}-security ${DISTRO}-security main
EOF"
fct_unshare_chroot "${build_srcs}"
# policy-rc.d exit 101: no init in this chroot, postinsts must not start daemons.
pol="cat > /usr/sbin/policy-rc.d <<EOF
#!/bin/sh
exit 101
EOF
chmod 755 /usr/sbin/policy-rc.d"
fct_unshare_chroot "${pol}"
APT_OPT="-o Acquire::AllowInsecureRepositories=true"
APT_OPT="${APT_OPT} -o APT::Get::AllowUnauthenticated=true"
APT_OPT="${APT_OPT} -o Acquire::Check-Valid-Until=false"
# APT::Sandbox::User=root: _apt is not mapped in this namespace.
APT_OPT="${APT_OPT} -o APT::Sandbox::User=root"
# And the apt trees have to belong to root first: mmdebstrap left them owned
# by _apt, and root cannot read what an unmapped id owns.
fct_unshare_all "chown -R 0:0 ${TRIXIE}/var/lib/apt ${TRIXIE}/var/cache/apt"
fct_unshare_chroot "rm -rf /var/lib/apt/lists/partial /var/cache/apt/archives/partial"
fct_unshare_chroot "mkdir -p /var/lib/apt/lists/partial /var/cache/apt/archives/partial"
APT_LOG="${TRIXIE}/tmp/apt_extra.log"
GOT=""
MISSING=""
if fct_unshare_chroot "DEBIAN_FRONTEND=noninteractive apt-get ${APT_OPT} -y update > /tmp/apt_extra.log 2>&1"; then
  for p in ${EXTRA}; do
    if fct_unshare_chroot "DEBIAN_FRONTEND=noninteractive apt-get ${APT_OPT} -y --no-install-recommends install ${p} >> /tmp/apt_extra.log 2>&1"; then
      GOT="${GOT} ${p}"
    else
      MISSING="${MISSING} ${p}"
    fi
  done
else
  APT_BROKE=1
  echo "  WARNING apt-get update failed inside the chroot, the optional"
  echo "          packages were not attempted -- this says nothing about"
  echo "          whether the mirror has them. What apt said:"
  if [ -s "${APT_LOG}" ]; then
    sed -e "s/^/          /" "${APT_LOG}" | tail -n 12
  else
    echo "          (it said nothing at all)"
  fi
fi
fct_unshare_chroot "rm -f /usr/sbin/policy-rc.d /tmp/*.deb"
fct_unshare_chroot "apt-get clean >/dev/null 2>&1"
cmd="cat > /etc/apt/sources.list <<EOF
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO} ${DISTRO} main
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO} ${DISTRO}-updates main
deb [ trusted=yes allow-insecure=yes ] ${CNTREPO}-security ${DISTRO}-security main
EOF"
fct_unshare_chroot "rm -rf /var/lib/apt/lists/partial"
fct_unshare_chroot "rm -rf /var/cache/apt/archives/partial"
# The apt log was for this build, not for the guests that run the image.
fct_unshare_chroot "rm -f /tmp/apt_extra.log"
fct_unshare_chroot "${cmd}"
ln -sf /usr/bin/bash ${TRIXIE}/usr/bin/sh
for i in "dev" "proc" "sys"; do
  chmod 755 ${TRIXIE}/${i}
done
chmod 700 ${TRIXIE}/root
# rsyslog, locale, hosts and the accounts: written into the image here, not
# by cloonixsbininit at every boot.
cnt_common_config "${TRIXIE}" || exit 1
}

# What could not be installed, then the pack.
demo_end()
{
[ -n "${GOT}" ]     && echo "  ${NAME}: also installed -${GOT}"
if [ "${APT_BROKE}" = "1" ]; then
  echo "  ${NAME}: optional packages not attempted -${EXTRA}"
elif [ -n "${MISSING}" ]; then
  echo "  ${NAME}: not in the mirror, skipped -${MISSING}"
fi
cnt_common_pack "${TRIXIE}" || exit 1
}

# The container of a definition: DEF_NAME, its .deb (DEF_DEB, demo_deb),
# its packages (DEF_LIST), the files it must hold (DEF_CHECK).
demo_cnt()
{
local f
demo_begin ${DEF_NAME}
demo_deb ${DEF_DEB}
LIST="adduser,${DEF_LIST}"
demo_strap
demo_deb_put ${DEF_DEB%% *}
demo_apt
for f in ${DEF_CHECK}; do
  if [ ! -e ${TRIXIE}${f} ]; then
    echo "ERROR: ${f} is not in ${TRIXIE}"
    exit 1
  fi
done
echo "  ${DEF_NAME}: ${DEF_SAY}"
demo_end
}
