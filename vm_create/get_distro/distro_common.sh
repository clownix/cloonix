#!/bin/bash
# Sourced by the scripts of get_distro: the store, the two ways a tree is
# mirrored, the check of a file a builder reads and the last line of a run.
set -u
STORE=/media/perrier/T7Shield2/distros
RC=0
# The store is exFAT: no symlink (-L copies the target), no owner, no mode.
# New files are renamed into place together at the end of each transfer.
RSYNC_OPTS=(-rtvL --delete-delay --delay-updates --contimeout=30 --timeout=600)

# mirror_rsync <source dir/> <dir in STORE> [rsync option ...]
mirror_rsync() {
  local src=$1 dst=${STORE}/$2/
  shift 2
  echo "=== ${src} -> ${dst}"
  mkdir -p "${dst}" || { RC=1; return; }
  rsync "${RSYNC_OPTS[@]}" "$@" "${src}" "${dst}" || { echo "ERROR: rsync ${src} rc=$?"; RC=1; }
}

# free_deb <tree>: remove the lock left by a debmirror that is gone (killed,
# reboot, disk unplugged). debmirror keeps one that is empty, or whose pid
# has since been given to any other process. What that debmirror wrote last
# may be on the disk with its size and not its content: verify_<tree> is made
# in the store, and every file is verified until a debmirror has done it
# whole. Fails when one runs on the tree, or when the lock stays.
free_deb() {
  local f pids owner
  pids=$(pgrep -d ' ' -f "debmirror .*${STORE}/$1\$")
  if [ -n "${pids}" ]; then
    echo "ERROR: a debmirror already runs on ${STORE}/$1, pid ${pids}"
    return 1
  fi
  for f in "${STORE}/$1"/Archive-Update-in-Progress-*; do
    [ -e "${f}" ] || continue
    owner=$(cat "${f}")
    touch "${STORE}/verify_$1" || return 1
    rm -f "${f}" || { echo "ERROR: lock left by a debmirror that is gone, not removed: ${f} (${owner})"; return 1; }
    echo "WARNING: lock left by a debmirror that is gone, removed: ${f} (${owner})"
  done
  return 0
}

# mirror_deb <host> <root> <sections> <tree> <dists> [debmirror option ...]
# The dists into one tree: amd64, no source, every Translation, the Contents.
# exFAT: no dists/stable -> trixie symlink. No rsync for trace files.
mirror_deb() {
  local host=$1 root=$2 sections=$3 tree=$4 dists=$5 d check=()
  shift 5
  echo "=== http://${host}/${root} ${dists} -> ${STORE}/${tree}"
  free_deb "${tree}" || { RC=1; return; }
  if [ -e "${STORE}/verify_${tree}" ]; then
    check=(--checksums)
    echo "WARNING: ${STORE}/verify_${tree} is there: the content of every file of ${tree} is read and verified, a long time with no line"
  fi
  if debmirror --arch=amd64 --no-source --i18n --getcontents --omit-suite-symlinks \
               --rsync-extra=none --method=http --host="${host}" --root="${root}" \
               --dist="${dists}" --section="${sections}" --no-check-gpg --progress \
               "${check[@]}" "$@" "${STORE}/${tree}"; then
    [ ${#check[@]} = 0 ] || rm -f "${STORE}/verify_${tree}" || RC=1
  else
    echo "ERROR: debmirror ${tree} rc=$?"
    RC=1
  fi
  for d in ${dists//,/ }; do need "${tree}/dists/${d}/Release"; done
}

# need <file in STORE>: a file a builder reads.
need() {
  [ -e "${STORE}/$1" ] && return 0
  echo "ERROR: ${STORE}/$1 missing"
  RC=1
  return 1
}

# finish <what>: the last line and the exit code of the run.
finish() {
  if [ "${RC}" = 0 ]; then echo "DONE: $*"; else echo "COMPLETED WITH ERRORS: $*"; fi
  exit "${RC}"
}
