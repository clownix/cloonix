#!/bin/bash
# baked.sh - the tests of what doitall.sh made, on trixie only, in four kvm
# of the net oven, side by side, each with its part of the suites
# (TESTITALL_PARTS of debug/steps.sh) and the tests of ~/sources.tar.gz.
# BAKED_QUICK=1, all of not_so_top_baked.sh and the first step of
# top_baked.sh, some 90 minutes, everything once:
#   kvm1  the bundle: the subs of subs_first but the radios, the tree, the
#         floods
#   kvm2  the toy: its whole suite, short floods, one special toy, each its
#         turn
#   kvm3  the bundle: the subs of the radios, every demo, the fuzz
#   kvm4  the bundle: the demos of the special toys, testitall.py, the
#         other subs, testfailures.py
# Without it, the last step of top_baked.sh, some 2 hours, what the quick
# run leaves:
#   kvm1  the bundle: the long floods, then the subs of subs_load with no
#         cpu left in it, beside the storms of the others
#   kvm2  the toy: the long floods
#   kvm3 and kvm4  the special toys, each as delivered, shared out
# The maxima are measured one kvm at a time, then the endurances of the
# floods and the storms run together (flows_turns of autotest_common.sh).
# Short of memory, of disk or of cpus for four kvm, they run two by two.
# The machine: kvm_autotest_trixie.qcow2 of bulk (./builder_testqcow.sh
# --create trixie). The fast test of every distro: distro_baked.sh.
#   ./baked.sh
# As soon as a run ends, passed or failed, or this script stops, ctrl-c
# included, its tarball, baked_quick_* for a quick run:
#   ~/baked_testitall.tar.gz       kvm1
#   ~/baked_testitalltoy.tar.gz    kvm2
#   ~/baked_toys1.tar.gz           kvm3, ~/baked_quick_demos.tar.gz
#   ~/baked_toys2.tar.gz           kvm4, ~/baked_quick_items.tar.gz
# each with the results of its kvm (its runner's logs, the KERR of the
# launch, the files debug/handback.sh names), its kinds of KERR compared
# with the run before, the host seen every 2 s (host_watch.log, a stall of
# a kvm has its moment there) and what this script said, the sources.tar.gz
# of the tests in the first; the kvm deleted then. ~/cloonix_baked_history
# keeps the runs before (autotest_common.sh). At its end, launched by hand,
# the one file to give back: ~/top_baked.tar.gz, the tarballs in it with
# what doitall.sh said and the history (give_back of baked_chain.sh).
# Needs in ${HOME}: cloonix-bundle.tar.gz, cloonix-debug.tar.gz,
# cloonix-toy.tar.xz, sources.tar.gz, and the cloonix-<name>-toy.tar.xz
# top_testitalltoy.sh plays (one missing: its step of the toy suite fails,
# the rest runs); in bulk: the images of IMAGES, built first by vm_create
# when missing (DEMO_IMAGES when there); nested kvm; sudo (the address of
# autotap).
# oven is its own net: the image builders of vm_create run on bake, and a
# build there stops its net, never this run.
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
NET="oven"
HERE=$(cd "$(dirname "$0")" && pwd)
MODE="long"
[ -n "${BAKED_QUICK}" ] && MODE="quick"
VMS="kvm1 kvm2 kvm3 kvm4"
. "${HERE}/autotest_common.sh"
[ -n "${TOP_BAKED}" ] || repo_there ./baked.sh || { rm -rf ${TMP}; exit 1; }
# run by hand while doitall.sh builds: its toys not made yet were missing
build_awaited baked.sh
CFG=/usr/libexec/cloonix/cloonfs/etc/cloonix.cfg
grep -q "^CLOONIX_NET: ${NET} " ${CFG} 2>/dev/null || {
  echo "FATAL: no net ${NET} in ${CFG}: the cloonix of this host predates it,"
  echo "install the bundle of these sources, then again:"
  echo "${HERE}/baked.sh"
  rm -rf ${TMP}
  exit 1; }
IMAGES=${AUTOTEST_IMAGES:-"trixie.qcow2 trixie perf_trixie flow_trixie trixie_systemd"}
# Demo images pushed to the bulk of the bundles (demo_of), each optional
# (missing: its demo skips): every image of vm_create/cnt_kvm_demo but those
# of IMAGES, its kvm images as qcow2, an image of both forms in both
# (python_trixie: phy.py and
# realnet.py, whose kvm run containers only; v2x_trixie and drone_trixie:
# the kvm_ twins of the cars and the copter).
DEMO_IMAGES=${AUTOTEST_DEMO_IMAGES:-$(for img in $(${ROOT}/vm_create/cnt_kvm_demo/doitall.sh --list | \
                                                   sed -n "s/^images *: *//p"); do
  case " ${IMAGES} " in *" ${img} "*) ;; *) echo ${img} ;; esac
