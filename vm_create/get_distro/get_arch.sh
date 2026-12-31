#!/bin/bash
# Mirror core and extra x86_64 of one dated Arch Linux Archive snapshot, and
# the bootstrap tarball of its month, into the arch tree. A package already
# in the tree is kept, one the snapshot does not name is deleted: a new date
# costs only what changed.
. "$(dirname "$0")/distro_common.sh"
ARCH_DATE=2026/11/14
BASES="https://archive.archlinux.org https://europe.archive.pkgbuild.com"
BOOT_V=${ARCH_DATE%/*}.01
BOOT_V=${BOOT_V//\//.}
# exFAT refuses ':': an epoch package is stored with .epoch. for its ':',
# and the .db rewritten to name it so.
TOKEN=.epoch.
JOBS=${JOBS:-8}

# fetch <path under a base> <file>
fetch() {
  local base
  for base in ${BASES}; do
    if wget -q --timeout=60 --tries=2 -O "$2.part" "${base}/$1"; then
      mv -f "$2.part" "$2"
      return 0
    fi
  done
  rm -f "$2.part"
  echo "ERROR: $1 not fetched from ${BASES}"
  return 1
}
export -f fetch
export BASES

# snap_repo <repo>
snap_repo() {
  local repo=$1 dst=${STORE}/arch/$1/os/x86_64 src=repos/${ARCH_DATE}/$1/os/x86_64
  local work want todo n f b
  echo "=== ${src} -> ${dst}"
  mkdir -p "${dst}" || return 1
  work=$(mktemp -d)
  fetch "${src}/${repo}.db" "${work}/${repo}.db" || { rm -rf "${work}"; return 1; }
  mkdir "${work}/db"
  # A .db is a compressed tar whatever its name.
  if ! tar -xf "${work}/${repo}.db" -C "${work}/db"; then
    echo "ERROR: ${src}/${repo}.db cannot be read"
    rm -rf "${work}"
    return 1
  fi
  want=${work}/want
  find "${work}/db" -name desc -exec awk '/^%FILENAME%$/ { getline; print }' {} + > "${want}"
  todo=${work}/todo
  : > "${todo}"
  while read -r f; do
    [ -s "${dst}/${f//:/${TOKEN}}" ] || echo "${f}" >> "${todo}"
  done < "${want}"
  echo "${repo}: $(wc -l < "${want}") packages, $(wc -l < "${todo}") to fetch with ${JOBS} jobs"
  if [ -s "${todo}" ]; then
    SRC=${src} DST=${dst} TOK=${TOKEN} xargs -a "${todo}" -r -n1 -P "${JOBS}" bash -c \
      'fetch "${SRC}/$1" "${DST}/${1//:/${TOK}}"' _
  fi
  n=0
  while read -r f; do
    [ -s "${dst}/${f//:/${TOKEN}}" ] || n=$((n + 1))
  done < "${want}"
  if [ "${n}" != 0 ]; then
    echo "ERROR: ${n} packages of ${repo} missing, its .db left as it was"
    rm -rf "${work}"
    return 1
  fi
  if grep -q : "${want}"; then
    find "${work}/db" -name desc -exec sed -i \
      "/^%FILENAME%\$/{n;s|:|${TOKEN}|g}" {} +
    (cd "${work}/db" && tar -czf "${work}/${repo}.db" -- */) || \
      { echo "ERROR: ${repo}.db not rewritten"; rm -rf "${work}"; return 1; }
  fi
  # The .db last: it names only packages already in place.
  cp -f "${work}/${repo}.db" "${dst}/${repo}.db.tmp" && mv -f "${dst}/${repo}.db.tmp" "${dst}/${repo}.db" || \
    { echo "ERROR: ${dst}/${repo}.db not written"; rm -rf "${work}"; return 1; }
  sed "s|:|${TOKEN}|g" "${want}" > "${work}/keep"
  echo "${repo}.db" >> "${work}/keep"
  n=0
  for f in "${dst}"/*; do
    b=${f##*/}
    grep -qxF "${b}" "${work}/keep" || { rm -f "${f}"; n=$((n + 1)); }
  done
  echo "${repo}: ${n} files pruned"
  rm -rf "${work}"
}

for repo in core extra; do
  snap_repo "${repo}" || RC=1
  need "arch/${repo}/os/x86_64/${repo}.db"
done
ISO=${STORE}/arch/iso/latest
BOOT=archlinux-bootstrap-x86_64.tar.zst
if [ "$(cat "${ISO}/version" 2>/dev/null)" != "${BOOT_V}" ] || [ ! -s "${ISO}/${BOOT}" ]; then
  mkdir -p "${ISO}" && \
  fetch "iso/${BOOT_V}/archlinux-bootstrap-${BOOT_V}-x86_64.tar.zst" "${ISO}/${BOOT}" && \
  echo "${BOOT_V}" > "${ISO}/version" || { echo "ERROR: the bootstrap ${BOOT_V} is not fetched"; RC=1; }
fi
need "arch/iso/latest/${BOOT}"
finish "arch ${ARCH_DATE}"
