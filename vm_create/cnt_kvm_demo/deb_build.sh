#!/bin/bash
# deb_build.sh, sourced by the <program>_build.sh of the programs trixie does
# not carry, beside them in the build root: DEB_NAME the package, W the work
# directory, DEB_DEPENDS the packages no binary loads (python3 of a script).
# step logs a step and stops at the first that fails; deb_pack strips the
# binaries of a package root and makes it one .deb whose Depends are the
# packages of the libraries they load, those of the root left out.

# step <what> <shell command>
step() {
  echo "  ${DEB_NAME}: $1"
  if ! bash -c "$2" > ${W}/step.log 2>&1; then
    echo "ERROR ${DEB_NAME}: $1 failed, the end of its output:"
    tail -n 40 ${W}/step.log
    exit 1
  fi
}

# deb_pack <package root> <version> <section> <out.deb> <summary> <text>
deb_pack() {
  local root=$1 version=$2 section=$3 out=$4 summary=$5 text=$6 f l p owner
  local pkgs="${DEB_DEPENDS:-}" depends
  rm -f ${W}/needed
  touch ${W}/needed
  printf '\177ELF' > ${W}/magic
  for f in $(find ${root} -type f); do
    if head -c 4 ${f} | cmp -s - ${W}/magic; then
      strip --strip-unneeded ${f} || { echo "ERROR: strip ${f}"; exit 1; }
      objdump -p ${f} | awk '$1 == "NEEDED" {print $2}' >> ${W}/needed
    fi
  done
  for l in $(sort -u ${W}/needed); do
    [ -n "$(find ${root} -name "${l}" -print -quit)" ] && continue
    # the x86-64 one: a builder with multilib lists the x32 and i386 first
    p=$(ldconfig -p | awk -v l="${l}" '$1 == l && /x86-64/ {print $NF; exit}')
    [ -n "${p}" ] || { echo "ERROR: ${l} needed by ${DEB_NAME} is in no library path"; exit 1; }
    owner=$(dpkg -S "${p}" 2>/dev/null || dpkg -S "$(readlink -f ${p})" 2>/dev/null)
    [ -n "${owner}" ] || { echo "ERROR: ${p} needed by ${DEB_NAME} belongs to no package"; exit 1; }
    pkgs="${pkgs} ${owner%%:*}"
  done
  depends=$(echo ${pkgs} | tr ' ' '\n' | sort -u | paste -sd, | sed 's/,/, /g')
  mkdir -p ${root}/DEBIAN
  cat > ${root}/DEBIAN/control << EOF
Package: ${DEB_NAME}
Version: ${version}-cloonix
Architecture: amd64
Maintainer: Vincent Perrier and Claude.ai <https://clownix.net>
Depends: ${depends}
Section: ${section}
Priority: optional
Description: ${summary}
$(echo "${text}" | fold -s -w 72 | sed 's/ *$//; s/^/ /')
EOF
  step "dpkg-deb" "dpkg-deb --root-owner-group --build ${root} ${out}"
  echo "  ${DEB_NAME} ${version}: $(du -h ${out} | cut -f1), depends on ${depends}"
}