done)}
# demo_of <vm>: the images of its demos, those of the special toys in kvm4;
# in kvm1 the one a2b.py needs, which sub_web_play.py plays, those of sub_why.py
# and sub_apply.py; in kvm4 those of the labs too, sub_labs.py
demo_of()
{
  case "$1" in
    ${KVM1}) echo proxy_trixie frr_trixie nft_trixie dhcp_trixie ;;
    ${KVM3}) echo ${DEMO_PRESENT} ;;
    ${KVM4}) ${ROOT}/toy_targz/lib/toy_images.sh transport housekeeping asterisk strongswan \
               frr bird suricata bind ovs
             echo nft_trixie dhcp_trixie proxy_trixie ;;
  esac
}
# A run not over after that many hours is packed as it is.
BAKED_HOURS=${BAKED_HOURS:-${BAKED_QUICK:+2}}
BAKED_HOURS=${BAKED_HOURS:-10}
# the tarballs of a quick run apart
Q=${BAKED_QUICK:+quick_}
LOG=${TMP}/baked.log
STARTED=""
WATCH=""

# Each kvm: what it runs, its memory (phy.py and realnet.py, in kvm3 of a
# quick run, make two kvm of 4000 MB in it), its suite, its parts, the
# seconds reckoned from the steps of the bake of 2026-12-24, for the time
# stamps: update them when they drift.
kind_of()
{
  case "${MODE} $1" in
    *" ${KVM2}"|"long ${KVM3}"|"long ${KVM4}") echo toy ;;
    *) echo bundle ;;
  esac
}
ram_of()
{
  case "$(kind_of $1) $1" in
    "toy "*) echo 4000 ;;
    *" ${KVM3}") echo 8000 ;;
    *) echo 6000 ;;
  esac
}
suite_of() { [ "$(kind_of $1)" = "toy" ] && echo top_testitalltoy.sh || echo top_testitall.sh; }
toys_of() { [ "$(kind_of $1)" = "toy" ] && echo /home/user/testitalltoy; }
name_of()
{
  case "${MODE} $1" in
    *" ${KVM1}") echo baked_${Q}testitall ;;
    *" ${KVM2}") echo baked_${Q}testitalltoy ;;
    "quick ${KVM3}") echo baked_quick_demos ;;
    "quick ${KVM4}") echo baked_quick_items ;;
    "long ${KVM3}") echo baked_toys1 ;;
    *) echo baked_toys2 ;;
  esac
}
parts_of()
{
  case "${MODE} $1" in
    "quick ${KVM1}") echo "subs_first docs flows storm" ;;
    "quick ${KVM2}") echo "subs_first radios demos_first specials docs items subs demos failures flows storm" ;;
    "quick ${KVM3}") echo "radios demos_first demos fuzz storm" ;;
    "quick ${KVM4}") echo "toy_demos items subs failures storm" ;;
    "long ${KVM1}") echo "flows loaded storm" ;;
    "long ${KVM3}"|"long ${KVM4}") echo "specials storm" ;;
    *) echo "flows storm" ;;
  esac
}
floods_in() { case " $(parts_of $1) " in *" flows "*) return 0 ;; esac; return 1; }
# the special toys of a kvm: that of the quick run in kvm2, one in two in
# kvm3 and kvm4
specials_of()
{
  case "${MODE} $1" in
    "quick ${KVM2}") echo ${SPECIALS} ;;
    "long ${KVM3}") echo ${SPECIALS} | tr ' ' '\n' | awk 'NR % 2 == 1' | tr '\n' ' ' ;;
    "long ${KVM4}") echo ${SPECIALS} | tr ' ' '\n' | awk 'NR % 2 == 0' | tr '\n' ' ' ;;
  esac
}
toys_put_of()
{
  local t
  for t in $(specials_of $1); do
    [ -f ${HOME}/cloonix-${t}-toy.tar.xz ] && echo cloonix-${t}-toy.tar.xz
  done
  true
}
expect_of()
{
  case "${MODE} $1" in
    quick*) echo 4100 ;;
    *" ${KVM1}") echo 6500 ;;
    *) echo 6200 ;;
  esac
}
# storm_of <vm>: with four kvm at once, the storms of kvm3 and kvm4 last until
# kvm1 has played its subs with no cpu left: the host is full all that time
storm_of()
{
  case "${MODE} $1" in
    "long ${KVM3}"|"long ${KVM4}") [ -n "${WAVE2}" ] || echo "TESTSTORM_SECS=2400" ;;
  esac
}
cmd_of()
{
  echo "TESTITALL_NO_ENDURANCE=1${BAKED_QUICK:+ TESTITALL_QUICK=1} TESTITALL_PARTS=\"$(parts_of $1)\"" \
       "$(storm_of $1)" \
       "$([ "$(kind_of $1)" = "toy" ] && echo "TESTITALL_SPECIALS=\"$(specials_of $1)\"" || \
          echo "TESTITALL_DEMO_NETS=\"nemo mito fido\"")" \
       "./$(suite_of $1)"
}

