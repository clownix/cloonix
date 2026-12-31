#!/bin/bash
# top_testitall.sh - the whole non-regression, short phases first; a step that
# fails is recorded and the run goes on, the failed steps listed at the end.
#   ./top_testitall.sh
#   ./top_testitall.sh start      phase 1 only, the nets up (top_testfast.sh calls it)
# 1 nemo and mito  1.1 the latest features: the subs of subs_first, the
# demos of the transport and housekeeping toys
# 2 doc checks  3 testitall.py
# 4 sub_*.py  5 demo_test.py, the demos then those of the asterisk,
# strongswan, frr, bird, suricata, bind and ovs toys  6 testfailures.py, the fuzz
# 7 testbigflows.py (10 min storm)  7.1 the subs of subs_load with no cpu left
# (load.py, 25 min)  8 teststorm.py (20 min)
# 9 tst_max.sh, the endurance (/tmp/eternal.txt)
# TESTITALL_PARTS="docs flows", only those parts after 1, named in steps.sh:
# baked.sh gives each of its kvm its own, played side by side
# TESTITALL_QUICK=1, the same tests with short floods (steps.sh)
# TESTITALL_DEMO_NETS="nemo mito fido", the nets that play the demos, side
# by side, nemo and mito by default
# At the end, host_state.py: what the host keeps from one launch to the next.
# The start, with the date of the installed build, and each phase are
# CLOONIX-PHASE lines of KERR-MARK in the syslog; at the end run_report.py
# puts there the console, the log of every demo that did not pass and the
# faults of the host with no KERR, as KERR-RUN lines: a grep KERR keeps all.
# What to give back, and the command that makes it, is printed at the start
# and at a failure (handback.sh).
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
same_version /usr/libexec/cloonix/cloonfs/etc/cloonix.cfg
cd "${HERE}"
CONSOLE=/tmp/testitall_console.txt
FAILS=/tmp/demo_fails.txt
SINCE=""
# The console, the logs of the demos that did not pass and the faults of the
# host since the launch, into the syslog as KERR-RUN lines.
report() {
  [ -n "${SINCE}" ] || return 0
  sleep 1
  python3 ./run_report.py --since ${SINCE} ${CONSOLE} $(cat ${FAILS} 2>/dev/null) || true
}
# On a failure the FAILED lines; then, failed or not, the report.
on_exit() {
  local rc=$?
  trap - EXIT
  [ "${rc}" -ne 0 ] && failed_lines top_testitall.sh ${rc}
  report
  if [ "${rc}" -ne 0 ] && [ -n "${SINCE}" ]; then
    handback top_testitall.sh
  fi
  exit "${rc}"
}
trap on_exit EXIT
export TESTBIGFLOWS_LONG=${TESTBIGFLOWS_LONG:-600}
export TESTSTORM_SECS=${TESTSTORM_SECS:-1200}

# one line of the machine at every phase: how it fares over the night
machine_line()
{
  echo "      machine: $(awk '/MemAvailable/{printf "%d MB free", $2/1024}' /proc/meminfo)," \
       "load $(cut -d" " -f1-3 /proc/loadavg)," \
       "bulk $(df -h --output=avail /var/lib/cloonix/bulk 2>/dev/null | tail -1 | tr -d ' ') left," \
       "/tmp $(df -h --output=avail /tmp 2>/dev/null | tail -1 | tr -d ' ') left"
}

# A CLOONIX-PHASE line in the syslog, like those of testitall.py and
# demo_test.py: every KERR after it belongs to that phase. Tagged KERR-MARK,
# a grep KERR keeps it; kerr_triage.py takes it as a marker, not a KERR.
mark()
{
  logger -t KERR-MARK "CLOONIX-PHASE $*" 2>/dev/null || true
}

phase()
{
  echo
  echo "=========================================================="
  echo "$1"
  echo "=========================================================="
  machine_line
  mark "top_testitall.sh $1"
}

