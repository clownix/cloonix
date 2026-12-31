#!/bin/bash
# Make the local mirror the ONLY repository an rpm build ever reads.

# rpm_local_repo_only <root> "<id>|<name>|<url>"...: repo files cloonix-<id>, same ids for rpm_dnf_repo_args.
rpm_local_repo_only() {
  local root="$1"; shift
  local out spec id rest name url f base n=0

  mkdir -p "${root}/etc/yum.repos.d"
  out="${root}/etc/yum.repos.d/cloonix-local.repo"
  : > "${out}"
  for spec in "$@"; do
    id="${spec%%|*}"
    rest="${spec#*|}"
    name="${rest%%|*}"
    url="${rest#*|}"
    url="${url%/}"
    cat >> "${out}" << EOF
[cloonix-${id}]
name=cloonix local mirror - ${name}
baseurl=${url}/
enabled=1
gpgcheck=0
sslverify=0
skip_if_unavailable=False

EOF
  done

  # Fedora 45 on keeps its repo files in /usr/share/dnf5/repos.d: a file of
  # the same name in /etc/yum.repos.d overrides one entirely.
  for f in "${root}"/usr/share/dnf5/repos.d/*.repo; do
    [ -f "${f}" ] || continue
    [ -e "${root}/etc/yum.repos.d/${f##*/}" ] || cp "${f}" "${root}/etc/yum.repos.d/"
  done
  for f in "${root}"/etc/yum.repos.d/*.repo; do
    [ -f "${f}" ] || continue
    base="${f##*/}"
    [ "${base}" = "cloonix-local.repo" ] && continue
    if grep -q '^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1' "${f}"; then
      sed -i 's/^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1/enabled=0/' "${f}"
      echo "  repo off: ${base}"
      n=$((n+1))
    fi
  done
  # rpm renames a config file it does not own rather than overwriting it.
  rm -f "${root}"/etc/yum.repos.d/*.rpmorig \
        "${root}"/etc/yum.repos.d/*.rpmnew 2>/dev/null
  [ "${n}" != "0" ] && echo "  ${n} non-local repo file(s) disabled"
  return 0
}

# rpm_dnf_repo_args <id>...: pin dnf to the local repos by id.
rpm_dnf_repo_args() {
  local id args="--disablerepo=*"
  for id in "$@"; do
    args="${args} --enablerepo=cloonix-${id}"
  done
  printf '%s' "${args}"
}

# zypp_local_repo_only <root> openSUSE keeps zypper's repositories in
# /etc/zypp/repos.d, which is not where dnf looks.
zypp_local_repo_only() {
  local root="$1" f base
  mkdir -p "${root}/etc/zypp/repos.d"
  cp -f "${root}/etc/yum.repos.d/cloonix-local.repo" \
        "${root}/etc/zypp/repos.d/cloonix-local.repo" || return 1
  for f in "${root}"/etc/zypp/repos.d/*.repo; do
    [ -f "${f}" ] || continue
    base="${f##*/}"
    [ "${base}" = "cloonix-local.repo" ] && continue
    if grep -q '^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1' "${f}"; then
      sed -i 's/^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1/enabled=0/' "${f}"
      echo "  zypp repo off: ${base}"
    fi
  done
  if [ -d "${root}/etc/zypp/services.d" ]; then
    for f in "${root}"/etc/zypp/services.d/*; do
      [ -f "${f}" ] || continue
      sed -i 's/^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1/enabled=0/' "${f}"
      echo "  zypp service off: ${f##*/}"
    done
  fi
  return 0
}

# zypp_run <root> <zypper argument>...: zypper in the root, through CHROOT of
# the caller. Its 107, a scriptlet failed but the package is installed, is a
# warning: a user namespace is not real root.
zypp_run() {
  local root="$1" rc=0
  shift
  "${CHROOT}" "${root}" zypper --non-interactive --no-gpg-checks "$@" || rc=$?
  if [ "${rc}" = 107 ]; then
    echo "WARNING: zypper $*: a scriptlet failed"
    rc=0
  fi
  return "${rc}"
}

# rpm_dev_mount <root>: the /dev of root a plain directory, the nodes a chroot
# needs bound on files in it. The filesystem package owns /dev, and its rpm
# chowns it: a host mount there fails, EBUSY.
RPM_DEV_NODES="null zero full random urandom tty"
rpm_dev_mount() {
  local n
  mkdir -p "$1/dev"
  for n in ${RPM_DEV_NODES}; do
    [ -e "$1/dev/${n}" ] || touch "$1/dev/${n}"
    mountpoint -q "$1/dev/${n}" || mount --bind "/dev/${n}" "$1/dev/${n}" || return 1
  done
}

# rpm_dev_umount <root>: the nodes of rpm_dev_mount gone.
rpm_dev_umount() {
  local n
  for n in ${RPM_DEV_NODES}; do
    umount "$1/dev/${n}" 2>/dev/null
    rm -f "$1/dev/${n}"
  done
}

# rpm_one_db <root>: one database of the packages. The rpm of this host began
# it in /var/lib/rpm, where zypper then goes on, while the rpm of leap reads
# /usr/lib/sysimage/rpm: it knew of two packages.
rpm_one_db() {
  local old="$1/var/lib/rpm" new="$1/usr/lib/sysimage/rpm"
  [ -d "${old}" ] && [ ! -L "${old}" ] || return 0
  rm -rf "${new}"
  mkdir -p "${new%/*}"
  mv "${old}" "${new}"
  ln -s ../../usr/lib/sysimage/rpm "${old}"
}

# rpm_check_repos_local <root> Say so if anything still enabled points off the
# box.
rpm_check_repos_local() {
  local root="$1" bad f files=()
  for f in "${root}"/etc/yum.repos.d/*.repo "${root}"/etc/zypp/repos.d/*.repo; do
    [ -f "${f}" ] && files+=("${f}")
  done
  for f in "${root}"/usr/share/dnf5/repos.d/*.repo; do
    [ -f "${f}" ] && [ ! -e "${root}/etc/yum.repos.d/${f##*/}" ] && files+=("${f}")
  done
  [ "${#files[@]}" != 0 ] || { echo "FATAL: no repo file in ${root}"; return 1; }
  # Only existing files: mawk stops at a missing one, before its END.
  bad=$(awk '
      function flush() { if (en && net != "") print file": "sect" "net; en=0; net="" }
      FNR == 1 { flush(); file = FILENAME }
      /^[[:space:]]*\[/ { flush(); sect=$0; next }
      /^[[:space:]]*enabled[[:space:]]*=[[:space:]]*1/ { en=1 }
      /^[[:space:]]*(baseurl|metalink|mirrorlist)[[:space:]]*=/ {
        if ($0 !~ /127\.0\.0\.1/ && $0 !~ /10\.117\.0\.1/) net=$0 }
      END { flush() }
    ' "${files[@]}") || { echo "FATAL: the repo files of ${root} could not be read"; return 1; }
  if [ -n "${bad}" ]; then
    echo "FATAL: these enabled repositories are not the local mirror:"
    printf '%s\n' "${bad}" | sed 's/^/         /'
    return 1
  fi
  echo "repos: local mirror only"
  return 0
}