# ended <vm> <why>: the tarball of its name_of, with what the kvm gives when
# it answers; then the kvm deleted.
ended()
{
  local vm=$1 why=$2 suite name dir verdict
  suite=$(suite_of ${vm})
  name=$(name_of ${vm})
  dir=${TMP}/${name}
  mkdir -p ${dir}
  [ "${vm}" = "${KVM1}" ] && { cp -f ${TMP}/sources.tar.gz ${dir}/ 2>/dev/null || \
                               cp -f ${HOME}/sources.tar.gz ${dir}/ 2>/dev/null; }
  if [ -z "${STARTED}" ] || ! collect ${vm} ${suite} "$(toys_of ${vm})" ${dir}/${vm}; then
    why="${why}; nothing taken from ${vm}"
  fi
  flows_take ${name} ${dir}/${vm}
  verdict=$(verdict_of ${dir}/${vm})
  kinds_since ${name} ${dir}/${vm}/home/user/kerr_kinds.txt ${dir}/kinds_since_previous.txt
  cp -f ${TMP}/host_watch.log ${dir}/ 2>/dev/null
  { echo "${suite} in ${vm} of ${NET}, kvm_autotest_trixie.qcow2: ${verdict:-${why}}"
    echo "its parts: $(parts_of ${vm})"
    echo "packed $(date '+%F %T'): ${why}"
    python3 ${HERE}/host_watch.py --summary ${dir}/host_watch.log 2>&1
    python3 ${HERE}/host_watch.py --during ${dir}/host_watch.log ${dir}/${vm} 2>&1
    cat ${TMP}/inputs.txt 2>/dev/null; } > ${dir}/baked_info.txt
  cp -f ${LOG} ${dir}/baked.log
  tar czf ${HOME}/${name}.tar.gz.tmp -C ${TMP} ${name} && \
    mv -f ${HOME}/${name}.tar.gz.tmp ${HOME}/${name}.tar.gz
  echo "${HOME}/${name}.tar.gz: ${verdict:-${why}}"
  grep -h "^SUMMARY \|^  KERR kinds not reviewed:" ${dir}/${vm}/home/user/results_outputs.log 2>/dev/null
  awk '/^LOW /{on=1; print; next} on && /^    /{print; next} {on=0}' ${dir}/baked_info.txt
  if [ -n "${STARTED}" ]; then
    history_keep ${name} ${TMP} ${name} "${verdict:-${why}}"
    [ -n "${verdict}" ] && special_played $(specials_of ${vm})
    pending_drop ${vm}
  else
    PENDING=$(echo ${PENDING} | tr ' ' '\n' | grep -vx ${vm} | tr '\n' ' ')
  fi
}

# At any exit: every run not packed yet packed as it is, autotap gone.
finish()
{
  local rc=$? vm
  trap - EXIT
  trap '' INT TERM
  set +e
  prep_stop
  for vm in ${PENDING} ${LATER}; do
    ended ${vm} "baked.sh stopped (exit ${rc}) before the end of its run"
  done
  [ -n "${WATCH}" ] && kill ${WATCH} 2>/dev/null
  if [ -n "${STARTED}" ]; then
    cloonix cli ${NET} del ${TAP} >/dev/null 2>&1
  fi
  pack_drop
  rm -rf ${TMP}
  [ -z "${TOP_BAKED}" ] && give_back "" ${NAMES}
  exit ${rc}
}

NAMES=$(for vm in ${VMS}; do name_of ${vm}; done)
for n in ${NAMES}; do rm -f ${HOME}/${n}.tar.gz; done
[ -z "${TOP_BAKED}" ] && rm -f ${HOME}/$(give_back_name).tar.gz
export PYTHONUNBUFFERED=1
# tee lives on to the end: what finish says is in the log
exec > >(trap '' INT TERM; exec tee ${LOG}) 2>&1
# every run answers for itself from here, whatever stops this script
PENDING="${VMS}"
LATER=""
trap finish EXIT
trap 'exit 130' INT TERM
[ -f ${HOME}/sources.tar.gz ] || { echo "FATAL: no ${HOME}/sources.tar.gz"; exit 1; }
SPECIALS=$(tar xzf ${HOME}/sources.tar.gz -O --wildcards '*debug/top_testitalltoy.sh' 2>/dev/null | \
           sed -n 's/^SPECIALS="\(.*\)"$/\1/p')