# The start of this launch and the build it tests: a syslog kept across
# launches is read from the last such line.
if [ "$1" != "start" ]; then
  BUILT=$(stat -c %y /usr/libexec/cloonix/cloonfs/bin/cloonix-main-server \
          2>/dev/null | cut -d. -f1)
  LAUNCH="top_testitall.sh start $(date '+%F %T'), cloonix-main-server of ${BUILT:-unknown date}"
  # what the run leaves in /tmp is this launch's only
  rm -rf /tmp/testbigflows_max_nemo.txt /tmp/eternal.txt /tmp/soak_*.txt \
         /tmp/demo_log /tmp/demo_skips.txt ${FAILS}
  # the console into a file too, for the report of the end
  export PYTHONUNBUFFERED=1
  exec > >(tee -i ${CONSOLE}) 2>&1
  SINCE=$(date +%s)
  # an endurance of an earlier launch, its shell first: its report is not
  # told inside this launch; its soak goes in phase 1
  if pkill -KILL -f "tst_max(toy)?\.sh" 2>/dev/null; then
    echo "the endurance of an earlier launch was still running: stopped"
  fi
  mark "${LAUNCH}"
  echo "this launch in the syslog: from the line CLOONIX-PHASE ${LAUNCH}"
  handback top_testitall.sh
  python3 ./host_state.py start || true
fi

phase "1. the nets"
# The soak of an earlier launch would file what the clean below removes as
# faults: containers seen dying, a server gone.
if pkill -KILL -f "soak\.py nemo " 2>/dev/null; then
  echo "the soak of an earlier launch was still running on nemo: stopped"
fi
# net_answers <net>: the started net answers a cli within 30 seconds
net_answers() {
  local w
  for w in $(seq 1 150); do
    cloonix cli $1 dump commands >/dev/null 2>&1 && return 0
    sleep 0.2
  done
  echo "$1 started but never answered a cli in 30 seconds."
  exit 1
}
# fido too: demo_test starts it for c2c.py, demos_play for the demos; one
# left running would keep the binaries of an earlier install
./clean_net.sh fido
./fresh_nets.sh || exit 1
[ "$1" = "start" ] && exit 0

# The tests of the latest features first, so they fail in minutes, not
# after the long phases: the list of subs_first, or TESTITALL_SUBS_FIRST
# (space list of sub_*.py), the list of demos_first or TESTITALL_DEMOS_FIRST
# (comma list of demos), then the demos of the transport and housekeeping
# toys. A sub or a demo run here is not run again in 4 or 5.
SUBS_FIRST=${TESTITALL_SUBS_FIRST-"$(first_list subs_first | tr '\n' ' ')"}
DEMOS_FIRST=${TESTITALL_DEMOS_FIRST-"$(first_list demos_first | tr '\n' ',' | sed 's/,$//')"}
# demos_play <arguments of demo_test.py>: on DEMO_NETS, those but nemo and
# mito started for it and stopped after
DEMO_NETS=${TESTITALL_DEMO_NETS:-nemo mito}
demos_play() {
  local net more="" rc=0
  for net in ${DEMO_NETS}; do
    case ${net} in nemo|mito) continue ;; esac
    more="${more} ${net}"
    cloonix start ${net}
    net_answers ${net}
  done
  python3 ./demo_test.py ${DEMO_NETS} "$@" || rc=$?
  for net in ${more}; do
    cloonix stop ${net}
  done
  return ${rc}
}
# toy_demos <toy>: the demos of toy_targz/<toy>_demo, played from the tree
# with the demolib of the tree and the image of that toy in bulk (a SKIP that
# names cnt_<image>.sh when it is not there)
toy_demos() {
  export CLOONIX_DEMO_DIR="${HERE}/../demos"
  demos_play --tree ../toy_targz/$1_demo
}

phase "1.1 the latest features first"
for psub in ${SUBS_FIRST}; do
  playing_first ${psub} || continue
  echo "--- ${psub} ---"
  step "1.1 ${psub}" python3 ./${psub} nemo mito
