#!/bin/bash
# distro_baked.sh [<distro>...] - the installation and a fast
# non-regression of what doitall.sh made, on every distro, to catch what a
# distro breaks: for each, two kvm of nemo made from
# kvm_autotest_<distro>.qcow2, cloonix installed in kvm1 by its package for
# that distro (installed, removed, installed again; by the bundle when its
# manager refuses it, said in the summary), the toy started in kvm2,
# top_testfast.sh in each (some 10 minutes), what each gives taken, the two
# deleted, then the next distro. With no argument every distro whose
# machine is in bulk (./builder_testqcow.sh --list). The deep test, on
# trixie only: baked.sh.
#   ./distro_baked.sh
#   ./distro_baked.sh rocky alpine
# At its end, or when it stops, ctrl-c included:
#   ~/autotest.tar.gz   summary.txt, a line per distro and kvm, the results
#   of each with its kinds of KERR compared with the run before, the
#   sources.tar.gz of the tests, what this script said
# ~/cloonix_baked_history keeps the runs before (autotest_common.sh).
# Launched by hand, the one file to give back: ~/top_baked.tar.gz, the
# tarball in it with what doitall.sh said and the history (give_back of
# baked_chain.sh).
# Needs in ${HOME}: cloonix-bundle.tar.gz, cloonix-debug.tar.gz,
# cloonix-toy.tar.xz, sources.tar.gz (what doitall.sh leaves); in bulk:
# trixie.qcow2, trixie, perf_trixie, built first by vm_create when missing;
# nested kvm.
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/autotest_common.sh"
[ -n "${TOP_BAKED}" ] || repo_there ./distro_baked.sh || { rm -rf ${TMP}; exit 1; }
# run by hand while doitall.sh builds: what it has not made yet is missing
build_awaited distro_baked.sh
IMAGES=${AUTOTEST_IMAGES:-"trixie.qcow2 trixie perf_trixie"}
DEMO_IMAGES=""
# A distro whose runs are not over after that is taken as it is.
FAST_HOURS=1
OUT=${TMP}/autotest
LOG=${OUT}/autotest.log
DIST=""

what_of()
{
  if [ "$1" != "${KVM1}" ]; then
    echo toy
  elif packages_made; then
    echo package
  else
    echo bundle
  fi
}
toys_of() { [ "$1" = "${KVM2}" ] && echo /home/user/testitalltoy; }

# ended <vm> <why>: what the kvm of DIST gives, into OUT/DIST/<vm>, its line
# in summary.txt; the kvm deleted.
ended()
{
  local vm=$1 why=$2 dir=${OUT}/${DIST}/$1 verdict total
  collect ${vm} top_testfast.sh "$(toys_of ${vm})" ${dir} || \
    why="${why}; nothing taken from ${vm}"
  kinds_since fast_${DIST}_${vm} ${dir}/home/user/kerr_kinds.txt ${dir}/kinds_since_previous.txt
  verdict=$(verdict_of ${dir} | sed -n 's/.* \(PASSED\|FAILED\)\. .*/\1/p')
  total=$(sed -n 's/^  total: *//p' ${dir}/home/user/results_outputs.log 2>/dev/null | tail -1)
  [ -n "${verdict}" ] && why="${verdict} in ${total}"
  why="${why}$(sed -n 's/^PACKAGE_KO [^:]*:/, PACKAGE KO:/p' ${TMP}/prepare_${vm}.txt 2>/dev/null | tr '\n' ' ')"
  printf "%-9s %-4s %-7s %s\n" ${DIST} ${vm} $(what_of ${vm}) "${why}" >> ${OUT}/summary.txt
  pending_drop ${vm}
}

# one_undo <rc>: the runs of DIST not ended yet taken as they are.
one_undo()
{
  local rc=$1 vm
  trap - EXIT
  trap '' INT TERM
  set +e
  prep_stop
  for vm in ${PENDING}; do ended ${vm} "no end of its run (exit ${rc})"; done
}