[ -n "${SPECIALS}" ] || { echo "FATAL: no debug/top_testitalltoy.sh in ${HOME}/sources.tar.gz"; exit 1; }
# a quick run plays one of them, that of the build the longest not played
[ "${MODE}" = "quick" ] && SPECIALS=$(special_next $(special_fresh ${SPECIALS}))
# a special toy missing, doitall.sh unable to build it, is a failure of the
# toy suite, not of the whole run: said here and in its step
for t in ${SPECIALS}; do
  [ -f ${HOME}/cloonix-${t}-toy.tar.xz ] || \
    echo "WARNING: no ${HOME}/cloonix-${t}-toy.tar.xz, its step of top_testitalltoy.sh fails, the rest runs"
done
inputs_take $(for vm in ${VMS}; do toys_put_of ${vm}; done)
images_build
pack_images
# four kvm at once ask for their memory, nine tenths of it seen used in
# host_watch.log, for what they write on the disk, and in the long run, whose
# floods fill 4 cpus a kvm, for more than 8 cpus
need=0
for vm in ${VMS}; do need=$((need + $(ram_of ${vm}))); done
need=$((need * 9 / 10 + 1000))
have=$(awk '/^MemAvailable/ { print int($2 / 1024) }' /proc/meminfo)
disk=$(df -m --output=avail ${BULK} | tail -1 | tr -d ' ')
# what is on the disc of the images is not written again by the kvm
[ -z "${DISC}" ] || disk=$((disk + $(stat -c %s ${BULK}/${DISC}) / 1048576))
WAVE1=${VMS}
WAVE2=""
cpus=$(nproc)
want=8
[ "${MODE}" = "long" ] && want=12
if [ ${have} -lt ${need} ] || [ ${disk} -lt 50000 ] || [ ${cpus} -lt ${want} ]; then
  echo "WARNING: ${have} MB of memory, ${disk} MB of disk free and ${cpus} cpus, ${need}, 50000 and ${want} asked by four kvm: two by two"
  huge=$(awk '/^HugePages_Free/ { n = $2 } /^Hugepagesize/ { print int(n * $2 / 1024) }' /proc/meminfo)
  if [ ${have} -lt ${need} ] && [ ${huge:-0} -gt 0 ]; then
    echo "WARNING: ${huge} MB more are in huge pages that nothing uses, cloonix neither; to give them back:"
    echo "echo 0 | sudo tee /sys/kernel/mm/hugepages/hugepages-*/nr_hugepages"
  fi
  WAVE1="${KVM1} ${KVM2}"
  WAVE2="${KVM3} ${KVM4}"
fi

# wave <vm>...: those kvm booted, filled, their runs followed to their end
wave()
{
  local vm
  VMS="$*"
  PENDING="${VMS}"
  STARTED=1
  python3 ${HERE}/host_watch.py ${TMP}/host_watch.log $(for vm in ${VMS}; do echo ${NET}/${vm}; done) &
  WATCH=$!
  autotest_prepare trixie
  for vm in ${UNREADY}; do
    ended ${vm} "it could not be prepared"
    VMS=$(echo ${VMS} | tr ' ' '\n' | grep -vx ${vm} | tr '\n' ' ')
  done
  web_lan
  vms_outside
  for vm in ${VMS}; do
    flows_put $(name_of ${vm}) ${vm}
    runner_write ${vm} $(suite_of ${vm}) "$(cmd_of ${vm})" $(expect_of ${vm})
    runner_start ${vm} || ended ${vm} "its runner did not start"
  done
  set +e
  echo
  echo "======================================================================"
  echo " the web, user nemo password nemoclown (4454 mito mitoclown):"
  for vm in ${VMS}; do echo "   https://$(web_ip ${vm}):4444 ${vm}, $(parts_of ${vm})"; done
  echo " each run as it goes:"
  # At column 0: pasted with a leading space, bash (ignorespace) keeps no history of it.
  for vm in ${VMS}; do
    echo "cloonix cli ${NET} ssh ${vm} \"tail -f /home/user/results_outputs.log\""
  done
  echo " baked.sh follows them: each tarball comes as its run ends"
  echo "======================================================================"
  follow ${BAKED_HOURS}
  kill ${WATCH} 2>/dev/null
  WATCH=""
}
LATER="${WAVE2}"
wave ${WAVE1}
LATER=""
[ -n "${WAVE2}" ] && wave ${WAVE2}
exit 0
}
