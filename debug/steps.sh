# steps.sh - sourced by top_testitall.sh, top_testitalltoy.sh and
# top_testfast.sh: a step that fails is recorded, its nets mended, and the
# run goes on.
#   step <label> <command...>
#   step_loaded <sub>       a sub played with no cpu left: its failure is no
#                           fault yet, its name goes to STEP_AGAIN
#   steps_verdict           the failed steps listed, true when none
#   failed_lines <suite> [rc]
#   steps_times <name>      the duration of every step, against its last pass,
#                           what they left (leftovers.py), then the test
#                           points of the run (points.py)
#   first_list <file>       the names of subs_first or demos_first
#   playing <part>          that part of the suite is asked for
#   playing_first <sub>     that sub of subs_first is asked for
#   quick_tag <name>        <name>, or <name>_quick in a quick run
#   flows_turn, flows_over  the floods of phase 7 one kvm at a time
#   storm_turn              the storms of phase 8 together, after the maxima
STEP_TIMES=""
STEP_FAILS=""
STEP_RC=0
STEP_NETS="nemo mito"
STEP_MENDING=""
STEP_AGAIN=""

# first_list <file>: the names of subs_first or demos_first, one a line
first_list() { grep -v '^#' "$1" | grep .; }

# playing <part>: the parts of a suite named in TESTITALL_PARTS, a space
# list, are those it plays; all of them without it. baked.sh gives each of
# its kvm its own.
#   subs_first  1.1, the subs of the latest work but the radios
#   radios      1.1, those of the radios of that list (radio_sub)
#   demos_first 1.1, its demos
#   specials    1.2, the specialised toys (toy)      docs         2
#   items       3, testitall.py                      subs         4, the others
#   demos       5, the others   toy_demos   those of the specialised toys
#   failures    6     fuzz      6.1   flows     7     loaded    7.1
#   storm       8
playing()
{
  [ -z "${TESTITALL_PARTS}" ] && return 0
  case " ${TESTITALL_PARTS} " in *" $1 "*) return 0 ;; esac
  return 1
}

radio_sub()
{
  case "$1" in
    sub_sat_*|sub_a2b_sat*|sub_lte_*|sub_nr_*|sub_bt*|sub_map*) return 0 ;;
    sub_webshark_sat.py|sub_webshark_lte*|sub_webshark_nr*|sub_webshark_bt*) return 0 ;;
  esac
  return 1
}
playing_first() { if radio_sub "$1"; then playing radios; else playing subs_first; fi; }

# TESTITALL_QUICK=1, the quick run: the same tests, their floods and storms
# shorter, the maxima measured as long as ever (MAX_SECS of testbigflows.py)
if [ -n "${TESTITALL_QUICK}" ]; then
  export TESTBIGFLOWS_SECS=${TESTBIGFLOWS_SECS:-8}
  export TESTBIGFLOWS_LONG=${TESTBIGFLOWS_LONG:-90}
  export TESTSTORM_SECS=${TESTSTORM_SECS:-600}
fi

# quick_tag <name>: the histories of a quick run apart from those of a
# whole one, its steps few
quick_tag() { echo "$1${TESTITALL_QUICK:+_quick}"; }

# flows_turn, flows_over, storm_turn: with TESTITALL_FLOWS_TURN, a directory
# the follow loop of baked.sh watches (autotest_common.sh), the floods of
# phase 7 wait until it grants their turn, no other kvm in its own: the
# figures of one kvm, not of two sharing the host. testbigflows.py gives the
# turn back before a long endurance, which gives no figure: it waits, as the
# storm of phase 8, until no kvm has maxima left to measure, then all run
# together. 4 hours at most, then they run.
turn_wait()
{
  local d=${TESTITALL_FLOWS_TURN} what=$1 t0 n=0
  [ -n "${d}" ] || return 0
  mkdir -p "${d}" && touch "${d}/${what}_asked" || return 0
  t0=$(date +%s)
  while [ ! -e "${d}/${what}_granted" ]; do
    if [ $(( $(date +%s) - t0 )) -ge 14400 ]; then
      echo "      the turn of the ${what} not granted in 4 hours: it runs now"
      return 0
    fi
    [ $(( n % 30 )) -eq 0 ] && \
      echo "      the ${what} waits for the floods of the other kvm: $(( ($(date +%s) - t0) / 60 )) min"
    n=$((n + 1))
    sleep 10
  done
  echo "      the ${what} after $(( ($(date +%s) - t0) / 60 )) min of wait"
  return 0
}
flows_turn() { turn_wait flows; }
storm_turn() { turn_wait storm; }
flows_over()
{
  [ -n "${TESTITALL_FLOWS_TURN}" ] && touch "${TESTITALL_FLOWS_TURN}/flows_over"
  return 0
}

