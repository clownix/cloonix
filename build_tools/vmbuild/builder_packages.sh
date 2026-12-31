#!/bin/bash
# builder_packages.sh - for the official distributions alone, by hand: cloonix
# compiled in a cnt of each distro with the libraries of that distro, by
# build_tools/packages/make_package.sh. The packages of the site are not
# these, doitall.sh makes them of the bundle. Two steps:
#   --create  the images of these cnt, build_<distro>.tar.gz of bulk, once
#             and again when the recipes have changed: <distro>.tar.gz and
#             what the compilation needs, taken from the mirror of this host,
#             10.117.0.1 through a nat
#   --make    this tree compiled in each, side by side, with no network, into
#             ~/cloonix_packages_native/<distro>/, its build.log there
#   ./builder_packages.sh --list                  each one: in bulk or missing
#   ./builder_packages.sh --create                every one missing, side by side
#   ./builder_packages.sh --create rocky alpine   those, when missing
#   ./builder_packages.sh --erase [<distro>...]   erased, to be made again
#   ./builder_packages.sh --make [<distro>...]    the packages, all or those
# A base bulk lacks, or one of trixie or resolute with no apt in it, is made
# first by vm_create/cnt_kvm/doitall.sh --cnt.
# Logs: /tmp/builder_packages-<uid>/<distro>.log
HERE=$(cd "$(dirname "$0")" && pwd)
TREE=$(cd "${HERE}/../.." && pwd)
NET="mito"
BULK="/var/lib/cloonix/bulk"
DISTROS="trixie alpine arch fedora45 resolute rocky leap"
LOGDIR="/tmp/builder_packages-$(id -u)"
usage() { sed -n '2,19p' "$0"; exit ${1:-0}; }
VERB=$1
[ $# -gt 0 ] && shift
NAMES=${*:-${DISTROS}}
for d in ${NAMES}; do
  case " ${DISTROS} " in
    *" ${d} "*) ;;
    *) echo "ERROR unknown distro ${d}, one of: ${DISTROS}"; exit 1 ;;
  esac
done
# the recipes, that say what to install: kept beside each image
NEEDS=$(cd ${TREE}/build_tools/packages && cat make_package.sh cloonix.spec \
        debian/control arch/PKGBUILD alpine/APKBUILD | sha256sum | cut -c1-16)
made() { [ -s ${BULK}/build_$1.tar.gz ] && \
         [ "$(cat ${BULK}/.build_$1.needs 2>/dev/null)" = "${NEEDS}" ]; }
state()
{
  if made $1; then
    printf "  %-26s %6s  %s\n" build_$1 "$(du -h ${BULK}/build_$1.tar.gz | cut -f1)" \
           "$(date -r ${BULK}/build_$1.tar.gz '+%F %T')"
  else
    printf "  %-26s missing, or of an older recipe\n" build_$1
  fi
}
case "${VERB}" in
  --list) for d in ${NAMES}; do state ${d}; done; exit 0 ;;
  --erase) for d in ${NAMES}; do rm -fv ${BULK}/build_${d}.tar.gz ${BULK}/.build_${d}.needs; done; exit 0 ;;
  --create|--make) ;;
  -h|--help) usage ;;
  *) usage 1 ;;
esac

in_cnt() { cloonix cli ${NET} ssh ${name} "$@"; }
# cnt_up <image>: the cnt ${name}
cnt_up()
{
  local tries=0
  cloonix cli ${NET} add cnt ${name} eth=1 $1
  while ! in_cnt "echo" >/dev/null 2>&1; do
    tries=$((tries+1))
    [ ${tries} -lt 60 ] || { echo "${name} never answered"; return 1; }
    sleep 2
  done
}

# net_up [clear]: the net runs, with nothing in it when asked
net_up()
{
  if ! cloonix cli ${NET} dump pid 2>/dev/null | grep -q cloonix_server; then
    cloonix start ${NET}
  elif [ -n "$1" ]; then
    cloonix cli ${NET} del all
  fi
}

# compile <distro>: its package, in out
compile()
{
  local d=$1 name=package_$1 p
  set -ex
  cnt_up build_${d}
  cloonix cli ${NET} scp ${LOGDIR}/sources.tar.gz ${name}:/tmp
  in_cnt "mkdir /tmp/tree && tar xzf /tmp/sources.tar.gz -C /tmp/tree && /tmp/tree/build_tools/packages/make_package.sh /tmp/out"
  for p in $(in_cnt "ls /tmp/out" | tr -d '\r'); do
    cloonix cli ${NET} scp ${name}:/tmp/out/${p} ${OUT}/${d}
  done
  cloonix cli ${NET} del ${name}
}

