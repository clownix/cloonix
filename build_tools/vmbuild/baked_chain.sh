# baked_chain.sh - sourced by top_baked.sh and autotest_common.sh: what the
# chain doitall.sh, distro_baked.sh, baked.sh shares, whatever launched
# each: the wait for a build still running, so that no toy is taken half
# made or not made yet, the check of the local repo, and the one file to
# give back.

# a doitall.sh of a build_tools/vmbuild running, known by the script bash
# reads (fd 255), its directory left meanwhile
building()
{
  local p
  for p in $(pgrep -f 'doitall\.sh'); do
    case "$(readlink /proc/${p}/fd/255 2>/dev/null)" in
      */build_tools/vmbuild/doitall.sh) return 0 ;;
    esac
  done
  return 1
}

# build_awaited <who>: every minute until the build is over, 6 hours at
# most; STOPPING set by the caller ends the wait
build_awaited()
{
  local n=0
  while building && [ -z "${STOPPING}" ]; do
    [ ${n} -eq 0 ] && echo "[$(date '+%F %T')] $1: a doitall.sh builds, its end awaited"
    n=$((n+1))
    if [ ${n} -ge 360 ]; then
      echo "[$(date '+%F %T')] $1: WARNING: the build runs still after 6 hours, the tests start"
      return 0
    fi
    sleep 60
  done
  [ ${n} -gt 0 ] && echo "[$(date '+%F %T')] $1: the build is over"
  return 0
}

# repo_served: the local repo asked for trixie and for what each test
# machine still to make reads; not there, why is said, 1. NO_REPO=1 asks
# nothing.
repo_served()
{
  local here=$(dirname "${BASH_SOURCE[0]}") todo
  [ -z "${NO_REPO}" ] || return 0
  todo=$("${here}/builder_testqcow.sh" --list | \
         sed -n '/ missing \|, old: /s/^ *kvm_autotest_\([a-z0-9]*\)\.qcow2 .*/\1/p' | \
         sed 's/^fedora45$/fedora/')
  "${here}/../../vm_create/get_distro/check_www_links.sh" --served \
    trixie trixie-security ${todo}
}

# repo_there <launcher>: the same before any test runs, which stops there.
# NO_REPO=1 goes on with the machines of bulk as they are.
repo_there()
{
  repo_served && return 0
  echo "FATAL: the local repo is not there, nothing was started. Plug its disk, then the"
  echo "same command again. Without it, some tests skipped:"
  echo "NO_REPO=1 $1"
  return 1
}

# The special toys take turns in the quick runs, one each: special_fresh
# <toy>... gives those of the build of the bundle in ${HOME}, special_next
# <toy>... the one played the longest ago (doitall.sh quick builds it alone),
# special_played <toy>... notes it.
TURNS=${HOME}/cloonix_baked_history/special_toys.txt
special_fresh()
{
  local t
  for t in "$@"; do
    [ ${HOME}/cloonix-${t}-toy.tar.xz -nt ${HOME}/cloonix-bundle.tar.gz ] && echo ${t}
  done
  true
}
special_next()
{
  local t
  for t in "$@"; do
    echo "$(awk -v t=${t} '$2 == t { d = $1 } END { print d + 0 }' ${TURNS} 2>/dev/null) ${t}"
  done | sort -n -s -k1,1 | head -1 | cut -d' ' -f2
}
special_played()
{
  local t
  mkdir -p ${TURNS%/*}
  for t in "$@"; do echo "$(date +%s) ${t}" >> ${TURNS}; done
}

# give_back_name: top_baked, or not_so_top_baked for a quick run alone
give_back_name() { echo ${BAKED_QUICK:+not_so_}top_baked; }

# give_back <log> <tarball>...: ~/top_baked.tar.gz, the one file to give
# back (~/not_so_top_baked.tar.gz, BAKED_QUICK): the tarballs named and
# their *_try1, the log (none: ""), what doitall.sh said
# (cloonix_toys_build.log, cloonix_sizes.txt, cloonix-count.tar.xz) and ~/cloonix_baked_history
# but its runs. By top_baked.sh at its end, by baked.sh and distro_baked.sh
# at theirs when launched by hand (no TOP_BAKED), so that the file is there
# however the chain was run.
give_back()
{
  local log=$1 files="" t f tmp="" out=${HOME}/$(give_back_name).tar.gz
  shift
  for t in "$@"; do
    for f in ${t}_try1.tar.gz ${t}.tar.gz; do
      [ -f ${HOME}/${f} ] && files="${files} ${f}"
    done
  done
  for f in cloonix_baked_history cloonix_toys_build.log cloonix_sizes.txt cloonix-count.tar.xz; do
    [ -e ${HOME}/${f} ] && files="${files} ${f}"
  done
  # a crash somewhere: the debug tables that name its addresses
  for f in ${files}; do
    if tar xOzf ${HOME}/${f} --wildcards "*kerr_kinds.txt" 2>/dev/null | \
       grep -q "ERROR CRASH"; then
      [ -f ${HOME}/cloonix-debug.tar.gz ] && files="${files} cloonix-debug.tar.gz"
      break
    fi
  done
  # the log is still written: a copy of it
  if [ -n "${log}" ]; then
    tmp=$(mktemp -d /tmp/give_back_XXXX)
    cp -f ${log} ${tmp}/
  fi
  if tar czf ${out}.tmp --exclude=cloonix_baked_history/runs \
         --exclude=cloonix_baked_history/sources.tar.gz -C ${HOME} ${files} \
         ${tmp:+-C ${tmp} ${log##*/}}; then
    mv -f ${out}.tmp ${out}
    echo "the one file to give back:"
    echo "${out}"
  else
    rm -f ${out}.tmp
    echo "WARNING: no ${out}, give back:${files}"
  fi
  [ -n "${tmp}" ] && rm -rf ${tmp}
  return 0
}
