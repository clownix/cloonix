#!/bin/bash
# The sources of the programs no distribution carries, for the builders of
# cnt_kvm_demo: a tree of the store per program, holding the pinned file or
# nothing. A newer release is told, the pin moves by hand, the builders being
# made for it.
# ./get_sources.sh          every program of SOURCES
# ./get_sources.sh <name>   only the programs named
# ./get_sources.sh --here [name]   what a build runs: the files are in the
#                           store, or it says which is not; no network
#
# name       file in the store         tag           tags of the newer ones
#   url, @ for the tag without its v: a tarball, or a git
#   sha256 of the tarball, or commit of the git
#   submodules of the git to take
SOURCES=(
  # frr_demo/pathd_pcep.py is written for the commands and the files of 1.4
  "pola       pola_linux_amd64.tar.gz   v1.4.1        v*
     https://github.com/nttcom/pola/releases/download/v@/pola_@_linux_amd64.tar.gz
     56161cd344223f11e837834a92522cb77144762ca85deb78d1685cf81e3974f5"
  # 22 LTS, supported until October 2029; the pjproject it bundles is the one
  # of its third-party/versions.mak
  "asterisk   asterisk.tar.gz           22.12.0       22.*
     https://github.com/asterisk/asterisk/releases/download/@/asterisk-@.tar.gz
     f8b2ba98aac6c4ff3376bc0a2868bea6ed577ca684efb7ec739ae6e8ce6e35e2"
  "asterisk   pjproject.tar.bz2         2.17          -
     https://raw.githubusercontent.com/asterisk/third-party/master/pjproject/@/pjproject-@.tar.bz2
     04b2eb1f0f01aa0ad1945b167171843448a51aa6b7c3e806496d434f13a112b7"
  "vanetza    vanetza.tar.gz            v26.09        v*
     https://github.com/riebl/vanetza.git
     a7cacc1879f3e2124dfb8ef2d83886b1e82d3b36"
  # the submodules its simulated copter needs
  "ardupilot  ardupilot.tar.gz          Copter-4.7.3  Copter-*
     https://github.com/ArduPilot/ardupilot.git
     d9c5097c3d8333435712ffed86bca8ce00c4bb46
     modules/waf modules/mavlink modules/mavlink/pymavlink modules/littlefs
     modules/DroneCAN/DSDL modules/DroneCAN/dronecan_dsdlc
     modules/DroneCAN/libcanard modules/DroneCAN/pydronecan"
)
. "$(dirname "$0")/distro_common.sh"

sha_is() { [ -s "$1" ] && [ "$(sha256sum < "$1" | cut -d' ' -f1)" = "$2" ]; }

# fetch_tar <url> <sha256> <file>
fetch_tar() {
  wget -nv -O "$3" "$1" || { echo "ERROR: $1 not fetched"; return 1; }
  sha_is "$3" "$2" || { echo "ERROR: $1 is not of sha256 $2"; return 1; }
}

# submodules <tree> [submodule ...]: each one, in the git that holds it
submodules() {
  local tree=$1 m
  shift
  for m in "$@"; do
    git -C "${tree}/${m%/*}" submodule -q update --init --depth 1 "${m##*/}" || \
      { echo "ERROR: the submodule ${m} not fetched"; return 1; }
  done
}

# fetch_git <url> <commit> <file> <tag> <name> [submodule ...]: the tree of the
# tag in <name>/, its commit in <name>/.commit for a build that asks it
fetch_git() {
  local url=$1 commit=$2 file=$3 tag=$4 name=$5 w rc=1
  shift 5
  w=$(mktemp -d)
  if ! git -c advice.detachedHead=false clone -q --depth 1 --branch "${tag}" "${url}" "${w}/${name}"; then
    echo "ERROR: ${url} ${tag} not cloned"
  elif [ "$(git -C "${w}/${name}" rev-parse HEAD)" != "${commit}" ]; then
    echo "ERROR: ${tag} of ${url} is not commit ${commit}"
  elif ! submodules "${w}/${name}" "$@"; then
    rc=1
  elif ! { echo "${commit}" > "${w}/${name}/.commit" &&
           tar -C "${w}" --exclude=.git --owner=0 --group=0 -czf "${file}" "${name}"; }; then
    echo "ERROR: ${file} not written"
  else
    rc=0
  fi
  rm -rf "${w}"
  return ${rc}
}

# newer <name> <git url> <pinned tag> <glob of its tags>: the newest release
# tag of the glob, told with its commit when newer than the pinned one.
newer() {
  local refs last commit
  refs=$(timeout 60 git ls-remote --tags "$2" "refs/tags/$4" 2>/dev/null)
  if [ -z "${refs}" ]; then
    echo "WARNING: the tags of $2 not read, no update looked for"
    return 0
  fi
  last=$({ sed -n 's%^[0-9a-f]*\trefs/tags/\([^^]*\)$%\1%p' <<< "${refs}" |
           grep -E '[0-9]+\.[0-9]+(\.[0-9]+)?$'; echo "$3"; } | sort -uV | tail -n 1)
  [ "${last}" = "$3" ] && return 0
  commit=$(awk -v t="refs/tags/${last}" '$2 == t || $2 == t "^{}" {c = $1} END {print c}' <<< "${refs}")
  echo "UPDATE: $1 $3 pinned, ${last} upstream, commit ${commit}"
}

HERE_ONLY=""
[ "${1:-}" != "--here" ] || { HERE_ONLY=yes; shift; }
for n in "$@"; do
  printf '%s\n' "${SOURCES[@]}" | grep -q "^${n} " && continue
  echo "FATAL: ${n} is not one of: $(printf '%s\n' "${SOURCES[@]}" | awk '/^[^ ]/ {print $1}' | uniq | xargs)"
  exit 1
done
for s in "${SOURCES[@]}"; do
  read -r -d '' name file tag tags url pin modules <<< "${s}"
  [ $# = 0 ] || [[ " $* " = *" ${name} "* ]] || continue
  url=${url//@/${tag#v}}
  dir=${STORE}/${name}
  out=${dir}/${file}
  if [ -n "${HERE_ONLY}" ]; then
    if [[ ${url} = *.git ]]; then
      [ -s "${out}" ] && [ "$(cat "${dir}/commit" 2>/dev/null)" = "${pin}" ]
    else
      sha_is "${out}" "${pin}"
    fi && continue
    echo "ERROR: ${name} ${tag} is not in the local repo, ${out}: vm_create/get_distro/get_sources.sh ${name} gets it, on a machine with internet"
    RC=1
    continue
  fi
  echo "=== ${url} ${tag} -> ${out}"
  if [[ ${url} = *.git ]]; then
    if [ ! -s "${out}" ] || [ "$(cat "${dir}/commit" 2>/dev/null)" != "${pin}" ]; then
      rm -f "${out}" "${dir}/commit"
      mkdir -p "${dir}" && fetch_git "${url}" "${pin}" "${out}.part" "${tag}" "${name}" ${modules} &&
        mv -f "${out}.part" "${out}" && echo "${pin}" > "${dir}/commit" || RC=1
    fi
  elif ! sha_is "${out}" "${pin}"; then
    rm -f "${out}"
    mkdir -p "${dir}" && fetch_tar "${url}" "${pin}" "${out}.part" && mv -f "${out}.part" "${out}" || RC=1
  fi
  rm -f "${out}.part"
  need "${name}/${file}"
  git=${url%/releases/*}
  [ "${tags}" = "-" ] || newer "${name}" "${git%.git}.git" "${tag}" "${tags}"
done
[ -z "${HERE_ONLY}" ] || exit ${RC}
finish "sources ${*:-all}"