done
if [ -n "${DEMOS_FIRST}" ] && playing demos_first; then
  step "1.1 demo_test.py --only" demos_play --only "${DEMOS_FIRST}"
fi
if playing toy_demos; then
  for toy in transport housekeeping; do
    step "1.1 the demos of the ${toy} toy" toy_demos ${toy}
  done
fi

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
  step "5 demo_test.py" demos_play ${DEMOS_FIRST:+--skip "${DEMOS_FIRST}"}
fi
if playing toy_demos; then
  phase "5. the demos of the specialised toys"
  # images of bulk: asterisk_trixie, strongswan_trixie, frr_trixie,
  # bird_trixie, suricata_trixie, dns_trixie (bind) and ovs_trixie
  for toy in asterisk strongswan frr bird suricata bind ovs; do
    step "5 the demos of the ${toy} toy" toy_demos ${toy}
  done
fi

if playing failures; then
  phase "6. things going wrong on purpose"
  step "6 testfailures.py" python3 ./testfailures.py nemo mito
fi

if playing fuzz; then
  phase "6.1 garbage to every reader of what comes from outside"
  if command -v clang >/dev/null 2>&1; then
    step "6.1 fuzz.sh" ./fuzz/fuzz.sh 10
  else
    echo "SKIP the fuzz: no clang on this host"
  fi
fi

# when baked.sh runs several kvm, the maxima of 7 one at a time, then the
# endurances and the storms of all of them at once
if playing flows; then
  phase "7. every flow path above its limit"
  flows_turn
  step "7 testbigflows.py" python3 ./testbigflows.py nemo mito
  flows_over
fi
# beside the storms of the other kvm, the host then has no cpu left either.
# A sub that fails here and passes once the load is gone is not a failed step:
# it is told, to be read.
if playing loaded; then
  phase "7.1 the machine with no cpu left"
  storm_turn
  LOADED_END=$(( $(date +%s) + ${LOADED_SECS:-1500} ))
  if cloonix start fido && ( net_answers fido ) && \
     timeout 600 python3 ./load.py fido; then
    for sub in $(first_list subs_load); do
      echo
      if [ $(date +%s) -ge ${LOADED_END} ]; then
        echo "      ${sub} not played, the time of the load is over"
        continue
      fi
      echo "--- ${sub}, no cpu left ---"
      step_loaded ${sub}
    done
  else
    echo "WARNING: no load, nothing played under it"
  fi
  cloonix stop fido || ./clean_net.sh fido || true
  for sub in ${STEP_AGAIN}; do
    echo
    step "7.1 ${sub} again, the load gone" python3 ./${sub} nemo mito
  done
  echo
  echo "      failed with no cpu left, to be read above:${STEP_AGAIN:- none}"
fi
if playing storm; then
  phase "8. flows on a moving target"
  storm_turn
  step "8 teststorm.py" python3 ./teststorm.py nemo mito
fi

echo
echo "=========================================================="
echo "maximum flows of the bundle"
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
echo "what the host keeps from run to run"
echo "=========================================================="
# Written by host_state.py: its reading at the start of this launch, now.
python3 ./host_state.py end || true
steps_times $(quick_tag testitall)
if steps_verdict; then
  echo
  mark "top_testitall.sh OK"
  echo "TESTITALL OK"
fi
# baked.sh, the autotest of build_tools/vmbuild, stops here, no endurance;
# a quick run and one of some parts too.
if [ -n "${TESTITALL_NO_ENDURANCE}" ] || [ -n "${TESTITALL_QUICK}${TESTITALL_PARTS}" ]; then
  exit ${STEP_RC}
fi
trap - EXIT
if [ ${STEP_RC} -ne 0 ]; then
  failed_lines top_testitall.sh
  handback top_testitall.sh
fi
report
phase "9. the endurance: tst_max.sh"
exec ./tst_max.sh
exit
}
