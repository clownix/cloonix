#!/bin/bash
# top_testitalltoy.sh - testitall on two toys, nemo and mito, from the tar.xz.
#   ./top_testitalltoy.sh [cloonix-toy.tar.xz]     the whole run, then the endurance
#   ./top_testitalltoy.sh start [cloonix-toy.tar.xz]  make and start the toys only
#   ./top_testitalltoy.sh run <command...>                one test on the running toys
#   ./top_testitalltoy.sh env                             the exports, for: eval $(./top_testitalltoy.sh env)
#   ./top_testitalltoy.sh stop                            stop the toys
# Default: the newest ${HOME}/cloonix-toy.tar.xz; phases 1.1 to 9 of
# top_testitall.sh (TESTITALL_NO_ENDURANCE=1: not 9, the toys stopped),
# and in 1.2 every specialised toy as delivered,
# ${HOME}/cloonix-<name>-toy.tar.xz, its demos on its self_rootfs;
# TESTITALL_SPECIALS="lte", those toys only; TESTITALL_PARTS and
# TESTITALL_QUICK as in top_testitall.sh, a quick run with its floods of 7
# right after 1.1, before those of the bundle beside it;
# /dev/kvm, vhost-net and net/tun must be read-write.
# No image of bulk is taken: every container on self_rootfs, the root of the
# toy, no kvm, a demo on an image of bulk a SKIP (TESTITALL_TOY of
# testitall.py), so vm_create/allbulk.sh --go may rebuild bulk beside it.
# The KERR of every toy, ~/cloonix_kerr/<net>.log, are copied into
# /var/log/syslog as KERR-TOY lines, beside the CLOONIX-PHASE lines of KERR-MARK; at the end
# run_report.py puts there the console, the log of every demo that did not
# pass, the init-starter logs of the toys and the faults of the host
# with no KERR, as KERR-RUN lines: a grep KERR of /var/log/syslog has it all.
# A step that fails is recorded and the run goes on, the failed steps listed
# at the end. What to give back, and the command that makes it, is printed at
# the start and at a failure (handback.sh).
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/handback.sh"
. "${HERE}/steps.sh"
# the tests of this tree on a cloonix of another version fail on what one
# lacks: the cloonix tested must be the one of this tree
same_version() {
  local tree inst
  tree=$(grep -m1 '^CLOONIX_VERSION=' "${HERE}/../cloonix/cloonix_config.py" | cut -d= -f2)
  inst=$(grep -m1 '^CLOONIX_VERSION=' "$1" 2>/dev/null | cut -d= -f2)
  if [ "${tree}" != "${inst}" ]; then
    echo "the cloonix tested is version ${inst:-unknown} ($1),"
    echo "these tests are those of version ${tree}: install the cloonix of this tree"
    exit 1
  fi
}
cd "${HERE}"

VERB="all"
case "$1" in
  start|run|env|stop) VERB=$1; shift ;;
esac
TOYDIR=${TESTITALLTOY_DIR:-${HOME}/testitalltoy}
export TESTBIGFLOWS_LONG=${TESTBIGFLOWS_LONG:-600}
export TESTSTORM_SECS=${TESTSTORM_SECS:-1200}
# the maxima of the toys against those of earlier toy runs, not the bundle's
export TESTBIGFLOWS_HIST=${TESTBIGFLOWS_HIST:-${HOME}/.cache/cloonix/testbigflows_toy_nemo.hist}
NETS="nemo mito"
# the net of the specialised toys of phase 1.2, one at a time
SPECIAL_NET="fido"
SPECIALS="ovs asterisk strongswan frr bird suricata bind transport housekeeping sat lte wifi"
SPECIALS=${TESTITALL_SPECIALS-${SPECIALS}}
SPECIAL_DIR=""