# the client of the tests: CLOONIX_CLIENT when set, the toy's
step_cli()
{
  if [ -n "${CLOONIX_CLIENT}" ]; then
    python3 "${CLOONIX_CLIENT}" "$@"
  else
    cloonix "$@"
  fi
}

# After a failed step, which leaves its nets as they are: each net started
# again when gone, then emptied, so the next step starts from nothing.
nets_mend()
{
  local net w
  for net in ${STEP_NETS}; do
    if ! step_cli cli ${net} dump commands >/dev/null 2>&1; then
      echo "${net} gone: started again"
      if [ -n "${TESTITALL_TOY}" ]; then
        (cd "${TESTITALL_TOY}/${net}" && { ./${net}cmd stop || true; } && ./${net}cmd start)
      else
        ./clean_net.sh ${net}
        cloonix start ${net}
      fi
    fi
    step_cli cli ${net} del all >/dev/null 2>&1 || true
    for w in $(seq 1 90); do
      step_cli cli ${net} dump topo 2>/dev/null | grep -q "(no objects)" && continue 2
      sleep 1
    done
    echo "${net} not empty 90s after a del all"
    return 1
  done
}

# The test points of the programs, looked at each second along the run by
# points.py, told by steps_times. Its directory in the environment:
# testitall.py writes there its checks and the time of its commands.
points_step()
{
  if [ -z "${TESTITALL_POINTS}" ]; then
    export TESTITALL_POINTS=$(mktemp -d /tmp/points_XXXXXX)
    [ -n "${TESTITALL_POINTS}" ] || return 0
    python3 ./points.py --watch ${TESTITALL_POINTS} </dev/null >/dev/null 2>${TESTITALL_POINTS}/err &
  fi
  rm -f ${TESTITALL_POINTS}/check_*
  echo "$1" > ${TESTITALL_POINTS}/step
}

# What the step left on the machine once its items are deleted: said, and the
# step failed for what has no reason to be there (leftovers.py).
nothing_left()
{
  local rc=0
  [ -d "${TESTITALL_POINTS}" ] || return 0
  timeout -k 5 60 python3 ./leftovers.py ${TESTITALL_POINTS}/left "$1" \
    ${STEP_NETS} > ${TESTITALL_POINTS}/left_said 2>&1 || rc=$?
  tee -a ${TESTITALL_POINTS}/left_all < ${TESTITALL_POINTS}/left_said
  [ ${rc} -ne 1 ]
}

# In a subshell under set -e: an exit of a function ends its step only.
# A ctrl-c (130) ends the run.
step()
{
  local label=$1 t rc failed=""
  shift
  points_step "${label}" || true
  [ -f "${TESTITALL_POINTS}/left" ] || nothing_left "a run before this one" || true
  t=$(date +%s)
  set +e
  ( set -e; "$@" )
  rc=$?
  [ ${rc} -eq 130 ] && exit 130
  nothing_left "${label}" || rc="${rc}, leftovers"
  set -e
  [ "${rc}" != 0 ] && failed=" FAILED"
  STEP_TIMES="${STEP_TIMES}$(( $(date +%s) - t )) ${label}${failed}
"
  [ "${rc}" = 0 ] && return 0
  STEP_FAILS="${STEP_FAILS}${label} (exit ${rc})
"
  STEP_RC=1
  echo "STEP FAILED: ${label} (exit ${rc}), the run goes on"
  logger -t KERR-MARK -p user.warning "CLOONIX-FAIL ${label} (exit ${rc})" 2>/dev/null || true
  if [ -z "${STEP_MENDING}" ]; then
    STEP_MENDING=1
    step "${label}: ${STEP_NETS} mended" nets_mend
    STEP_MENDING=""
  fi
}

