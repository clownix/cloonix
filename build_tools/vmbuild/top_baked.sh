#!/bin/bash
# top_baked.sh - the tests of what doitall.sh made, with nobody there: side
# by side, baked.sh quick on oven, every sub, every demo, short floods and a
# storm, and distro_baked.sh on nemo, the six distros but trixie, some 90
# minutes; then baked.sh long, what the quick run leaves, the special toys,
# the long floods and storm, some 2 hours more, unless the quick run did not
# reach its end or left more than FAILED_MAX (15) failed steps, the same one
# in several kvm counted once. It
# waits first for a doitall.sh of build_tools/vmbuild that still builds.
# Short of memory for six kvm, rocky and leap only, after the quick run.
# Each launcher past its hours (QUICK_HOURS 3, DISTRO_HOURS 4,
# BAKED_HOURS_MAX 12) is stopped as by a ctrl-c, what ran packed; one that
# ran no suite and ended within an hour is tried once more, its first
# tarballs kept as *_try1. It runs in the background from the start: the
# terminal may close.
#   ./top_baked.sh
# Stopped as by a ctrl-c, what ran packed, with the line it prints:
#   kill -INT <its pid>
# At its end, the one file to give back:
#   ~/top_baked.tar.gz   baked_quick_testitall.tar.gz,
#                        baked_quick_testitalltoy.tar.gz,
#                        baked_quick_demos.tar.gz, baked_quick_items.tar.gz,
#                        autotest.tar.gz, and of the long one
#                        baked_testitall.tar.gz, baked_testitalltoy.tar.gz,
#                        baked_toys1.tar.gz, baked_toys2.tar.gz,
#                        their *_try1 if any, top_baked.log,
#                        cloonix_toys_build.log and cloonix_sizes.txt of
#                        doitall.sh, ~/cloonix_baked_history but its runs
# BAKED_QUICK=1, set by not_so_top_baked.sh: the first step alone,
# ~/not_so_top_baked.log and .tar.gz.
# It stops before anything runs when the local repo (apache, 10.117.0.1) does not
# answer: the test machines are made of it. NO_REPO=1 goes on without.
# TOP_BAKED_GO_ON=1: the long baked.sh whatever the quick run gave.
#   TOP_BAKED_GO_ON=1 ./top_baked.sh
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/baked_chain.sh"
NAME=$(give_back_name)
LOG=${HOME}/${NAME}.log
PIDF=${HOME}/.top_baked.pid
LOCK=${HOME}/.top_baked.lock
INPUTS="cloonix-bundle.tar.gz cloonix-toy.tar.xz sources.tar.gz"
# links to them and to the special toys, put back in HOME when one of them is
# moved or erased while the tests run
KEPT=${HOME}/.top_baked_inputs
QUICK_TARBALLS="baked_quick_testitall baked_quick_testitalltoy baked_quick_demos baked_quick_items"
LONG_TARBALLS="baked_testitall baked_testitalltoy baked_toys1 baked_toys2"
TARBALLS="${QUICK_TARBALLS} autotest"
[ -z "${BAKED_QUICK}" ] && TARBALLS="${TARBALLS} ${LONG_TARBALLS}"
# the distros beside the quick run, which plays trixie: the oldest kernels
# first. The memory asked by its four kvm and their two, in MB.
OTHERS="rocky leap alpine arch fedora45 resolute"
OLDEST="rocky leap"
SIX_KVM=38000
# a running launcher: its shell and its path, not a line that names it
LAUNCHERS='^(/[^ ]*/)?(ba)?sh ([^ ]*/)?(distro_)?baked\.sh( |$)'
QUICK_HOURS=${QUICK_HOURS:-3}
DISTRO_HOURS=${DISTRO_HOURS:-4}
BAKED_HOURS_MAX=${BAKED_HOURS_MAX:-12}
FAILED_MAX=${FAILED_MAX:-15}
RETRY_S=3600