if [ "${VERB}" = "--make" ]; then
  OUT=${HOME}/cloonix_packages_native
  mkdir -p ${LOGDIR} ${OUT}
  tar czf ${LOGDIR}/sources.tar.gz -C ${TREE} --exclude=./.git .
  net_up
  PIDS=""
  T0=$(date +%s)
  for d in ${NAMES}; do
    rm -rf ${OUT:?}/${d}
    mkdir ${OUT}/${d}
    if made ${d}; then
      ( compile ${d} ) > ${OUT}/${d}/build.log 2>&1 &
      PIDS="${PIDS} $!"
    else
      echo "no build_${d}.tar.gz of this recipe in bulk, ./builder_packages.sh --create ${d}" > ${OUT}/${d}/build.log
      cat ${LOGDIR}/${d}.log >> ${OUT}/${d}/build.log 2>/dev/null
    fi
  done
  wait ${PIDS}
  rm -f ${LOGDIR}/sources.tar.gz
  RC=0
  for d in ${NAMES}; do
    p=$(cd ${OUT}/${d} && ls | grep -v build.log)
    if [ -n "${p}" ]; then
      echo "cloonix_packages_native/${d}/${p} built"
    else
      echo "PACKAGE NOT BUILT ${d}, the end of ${OUT}/${d}/build.log:"
      tail -n 12 ${OUT}/${d}/build.log
      cloonix cli ${NET} del package_${d} >/dev/null 2>&1
      RC=1
    fi
  done
  echo "packages: $(( $(date +%s) - T0 )) s"
  exit ${RC}
fi

# one <distro> <last byte of its address>
one()
{
  local d=$1 name=build_$1 tmp=${BULK}/.build_$1.tar.gz.tmp opts
  set -ex
  cnt_up ${d}
  cloonix cli ${NET} plug ${name} eth0 lan1
  in_cnt "ip link set dev eth0 up; ip addr add 10.117.0.$2/24 dev eth0; ip route add default via 10.117.0.1"
  # the mirror is of this host and may be old: neither signed nor dated
  case ${d} in
    trixie|resolute)
      in_cnt "printf 'Acquire::Check-Valid-Until \"false\";\nAPT::Get::AllowUnauthenticated \"true\";\n' > /etc/apt/apt.conf.d/99mirror" ;;
  esac
  opts=""
  case ${d} in
    alpine) opts="--allow-untrusted"; in_cnt "apk --allow-untrusted add bash" ;;
    leap)
      opts="--no-gpg-checks"
      for t in tar gzip; do
        in_cnt "command -v ${t} || zypper --non-interactive --no-gpg-checks install --no-recommends ${t}"
      done ;;
    fedora45|rocky)
      opts="--nogpgcheck"
      in_cnt "dnf -y --nogpgcheck install tar gzip" ;;
  esac
  cloonix cli ${NET} scp ${LOGDIR}/packages.tar.gz ${name}:/tmp
  in_cnt "mkdir /tmp/tree && tar xzf /tmp/packages.tar.gz -C /tmp/tree && MANAGER_OPTS='${opts}' /tmp/tree/build_tools/packages/make_package.sh --deps && rm -rf /tmp/tree /tmp/packages.tar.gz"
  # 1: a file changed meanwhile, /tmp itself, that receives the archive
  in_cnt "tar --numeric-owner --one-file-system --exclude='./tmp/*' --exclude='./var/cache/*' -C / -czf /tmp/build.tar.gz . || [ \$? = 1 ]"
  cloonix cli ${NET} scp ${name}:/tmp/build.tar.gz ${tmp}
  gzip -t ${tmp}
  mv -f ${tmp} ${BULK}/${name}.tar.gz
  echo ${NEEDS} > ${BULK}/.build_${d}.needs
  cloonix cli ${NET} del ${name}
}

base_ok()
{
  [ -s ${BULK}/$1.tar.gz ] || return 1
  case $1 in
    trixie|resolute) tar tzf ${BULK}/$1.tar.gz | grep -q "usr/bin/apt-get$" ;;
  esac
}

TODO=""
BASES=""
for d in ${NAMES}; do
  made ${d} && continue
  TODO="${TODO} ${d}"
  base_ok ${d} || BASES="${BASES} ${d}"
done
if [ -n "${BASES}" ]; then
  echo "the bases first:${BASES}"
  ${TREE}/vm_create/cnt_kvm/doitall.sh --wait --cnt ${BASES}
  for d in ${BASES}; do
    base_ok ${d} && continue
    echo "ERROR no base ${d}.tar.gz, see /var/log/doitall_cnt_kvm.log"
    TODO=$(echo ${TODO} | tr ' ' '\n' | grep -vx ${d} | tr '\n' ' ')
  done
fi
if [ -n "${TODO}" ]; then
  # asked before any work: is the disk of the mirror there
  TREES=$(echo " ${TODO} " | sed 's/ trixie / trixie trixie-security /; s/ fedora45 / fedora /')
  ${TREE}/vm_create/get_distro/check_www_links.sh --served ${TREES} || exit 1
  mkdir -p ${LOGDIR}
  tar czf ${LOGDIR}/packages.tar.gz -C ${TREE} build_tools/packages cloonix/cloonix_config.py
  net_up clear
  cloonix cli ${NET} add nat nat
  cloonix cli ${NET} plug nat lan1
  PIDS=""
  n=20
  for d in ${TODO}; do
    n=$((n+1))
    ( one ${d} ${n} ) > ${LOGDIR}/${d}.log 2>&1 &
    PIDS="${PIDS} $!"
    echo "build_${d}: ${LOGDIR}/${d}.log"
  done
  wait ${PIDS}
  for d in ${TODO}; do
    made ${d} && continue
    rm -f ${BULK}/.build_${d}.tar.gz.tmp
    echo "ERROR build_${d} not made, the end of ${LOGDIR}/${d}.log:"
    tail -n 12 ${LOGDIR}/${d}.log
  done
  cloonix cli ${NET} del all
fi
RC=0
for d in ${NAMES}; do
  state ${d}
  made ${d} || RC=1
done
exit ${RC}
