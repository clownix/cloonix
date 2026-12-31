#!/bin/bash
# public_repo.sh <image.tar.gz> <copy.tar.gz> - a container image for the
# site: the copy looks for its packages at the public address of its
# distribution, signed, where the image of bulk names the mirror of this
# host, http://10.117.0.1/<distro>. allbulk.sh --deliver calls it; the image
# itself is not touched. Exit 2: the image names no mirror, no copy made.
set -u
[ $# = 2 ] && [ -f "$1" ] || { sed -n '2,6s/^# \{0,1\}//p' "$0"; exit 1; }
SRC="$1"
DST=$(realpath -m "$2")
GZIP=$(command -v pigz || command -v gzip)
MIRROR="http://10.117.0.1"
# the files the builders of cnt_kvm and cnt_kvm_demo write it in
FILES="./etc/apt/sources.list
./etc/apk/repositories
./etc/pacman.d/mirrorlist
./etc/yum.repos.d/cloonix-local.repo
./etc/zypp/repos.d/cloonix-local.repo"
fatal() { echo "public_repo.sh: ERROR ${SRC}: $*"; exit 1; }

WK=$(mktemp -d "${DST}.XXXXXX") || fatal "no directory beside ${DST}"
trap 'rm -rf "${WK}"' EXIT
"${GZIP}" -dc "${SRC}" > "${WK}/tar" || fatal "not decompressed"
tar -tf "${WK}/tar" > "${WK}/names" || fatal "not a tar"
mkdir "${WK}/new"
HAS=$(grep -x -F "${FILES}" "${WK}/names")
[ -n "${HAS}" ] || exit 2
# shellcheck disable=SC2086
tar -C "${WK}/new" -xf "${WK}/tar" ${HAS} || fatal "its repositories not read"
cd "${WK}/new" || exit 1
HAS=$(grep -r -l -F "${MIRROR}/" .)
[ -n "${HAS}" ] || exit 2

# alpine has the number of its release in the address, its mirror has not
ALPINE=""
if grep -q -x -F ./etc/alpine-release "${WK}/names"; then
  ALPINE=$(tar -xOf "${WK}/tar" ./etc/alpine-release | sed -n 's/^\([0-9]*\.[0-9]*\).*/v\1/p')
fi
# the keys of the packages the image holds
KEY=$(sed -n 's,^\.\(/\(etc\|usr/share\)/pki/rpm-gpg/RPM-GPG-KEY-\(Rocky-[0-9]*\|fedora-[0-9]*-\(x86_64\|primary\)\)\)$,\1,p' \
      "${WK}/names" | head -n 1)
FED="metalink=https://mirrors.fedoraproject.org/metalink?repo"
for f in ${HAS}; do
  sed -i \
    -e "/^deb /s/ \[ trusted=yes allow-insecure=yes \]//" \
    -e "s,${MIRROR}/trixie-security ,http://deb.debian.org/debian-security ," \
    -e "s,${MIRROR}/trixie ,http://deb.debian.org/debian ," \
    -e "s,${MIRROR}/resolute ,http://archive.ubuntu.com/ubuntu ," \
    -e "s,^baseurl=${MIRROR}/fedora/releases/\([0-9]*\)/.*,${FED}=fedora-\1\&arch=x86_64," \
    -e "s,^baseurl=${MIRROR}/fedora/updates/\([0-9]*\)/.*,${FED}=updates-released-f\1\&arch=x86_64," \
    -e "s,${MIRROR}/rocky/,https://dl.rockylinux.org/pub/rocky/," \
    -e "s,${MIRROR}/leap/,https://cdn.opensuse.org/distribution/leap/," \
    -e "s,${MIRROR}/arch/,https://geo.mirror.pkgbuild.com/," \
    -e "s,^name=cloonix local mirror - ,name=," \
    -e "s,^sslverify=0,sslverify=1," "${f}"
  [ -z "${ALPINE}" ] || sed -i "s,${MIRROR}/alpine/,http://dl-cdn.alpinelinux.org/alpine/${ALPINE}/," "${f}"
  [ -z "${KEY}" ] || sed -i "s,^gpgcheck=0,gpgcheck=1\ngpgkey=file://${KEY}," "${f}"
done
LEFT=$(grep -r -h -F "${MIRROR}" .)
[ -z "${LEFT}" ] || fatal "no public address known here for: ${LEFT}"

# shellcheck disable=SC2086
tar --delete -f "${WK}/tar" ${HAS} && \
  tar --append -f "${WK}/tar" --owner=0 --group=0 --numeric-owner --mode=644 ${HAS} || \
  fatal "its repositories not replaced"
tar -tf "${WK}/tar" | sort | cmp -s - <(sort "${WK}/names") || fatal "the copy has not the same files"
"${GZIP}" -c "${WK}/tar" > "${WK}/gz" && chmod 644 "${WK}/gz" && mv -f "${WK}/gz" "${DST}" || fatal "${DST} not written"