if [ "$1" != "--here" ]; then
  [ $# -eq 0 ] || { sed -n '2,34p' "$0"; exit 1; }
  flock -n ${LOCK} true || { echo "FATAL: a top_baked.sh or not_so_top_baked.sh runs already"; exit 1; }
  pgrep -af "${LAUNCHERS}" && { echo "FATAL: a launcher above runs already"; exit 1; }
  if ! building; then
    for f in ${INPUTS}; do
      [ -f ${HOME}/${f} ] || { echo "FATAL: no ${HOME}/${f}"; exit 1; }
    done
  fi
  repo_there ./${NAME}.sh || exit 1
  rm -f ${PIDF}
  # a job of a script ignores SIGINT, which a shell cannot trap then
  setsid nohup env --default-signal=INT,QUIT "${HERE}/top_baked.sh" --here \
    > ${LOG} 2>&1 < /dev/null &
  for i in 1 2 3 4 5 6 7 8 9 10; do [ -s ${PIDF} ] && break; sleep 0.5; done
  echo "${NAME}.sh runs in the background, its log:"
  echo "tail -f ${LOG}"
  echo "to stop it as by a ctrl-c, what ran packed:"
  echo "kill -INT $(cat ${PIDF} 2>/dev/null)"
  exit 0
fi

exec 9> ${LOCK}
flock -n 9 || { echo "FATAL: a top_baked.sh runs already"; exit 1; }
echo $$ > ${PIDF}
# its launchers leave the one file to it
export TOP_BAKED=$$
# job control: a launcher in a process group of its own, SIGINT not
# ignored, as a job of a terminal
set -m
trap '' HUP
STOPPING=""
trap 'STOPPING=1' INT TERM
T0=$(date +%s)
say() { echo "[$(date '+%F %T')] ${NAME}.sh: $*"; }

inputs_keep()
{
  local f
  rm -rf ${KEPT}
  mkdir ${KEPT} || return
  for f in ${INPUTS} cloonix-debug.tar.gz $(cd ${HOME} && ls cloonix-*-toy.tar.xz 2>/dev/null); do
    [ -f ${HOME}/${f} ] && { ln ${HOME}/${f} ${KEPT}/ || cp -p ${HOME}/${f} ${KEPT}/; }
  done
}
inputs_back()
{
  local f
  for f in $(ls ${KEPT} 2>/dev/null); do
    [ -e ${HOME}/${f} ] && continue
    say "WARNING: ${f} has gone from ${HOME} while the tests need it: put back"
    ln ${KEPT}/${f} ${HOME}/ || cp -p ${KEPT}/${f} ${HOME}/
  done
}

# run "<hours> <launcher> ..."...: those launchers side by side, followed
# every 10 s; one past its hours, or all at a stop, SIGINT to its group as
# by a ctrl-c, TERM 15 minutes after, KILL 15 more.
run()
{
  local spec hours launcher more name n=0 i left now rc t0=$(date +%s)
  local pid=() who=() last=() sent=()
  inputs_back
  for spec in "$@"; do
    read -r hours launcher more <<< "${spec}"
    name=${launcher##*/}
    say "${name} starts, ${hours} hour(s) at most"
    if [ $# -eq 1 ]; then
      "${launcher}" < /dev/null 9>&- &
    else
      # the sed outlives the ctrl-c, what the launcher says at its end is
      # told; a command to paste stays at column 0
      "${launcher}" < /dev/null 9>&- > >(trap '' INT TERM; exec sed -u "/^cloonix /!s/^/${name%.sh}: /") 2>&1 &
    fi
    pid[n]=$!
    who[n]=${name}
    last[n]=$(( t0 + hours * 3600 ))
    sent[n]=""
    n=$((n + 1))
  done
  left=${n}
  while [ ${left} -gt 0 ]; do
    left=0
    now=$(date +%s)
    for ((i = 0; i < n; i++)); do
      [ -n "${pid[i]}" ] || continue
      if ! kill -0 ${pid[i]} 2>/dev/null; then
        wait ${pid[i]}
        rc=$?
        say "${who[i]} ended, exit ${rc}, after $(( (now - t0) / 60 )) minute(s)"
        pid[i]=""
        continue
      fi
      left=$((left + 1))
      if [ -z "${sent[i]}" ] && { [ -n "${STOPPING}" ] || [ ${now} -ge ${last[i]} ]; }; then
        say "${who[i]} stopped as by a ctrl-c: $([ -n "${STOPPING}" ] && echo "asked" || echo "past its hours")"
        kill -INT -- -${pid[i]} 2>/dev/null
        sent[i]=${now}
      elif [ -n "${sent[i]}" ] && [ $((now - sent[i])) -ge 1800 ]; then
        kill -KILL -- -${pid[i]} 2>/dev/null
      elif [ -n "${sent[i]}" ] && [ $((now - sent[i])) -ge 900 ]; then
        kill -TERM -- -${pid[i]} 2>/dev/null
      fi
    done
    inputs_back
    [ ${left} -gt 0 ] && sleep 10
  done
}

# ran <tarball>: a suite left its results in it
ran() { tar xzf ${HOME}/$1.tar.gz -O --wildcards '*/home/user/results_outputs.log' 2>/dev/null | grep -q .; }

# worth_long <tarball>...: each went to its end, and they left FAILED_MAX
# failed steps at most in all, one that fails in several of them counted once:
# the others have more to say
worth_long()
{
  local t failed names=""
  for t in "$@"; do
    tar xzf ${HOME}/${t}.tar.gz -O ${t}/baked_info.txt 2>/dev/null | head -1 | \
      grep -q "RESULTS COMPLETE" || { say "${t}: no end of its run"; return 1; }
    names+=$(tar xzf ${HOME}/${t}.tar.gz -O --wildcards '*/home/user/results_outputs.log' 2>/dev/null | \
             sed -n 's/^STEP FAILED: \(.*\) (exit .*/\1/p')$'\n'
  done
  failed=$(sort -u <<< "${names}" | grep -c .)
  say "the quick run went to its end, ${failed} failed step(s)"
  [ ${failed} -le ${FAILED_MAX} ]
}

# step "<hours> <launcher> <tarballs>"...: run, then once more those that ran
# no suite, all over within RETRY_S, their first tarballs kept as
# <name>_try1.tar.gz
step()
{
  local spec hours launcher tars t any again=() t0=$(date +%s)
  run "$@"
  for spec in "$@"; do
    read -r hours launcher tars <<< "${spec}"
    any=""
    for t in ${tars}; do ran ${t} && any=1; done
    [ -z "${any}" ] && [ -z "${STOPPING}" ] && [ $(( $(date +%s) - t0 )) -lt ${RETRY_S} ] || continue
    say "${launcher##*/} ran no suite: once more"
    for t in ${tars}; do
      [ -f ${HOME}/${t}.tar.gz ] && mv -f ${HOME}/${t}.tar.gz ${HOME}/${t}_try1.tar.gz
    done
    again+=("${spec}")
  done
  [ ${#again[@]} -eq 0 ] || run "${again[@]}"
}

if [ -n "${BAKED_QUICK}" ]; then
  say "baked.sh quick beside distro_baked.sh, pid $$"
else
  say "baked.sh quick beside distro_baked.sh, then the long baked.sh, pid $$"
fi
build_awaited ${NAME}.sh
missing=""
for f in ${INPUTS}; do [ -f ${HOME}/${f} ] || missing="${missing} ${f}"; done
if [ -n "${missing}" ]; then
  say "FATAL: missing in ${HOME}:${missing}"
  STOPPING=1
else
  inputs_keep
  ( cd ${HOME} && md5sum ${INPUTS} && ls -l --time-style=+%F_%T ${INPUTS} )
  # doitall.sh <target> leaves the others as an earlier build made them; a
  # quick run takes a special toy of this build only
  old=$(cd ${HOME} && for f in cloonix-bundle.tar.gz \
                               $([ -n "${BAKED_QUICK}" ] && echo cloonix-toy.tar.xz || ls cloonix-*toy.tar.xz); do
          [ ${f} -ot sources.tar.gz ] && echo -n " ${f}"
        done)
  [ -n "${old}" ] && \
    say "WARNING: older than sources.tar.gz, not built from them?${old}"
fi
# the toys doitall.sh could not build, said here and given back with what
# they said: their steps of the toy suite fail, the rest runs
TOYS_LOG=cloonix_toys_build.log
if [ -f ${HOME}/${TOYS_LOG} ]; then
  # a toy: its section, ended by "exit <status>" of its creation
  bad=$(awk 'function end() { if (t != "" && x != "0") print t }
             /^=== create_/ { end(); t = $2; x = "none" }
             /^exit [0-9]+$/ { x = $2 }
             END { end() }' ${HOME}/${TOYS_LOG} | \
        sed 's/^create_\(.*\)_toy_targz\.sh$/\1/' | tr '\n' ' ')
  [ -n "${bad}" ] && say "WARNING: toys not built by doitall.sh: ${bad}see ${TOYS_LOG}"
  # the tarballs that grew past the build before, cloonix to stay light
  grep "^WARNING: .* grew " ${HOME}/${TOYS_LOG} | while read -r l; do say "${l}"; done
fi
# the machine of the deep test, made again when builder_testqcow.sh has more
# to put in it; the old one is kept when that fails, some steps skipped
if [ -z "${STOPPING}${NO_REPO}" ]; then
  "${HERE}/builder_testqcow.sh" --create trixie < /dev/null 9>&- || \
    say "WARNING: the machine of trixie not made again, the tests play the one of bulk"
fi
# only the tarballs of this chain in the one file
for t in ${TARBALLS}; do rm -f ${HOME}/${t}.tar.gz ${HOME}/${t}_try1.tar.gz; done
rm -f ${HOME}/${NAME}.tar.gz
# the quick run in the environment of its step only
if [ -z "${STOPPING}" ]; then
  have=$(awk '/^MemAvailable/ { print int($2 / 1024) }' /proc/meminfo)
  quick="${QUICK_HOURS} ${HERE}/baked.sh ${QUICK_TARBALLS}"
  distros="${DISTRO_HOURS} ${HERE}/distro_baked.sh autotest"
  if [ ${have} -ge ${SIX_KVM} ]; then
    BAKED_QUICK=1 BAKED_DISTROS="${OTHERS}" step "${quick}" "${distros}"
  else
    say "WARNING: ${have} MB of memory free, ${SIX_KVM} asked by six kvm: distro_baked.sh after, ${OLDEST} only"
    BAKED_QUICK=1 step "${quick}"
    [ -z "${STOPPING}" ] && BAKED_DISTROS="${OLDEST}" step "${distros}"
  fi
fi
if [ -z "${STOPPING}" ] && [ -z "${BAKED_QUICK}" ]; then
  if worth_long ${QUICK_TARBALLS}; then
    say "the long baked.sh"
    go=1
  elif [ -n "${TOP_BAKED_GO_ON}" ]; then
    say "WARNING: TOP_BAKED_GO_ON: the long baked.sh all the same"
    go=1
  else
    say "no long baked.sh"
    go=""
  fi
  [ -n "${go}" ] && step "${BAKED_HOURS_MAX} ${HERE}/baked.sh ${LONG_TARBALLS}"
fi

say "$(( ($(date +%s) - T0) / 60 )) minutes in all"
echo "=========================================================="
for t in ${TARBALLS}; do
  if [ "${t}" = "autotest" ]; then
    tar xzf ${HOME}/autotest.tar.gz -O autotest/summary.txt 2>/dev/null
  else
    tar xzf ${HOME}/${t}.tar.gz -O ${t}/baked_info.txt 2>/dev/null | head -1
  fi
done
echo "=========================================================="
give_back ${LOG} ${TARBALLS}
rm -rf ${KEPT}
rm -f ${PIDF}
exit 0
}