# toys_env [toy dir]: the exports of the tests, for the toy of that directory,
# default the nemo toy.
toys_env() {
  local dir=${1:-${TOYDIR}/nemo}
  export TESTITALL_TOY="${TOYDIR}"
  # setup.sh wrote which user namespace the toy got: with the single mapping
  # setgroups is denied inside and the daemons that drop privileges die at
  # start, so the demos running them are skipped, with the reason.
  IDMAP=$(head -c 6 "${dir}/config/idmap" 2>/dev/null)
  if [ "${IDMAP}" != "subuid" ]; then
    export TESTITALL_TOY_SINGLE_IDMAP=1
    echo "the toy runs with the single uid mapping: setgroups is denied inside," >&2
    echo "the demos of daemons that drop privileges are skipped (see setup.sh above)" >&2
  fi
  export CLOONIX_CLIENT="${dir}/bin/cloonix"
  export TESTITALL_CFG="${dir}/rootfs/cloonix/cloonfs/etc/cloonix.cfg"
  export CLOONIX_DEMO_DIR="${dir}/rootfs/cloonix/cloonfs/share/cloonix/demos"
  export TESTITALL_SYSLOG="${dir}/rootfs/cloonix/cloonfs/var/log/syslog"
  CLI="python3 ${CLOONIX_CLIENT}"
}

# rm_tree <dir>: with the subuid mapping, files an inner container wrote in
# a toy belong to subuids: only a namespace of the same map can erase them.
rm_tree() {
  [ -e "$1" ] || return 0
  unshare --map-root-user --map-auto rm -rf "$1" 2>/dev/null || rm -rf "$1"
  if [ -e "$1" ]; then
    echo "$1 cannot be erased: unshare --map-root-user --map-auto rm -rf $1"
    exit 1
  fi
}