# The two runs of one distro, in a subshell: a failure ends that distro
# only, its runs taken as they are; a subshell stopped by a signal runs no
# EXIT trap after its exit.
one_distro()
{
  local vm
  DIST=$1
  PENDING="${KVM1} ${KVM2}"
  trap 'one_undo $?' EXIT
  trap 'one_undo 130; exit 130' INT TERM
  autotest_prepare ${DIST}
  for vm in ${UNREADY}; do ended ${vm} "it could not be prepared"; done
  case " ${PENDING} " in *" ${KVM1} "*)
    runner_write ${KVM1} top_testfast.sh "./top_testfast.sh" 900
    runner_start ${KVM1} ;;
  esac
  case " ${PENDING} " in *" ${KVM2} "*)
    runner_write ${KVM2} "top_testfast.sh (toy)" \
      "./top_testitalltoy.sh start && ./top_testitalltoy.sh run ./top_testfast.sh" 900
    runner_start ${KVM2} ;;
  esac
  set +e
  follow ${FAST_HOURS}
}

# At any exit: ~/autotest.tar.gz, the summary said.
finish()
{
  local rc=$?
  trap - EXIT
  trap '' INT TERM
  set +e
  echo
  echo "======================================================================"
  echo " distro_baked.sh, $(( ($(date +%s) - T0) / 60 )) minutes, exit ${rc}:"
  cat ${OUT}/summary.txt 2>/dev/null
  echo "======================================================================"
  cp -f ${TMP}/inputs.txt ${OUT}/ 2>/dev/null
  tar czf ${HOME}/autotest.tar.gz.tmp -C ${TMP} autotest && \
    mv -f ${HOME}/autotest.tar.gz.tmp ${HOME}/autotest.tar.gz && \
    echo "${HOME}/autotest.tar.gz"
  [ -n "$(ls -d ${OUT}/*/${KVM1} ${OUT}/*/${KVM2} 2>/dev/null)" ] && \
    history_keep autotest ${TMP} autotest "exit ${rc}
$(sed "s/^/    /" ${OUT}/summary.txt 2>/dev/null)"
  pack_drop
  rm -rf ${TMP}
  [ -z "${TOP_BAKED}" ] && give_back "" autotest
  exit ${rc}
}

T0=$(date +%s)
rm -f ${HOME}/autotest.tar.gz
[ -z "${TOP_BAKED}" ] && rm -f ${HOME}/top_baked.tar.gz
mkdir -p ${OUT}
export PYTHONUNBUFFERED=1
# tee lives on to the end: what finish says is in the log
exec > >(trap '' INT TERM; exec tee ${LOG}) 2>&1
trap finish EXIT
trap 'exit 130' INT TERM
SELECTED="$*"
for d in ${SELECTED}; do
  [ -f ${BULK}/kvm_autotest_${d}.qcow2 ] || \
    { echo "FATAL: no ${BULK}/kvm_autotest_${d}.qcow2: ./builder_testqcow.sh --create ${d}"; exit 1; }
done
if [ -z "${SELECTED}" ]; then
  # those of the chain, trixie being that of the kvm beside
  for d in ${BAKED_DISTROS:-${DISTROS}}; do
    if [ -f ${BULK}/kvm_autotest_${d}.qcow2 ]; then
      SELECTED="${SELECTED} ${d}"
    else
      printf "%-9s no machine: ./builder_testqcow.sh --create %s\n" ${d} ${d} >> ${OUT}/summary.txt
    fi
  done
fi
[ -n "${SELECTED}" ] || { echo "FATAL: no kvm_autotest_<distro>.qcow2 in ${BULK}: ./builder_testqcow.sh --create"; exit 1; }
inputs_take
cp -f ${TMP}/sources.tar.gz ${OUT}/
images_build
pack_images
for d in ${SELECTED}; do
  ( one_distro ${d} )
done
exit 0
}