# step_loaded <sub>: STEP FAILED is said, with what it saw, the verdict of the
# suite waits for the sub played again once the load is gone.
step_loaded()
{
  local fails=${STEP_FAILS} rc=${STEP_RC}
  step "7.1 $1, no cpu left" timeout -k 10 900 python3 ./$1 nemo mito
  if [ "${STEP_FAILS}" != "${fails}" ]; then
    STEP_FAILS=${fails}
    STEP_RC=${rc}
    STEP_AGAIN="${STEP_AGAIN} $1"
  fi
}

# The duration of every step, the longest first, each against the last run
# of <name> it passed, kept in ~/.cache/cloonix/steps_<name>.hist (baked.sh
# carries it from bake to bake): a step past STEP_SLOWER % more, and a
# minute more, is said SLOWER. A step failed is not kept, its time before is.
STEP_SLOWER=50
steps_times()
{
  local hist=${HOME}/.cache/cloonix/steps_$1.hist
  mkdir -p ${hist%/*} && touch ${hist}
  echo
  echo "=========================================================="
  echo "duration of every step, the longest first, against its last pass"
  echo "=========================================================="
  printf "%s" "${STEP_TIMES}" | sort -rn | awk -v hist=${hist} -v pct=${STEP_SLOWER} '
    BEGIN { while ((getline l < hist) > 0) { t = l + 0; sub(/^[0-9]+ /, "", l); before[l] = t } }
    { t = $1 + 0; lab = $0; sub(/^[0-9]+ /, "", lab); key = lab; sub(/ FAILED$/, "", key)
      said = ""
      if ((key in before) && t * 100 > before[key] * (100 + pct) && t - before[key] >= 60)
        said = "  SLOWER, " before[key] "s when it last passed"
      printf "  %5ds %s%s\n", t, lab, said }'
  { printf "%s" "${STEP_TIMES}" | grep -v " FAILED$"
    printf "%s" "${STEP_TIMES}" | awk 'NR == FNR { if (!/ FAILED$/) { sub(/^[0-9]+ /, ""); now[$0] = 1 }; next }
      { l = $0; sub(/^[0-9]+ /, "", l); if (!(l in now)) print }' - ${hist}
  } > ${hist}.new && mv -f ${hist}.new ${hist}
  echo
  echo "=========================================================="
  echo "what the steps left on the machine"
  echo "=========================================================="
  grep . "${TESTITALL_POINTS}/left_all" 2>/dev/null || echo "(nothing)"
  # whatever it finds or not, the run goes to its end
  timeout -k 5 60 python3 ./points.py --table "${TESTITALL_POINTS}" $1 || \
    echo "no test points: points.py ended by $?"
}

steps_verdict()
{
  echo
  echo "=========================================================="
  echo "steps failed"
  echo "=========================================================="
  if [ -z "${STEP_FAILS}" ]; then
    echo "(none)"
    return 0
  fi
  printf "%s" "${STEP_FAILS}" | sed "s/^/  /"
  return 1
}

# The verdict five times over, for a glance at the tail of the log, and its
# mark in the syslog.
failed_lines()
{
  local what="" i
  [ -n "$2" ] && what="exited $2"
  [ -n "${STEP_FAILS}" ] && \
    what="${what:+${what}, }$(printf "%s" "${STEP_FAILS}" | grep -c .) step(s) failed"
  logger -t KERR-MARK "CLOONIX-PHASE $1 FAILED ${what}" 2>/dev/null || true
  echo
  for i in 1 2 3 4 5; do
    echo "FAILED FAILED FAILED  $1 ${what}  FAILED FAILED FAILED"
  done
  echo
}