# toy_make <tar.xz> <dir> <net>: the toy unpacked into dir, used from there
# (setup.sh reads pwd), set up for net.
toy_make() {
  local top
  mkdir -p "$2"
  tar xf "$1" -C "$2"
  top=$(ls -d "$2"/cloonix-*toy 2>/dev/null | head -1)
  if [ -z "${top}" ]; then
    echo "$1 holds no cloonix-*toy directory"
    exit 1
  fi
  mv "${top}"/* "${top}"/.[!.]* "$2/" 2>/dev/null || true
  rmdir "${top}"
  if [ "$3" = mito ]; then
    # one toy is moved once set up: its first start sets it to its new place
    mv "$2" "$2_before"
    (cd "$2_before" && ./setup.sh $3)
    mv "$2_before" "$2"
  else
    (cd "$2" && ./setup.sh $3)
  fi
  if [ ! -x "$2/$3cmd" ]; then
    echo "setup.sh $3 made no $3cmd in $2"
    exit 1
  fi
}

# toy_tools <dir>: the root of the toy holds what the tests run in its
# containers, TEST_TOOLS of rootfs_targz_store.sh; a toy made from an older
# base does not.
toy_tools() {
  local t tools miss=""
  tools=$(sed -n 's/^TEST_TOOLS="\(.*\)"$/\1/p' "${HERE}/../build_tools/vmbuild/rootfs_targz_store.sh")
  if [ -z "${tools}" ]; then
    echo "no TEST_TOOLS in ${HERE}/../build_tools/vmbuild/rootfs_targz_store.sh"
    exit 1
  fi
  for t in ${tools}; do
    [ -e "$1/rootfs/cloonix/cloonfs/bin/${t}" ] || \
      [ -e "$1/rootfs/cloonix/cloonfs/sbin/${t}" ] || miss="${miss} ${t}"
  done
  if [ -n "${miss}" ]; then
    echo "the toy lacks what the tests run in a container:${miss}"
    echo "its cloonfs comes from an older trixie_base_rootfs.tar.gz: rootfs_targz_store.sh,"
    echo "then the bundle and the toys made again"
    exit 1
  fi
}

# toy_answers <net>: the started toy answers a cli within 30 seconds.
toy_answers() {
  local w
  for w in $(seq 1 30); do
    if ${CLI} cli $1 dump commands >/dev/null 2>&1; then
      return 0
    fi
    sleep 1
  done
  echo "the toy $1 started but never answered a cli in 30 seconds."
  exit 1
}

# A CLOONIX-PHASE line in the syslog, tagged KERR-MARK as in top_testitall.sh.
mark()
{
  logger -t KERR-MARK "CLOONIX-PHASE $*" 2>/dev/null || true
}

# Every KERR of the toys into /var/log/syslog, as they come: setup.sh makes
# every toy copy them into its file of the host, ~/cloonix_kerr/<net>.log.
# One tail per file: a line written in two pieces is not cut by another's.
TOYLOG_PIDS=""
toylog_start() {
  local net
  for net in ${NETS} ${SPECIAL_NET}; do
    ( tail -q -n0 -F ${HOME}/cloonix_kerr/${net}.log 2>/dev/null | \
        logger -t KERR-TOY --size 4096 2>/dev/null ) &
    TOYLOG_PIDS="${TOYLOG_PIDS} $!"
  done
}
toylog_stop() {
  local pid
  if [ -n "${TOYLOG_PIDS}" ]; then
    # what the stopped toys said last reaches the syslog first
    sleep 2
    for pid in ${TOYLOG_PIDS}; do
      pkill -P ${pid} 2>/dev/null || true
      kill ${pid} 2>/dev/null || true
    done
    TOYLOG_PIDS=""
  fi
}

stop_toys() {
  echo
  echo "=========================================================="
  echo "the two toys stopped"
  echo "=========================================================="
  for net in ${NETS}; do
    (cd "${TOYDIR}/${net}" && ./${net}cmd stop) || true
  done
  if [ -n "${SPECIAL_DIR}" ]; then
    (cd "${SPECIAL_DIR}" && ./${SPECIAL_NET}cmd stop) || true
  fi
}

CONSOLE=/tmp/testitalltoy_console.txt
FAILS=/tmp/demo_fails.txt
SINCE=""
# The syslog of each toy, for run_report.py: --syslog <toy> <file>
toy_syslogs() {
  local f
  for f in ${TOYDIR}/*/rootfs/cloonix/cloonfs/var/log/syslog; do
    [ -f "${f}" ] && echo "--syslog $(basename ${f%%/rootfs/*}) ${f}"
  done
}
# The console, the logs of the demos that did not pass, those of the toys and
# the faults of the host and of the toys since the launch, into the syslog as
# KERR-RUN lines.
report() {
  [ -n "${SINCE}" ] || return 0
  sleep 1
  python3 ./run_report.py --since ${SINCE} $(toy_syslogs) \
    ${CONSOLE} $(cat ${FAILS} 2>/dev/null) \
    --tail 200 $(ls ${TOYDIR}/*/rootfs/root/cloonix-init-starter.log 2>/dev/null) || true
}

# Stop the toys, on a failure the FAILED lines; then, failed or not, the
# report.
on_exit() {
  local rc=$?
  trap - EXIT
  stop_toys
  toylog_stop
  [ "${rc}" -ne 0 ] && failed_lines top_testitalltoy.sh ${rc}
  report
  if [ "${rc}" -ne 0 ] && [ -n "${SINCE}" ]; then
    handback top_testitalltoy.sh "${TOYDIR}"
  fi
  exit "${rc}"
}

case "${VERB}" in
  env)
    toys_env
    for v in TESTITALL_TOY CLOONIX_CLIENT TESTITALL_CFG CLOONIX_DEMO_DIR TESTITALL_SYSLOG TESTITALL_TOY_SINGLE_IDMAP; do
      [ -n "${!v}" ] && echo "export ${v}=${!v}"
    done
    exit 0 ;;
  run)
    if [ ! -x "${TOYDIR}/nemo/nemocmd" ]; then
      echo "no toys in ${TOYDIR}: ./top_testitalltoy.sh start first"
      exit 1
    fi
    toys_env
    exec "$@" ;;
  stop)
    stop_toys
    exit 0 ;;
esac

TARGZ=${1:-$(ls -t ${HOME}/cloonix-toy.tar.xz 2>/dev/null | head -1)}
if [ -z "${TARGZ}" ] || [ ! -f "${TARGZ}" ]; then
  echo "no cloonix-toy.tar.xz in ${HOME} and none given"
  exit 1
fi

# one line of the machine at every phase: how it fares over the night
machine_line()
{
  echo "      machine: $(awk '/MemAvailable/{printf "%d MB free", $2/1024}' /proc/meminfo)," \
       "load $(cut -d" " -f1-3 /proc/loadavg)," \
       "bulk $(df -h --output=avail /var/lib/cloonix/bulk 2>/dev/null | tail -1 | tr -d ' ') left," \
       "/tmp $(df -h --output=avail /tmp 2>/dev/null | tail -1 | tr -d ' ') left"
}

if [ "${VERB}" = "all" ]; then
  BUILT=$(stat -c %y "${TARGZ}" 2>/dev/null | cut -d. -f1)
  LAUNCH="top_testitalltoy.sh start $(date '+%F %T'), ${TARGZ} of ${BUILT:-unknown date}"
  # what the run leaves in /tmp is this launch's only
  rm -rf /tmp/testbigflows_max_nemo.txt /tmp/eternal_toy.txt /tmp/soak_*.txt \
         /tmp/demo_log /tmp/demo_skips.txt /tmp/test_skips.txt ${FAILS}
  # the console into a file too, for the report of the end
  export PYTHONUNBUFFERED=1
  exec > >(tee -i ${CONSOLE}) 2>&1
  SINCE=$(date +%s)
  # an endurance of an earlier launch, its shell first: its report is not
  # told inside this launch
  if pkill -KILL -f "tst_max(toy)?\.sh" 2>/dev/null; then
    echo "the endurance of an earlier launch was still running: stopped"
  fi
  pkill -KILL -f "soak\.py nemo " 2>/dev/null || true
  trap on_exit EXIT
  mark "${LAUNCH}"
  echo "this launch in the syslog: from the line CLOONIX-PHASE ${LAUNCH}"
  handback top_testitalltoy.sh "${TOYDIR}"
fi
echo "=========================================================="
echo "1. the toys, from ${TARGZ}"
echo "=========================================================="
machine_line
mark "top_testitalltoy.sh 1. the toys, from ${TARGZ}"
# A bundle net answers the installed client, a previous toy has its cmd, the
# rest is found by process name: the main server and the bundle's proxymous
# carry the net last, the toy's proxymous and container init have it in their name.
net_procs() {
  pgrep -f "cloonix-main-server .* $1\$|cloonix-proxymous .* $1\$|cloonix-proxymous-$1|cloonix-init-${USER}-$1" 2>/dev/null || true
}
# free_nets <net>...: nothing of those nets left, whatever ran them.
free_nets() {
  local net w left
  for net in "$@"; do
    if command -v cloonix >/dev/null 2>&1; then
      cloonix stop ${net} >/dev/null 2>&1 || true
    fi
    if [ -x "${TOYDIR}/${net}/${net}cmd" ]; then
      "${TOYDIR}/${net}/${net}cmd" stop >/dev/null 2>&1 || true
    fi
  done
  # A kill unwinds the net: guests, mounts, then the server and its proxymous
  # go, and the bundle's share directory with them. Wait for that, and only
  # then take what is left by force.
  for net in "$@"; do
    for w in $(seq 1 40); do
      if [ -z "$(net_procs ${net})" ] && [ ! -d "/dev/shm/cloonix_${net}" ]; then
        break
      fi
      sleep 1
    done
    left=$(net_procs ${net})
    if [ -n "${left}" ]; then
      echo "${net}: still there 40s after the kill, killing: $(echo ${left})"
      kill -9 ${left} 2>/dev/null || true
      sleep 2
    fi
    if [ -n "$(net_procs ${net})" ]; then
      echo "a process of ${net} will not die: $(ps -o pid,args -p $(net_procs ${net} | tr '\n' ',' | sed 's/,$//'))"
      exit 1
    fi
    rm -rf "/dev/shm/cloonix_${net}"
  done
}
free_nets ${NETS} ${SPECIAL_NET}

rm_tree "${TOYDIR}"
mkdir -p "${TOYDIR}"
if [ "${VERB}" = "all" ]; then
  toylog_start
fi
for net in ${NETS}; do
  toy_make "${TARGZ}" "${TOYDIR}/${net}" ${net}
done
toy_tools "${TOYDIR}/nemo"

for net in ${NETS}; do
  (cd "${TOYDIR}/${net}" && ./${net}cmd start)
done

toys_env
for net in ${NETS}; do
  toy_answers ${net}
done

# A kernel can starve what runs outside a busy cgroup: where each side is.
echo "cgroups, proxymous beside its toy (kernel $(uname -r)):"
for p in $(pgrep -f "cloonix-proxymous-|cloonix-main-server"); do
  echo "  $(tr '\0' ' ' < /proc/${p}/cmdline | cut -c1-70)  $(cat /proc/${p}/cgroup)"
done

if [ "${VERB}" = "start" ]; then
  echo
  echo "the two toys run; tests on them:  ./top_testitalltoy.sh run ./testfailures.py nemo mito"
  echo "or in this shell:                  eval \$(./top_testitalltoy.sh env)"
  echo "when done:                         ./top_testitalltoy.sh stop"
  exit 0
fi
same_version "${TESTITALL_CFG}"
# The tests of the latest features first, as in top_testitall.sh: the list
# of subs_first, or TESTITALL_SUBS_FIRST (space list of sub_*.py), of
# demos_first, or TESTITALL_DEMOS_FIRST (comma list of demos). A sub or a
# demo run here is not run again in 4 or 5.
SUBS_FIRST=${TESTITALL_SUBS_FIRST-"$(first_list subs_first | tr '\n' ' ')"}
DEMOS_FIRST=${TESTITALL_DEMOS_FIRST-"$(first_list demos_first | tr '\n' ',' | sed 's/,$//')"}
# phase <title>: its lines and its mark in the syslog
phase() {
  echo
  echo "=========================================================="
  echo "$1"
  echo "=========================================================="
  machine_line
  mark "top_testitalltoy.sh $1"
}
# The floods, one kvm at a time when baked.sh runs several (flows_turn): the
# paths that go through the proxymous of the toy, out of its user namespace,
# the lan as the reference; the bundle takes them all. A quick run takes them
# first, while the bundle plays its subs; a long one the airs too.
[ -n "${TESTITALL_QUICK}" ] || AIRS="airs|"
export TESTBIGFLOWS_ONLY=${TESTBIGFLOWS_ONLY-"lan tcp|scp under|ssh stdin|c2c tcp|a2b above|nat above|${AIRS}everything|memory"}
floods() {
  phase "7. every flow path above its limit"
  flows_turn
  step "7 testbigflows.py" python3 ./testbigflows.py nemo mito
  flows_over
}
if [ -n "${TESTITALL_QUICK}" ] && playing flows; then
  floods
fi

phase "1.1 the latest features first"
for psub in ${SUBS_FIRST}; do
  playing_first ${psub} || continue
  echo "--- ${psub} ---"
  step "1.1 ${psub}" python3 ./${psub} nemo mito
done
if [ -n "${DEMOS_FIRST}" ] && playing demos_first; then
  step "1.1 demo_test.py --only" python3 ./demo_test.py nemo mito --only "${DEMOS_FIRST}"
fi

# Every specialised toy as delivered, one at a time on SPECIAL_NET beside the
# two toys: its demos on its self_rootfs, the image merged into its root.
special_toy() {
  local tarxz="${HOME}/cloonix-$1-toy.tar.xz"
  if [ ! -f "${tarxz}" ]; then
    echo "${tarxz} missing, build it:"
    echo "cd $(cd ${HERE}/../toy_targz && pwd) && ./create_$1_toy_targz.sh"
    exit 1
  fi
  toy_make "${tarxz}" "${SPECIAL_DIR}" ${SPECIAL_NET}
  (cd "${SPECIAL_DIR}" && ./${SPECIAL_NET}cmd start)
  toys_env "${SPECIAL_DIR}"
  same_version "${TESTITALL_CFG}"
  toy_answers ${SPECIAL_NET}
  python3 ./demo_test.py ${SPECIAL_NET} --tree "${CLOONIX_DEMO_DIR}"
}
# The lines its page says to type first, with nothing of the environment of
# the tests: what they say has no error of python nor of the system in it.
special_first() {
  local out=/tmp/special_first.txt rc=0
  toys_env "${SPECIAL_DIR}"
  ${CLI} cli ${SPECIAL_NET} del all
  (cd "${SPECIAL_DIR}" && unset CLOONIX_DEMO_DIR && ./bin/cloonix try) \
    < /dev/null > ${out} 2>&1 || rc=$?
  # its exercises are in the plain toy, which it says, a refusal
  (cd "${SPECIAL_DIR}" && ./bin/cloonix learn < /dev/null >> ${out} 2>&1) || true
  [ ${rc} -eq 0 ] && grep -q "are in the plain toy" ${out} && \
    ! grep -nE "Errno|Traceback|get trixie" ${out} && return 0
  cat ${out}
  return 1
}
# the specialised toy stopped, its net freed, its tree erased
special_clear() {
  local rc=0
  if [ -x "${SPECIAL_DIR}/${SPECIAL_NET}cmd" ]; then
    (cd "${SPECIAL_DIR}" && ./${SPECIAL_NET}cmd stop) || rc=1
  fi
  free_nets ${SPECIAL_NET}
  rm_tree "${SPECIAL_DIR}"
  return ${rc}
}
phase "1.2 the specialised toys, each as delivered: ${SPECIALS}"
for name in $(playing specials && echo ${SPECIALS}); do
  echo
  echo "--- cloonix-${name}-toy, ${SPECIAL_NET} ---"
  SPECIAL_DIR="${TOYDIR}/special_${name}"
  step "1.2 cloonix-${name}-toy" special_toy ${name}
  step "1.2 cloonix-${name}-toy first lines" special_first
  step "1.2 cloonix-${name}-toy cleared" special_clear
  SPECIAL_DIR=""
done
if playing docs; then
  phase "2. the docs and the tree"
  step "2 check_tree.sh" ./check_tree.sh
fi

if playing items; then
  phase "3. every item, on nemo with mito as the peer"
  step "3 testitall.py" python3 ./testitall.py nemo mito
fi

if playing subs; then
  phase "4. one feature at a time: the sub tests"
  for sub in ./sub_*.py; do
    case " ${SUBS_FIRST} " in *" ${sub#./} "*) continue ;; esac
    echo
    step "4 ${sub#./}" python3 ${sub} nemo mito
  done
fi

if playing demos; then
  phase "5. every demo"
  # those of the specialised toys were played on their own toys in 1.2
  step "5 demo_test.py" python3 ./demo_test.py nemo mito ${DEMOS_FIRST:+--skip "${DEMOS_FIRST}"}
fi

if playing failures; then
  phase "6. things going wrong on purpose"
  step "6 testfailures.py" python3 ./testfailures.py nemo mito
fi

if [ -z "${TESTITALL_QUICK}" ] && playing flows; then
  floods
fi
if playing storm; then
  phase "8. flows on a moving target"
  storm_turn
  step "8 teststorm.py" python3 ./teststorm.py nemo mito
fi

echo
echo "=========================================================="
echo "maximum flows of the toy"
echo "=========================================================="
# Written by testbigflows.py (phase 7): the maximum of every device.
cat /tmp/testbigflows_max_nemo.txt 2>/dev/null || echo "(no maximum flows: testbigflows.py did not finish)"

echo
echo "=========================================================="
echo "demos skipped"
echo "=========================================================="
# Written by demo_test.py, one line per SKIP, with its reason; a CLOONIX-SKIP
# warning in the syslog too.
cat /tmp/demo_skips.txt 2>/dev/null || echo "(none: every demo played)"

echo
echo "=========================================================="
echo "tests skipped"
echo "=========================================================="
# Written by testitall.py for every test, one line per SKIP, with its reason.
cat /tmp/test_skips.txt 2>/dev/null || echo "(none: every test made)"
steps_times $(quick_tag testitalltoy)
if steps_verdict; then
  echo
  mark "top_testitalltoy.sh OK"
  echo "TESTITALLTOY OK"
fi
# baked.sh, the autotest of build_tools/vmbuild, stops here, no endurance;
# a quick run and one of some parts too.
if [ -n "${TESTITALL_NO_ENDURANCE}" ] || [ -n "${TESTITALL_QUICK}${TESTITALL_PARTS}" ]; then
  exit ${STEP_RC}
fi
if [ ${STEP_RC} -ne 0 ]; then
  failed_lines top_testitalltoy.sh
  handback top_testitalltoy.sh "${TOYDIR}"
fi
report
echo
echo "=========================================================="
echo "9. the endurance: tst_maxtoy.sh"
echo "=========================================================="
mark "top_testitalltoy.sh 9. the endurance: tst_maxtoy.sh"
# It makes the toys again; the copy of their KERR into the syslog goes on.
trap - EXIT
exec ./tst_maxtoy.sh
exit
}
