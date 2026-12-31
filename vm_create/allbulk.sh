#!/bin/bash
# The renewal of the images of every day, in two steps. --go erases the
# containers and base VMs of cnt_kvm and every image of cnt_kvm_demo from
# bulk, the extracted trees of the containers with them, and builds them
# again by the two doitall.sh: bulk renewed. --deliver then makes
# ~/delivered_allbulk again from what bulk holds, the containers with the
# public repository of their distribution in place of the mirror of this host
# (public_repo.sh), the qcow2 gzipped as they are, the desktops of bulk too.
# The desktops of cnt_kvm, hours each, stay as they are: cnt_kvm/doitall.sh
# --desktop.
# --go is detached: launched, it goes on alone, once it has checked that
# every image can be built again. A failed build leaves no image in bulk:
# what remains is valid. /var/log/allbulk.log ends with the reports of
# /var/log/doitall_cnt_kvm.log and /var/log/doitall_cnt_kvm_demo.log.
#
#   ./allbulk.sh --go        hours: erase, build, report
#   ./allbulk.sh --erase     erase only, nothing built
#   ./allbulk.sh --kill      every run of allbulk.sh and doitall.sh in the
#                            background stopped, what their builds left
#                            erased, the net of the builders stopped
#   ./allbulk.sh --deliver   once --go is DONE: ~/delivered_allbulk made
#                            again from bulk
#   ./allbulk.sh             this text and the names, no build
#
#   Each of the four directories gets its SHA256SUMS, the list and the
#   checksums cloonix get reads: upload it with them.
#   cnt_kvm      -> ~/delivered_allbulk/cnt_bulk/<img>.tar.gz
#                   ~/delivered_allbulk/kvm_bulk/<img>.qcow2.gz
#   cnt_kvm_demo -> ~/delivered_allbulk/cnt_demo_bulk/<img>.tar.gz
#                   ~/delivered_allbulk/kvm_demo_bulk/<img>.qcow2.gz
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
# shellcheck source-path=SCRIPTDIR source=doitall_common.sh
. "${HERE}/doitall_common.sh"
DC_TAG="allbulk"
ABLOG="/var/log/allbulk.log"
DEST="/home/${USER}/delivered_allbulk"
CNT_BULK="${DEST}/cnt_bulk"
KVM_BULK="${DEST}/kvm_bulk"
CNT_DEMO_BULK="${DEST}/cnt_demo_bulk"
KVM_DEMO_BULK="${DEST}/kvm_demo_bulk"
GZIP=$(command -v pigz || command -v gzip)
NOTDEL=()
NOTNEW=()
NOTPUBLIC=()
FAILED=()
DELIVERED=0
RAN=()
AB_OUT=""
STOPPED=0

# The names behind one label of a doitall --list, "label : a b c".
listed() { "${HERE}/$1/doitall.sh" --list | sed -n "s/^$2 *: *//p"; }

names_cnt_kvm() {
  listed cnt_kvm "base images"
  listed cnt_kvm "containers only"
}

# The desktops bulk holds, built by cnt_kvm/doitall.sh --desktop: --deliver
# takes them too.
desktops_held() {
  local d
  for d in $(listed cnt_kvm "desktops" | tr ':' '_'); do
    [ -f "${BULK}/${d}.qcow2" ] && echo "${d}"
  done
}

names_cnt_kvm_demo() { listed cnt_kvm_demo "images"; }

# deliver <cnt dest> <kvm dest> <name>...: the images of <name> bulk holds,
# the container with its public repository, the qcow2 gzipped; a name with
# none is told.
deliver() {
  local cdest="$1" kdest="$2" name src found said rc
  shift 2
  mkdir -p "${cdest}" "${kdest}" || { log "ERROR: ${cdest} or ${kdest} cannot be made"; NOTDEL+=("$@"); return 1; }
  for name in "$@"; do
    found=0
    src="${BULK}/${name}.tar.gz"
    if [ -f "${src}" ]; then
      found=1
      said=$("${HERE}/public_repo.sh" "${src}" "${cdest}/${name}.tar.gz.tmp" 2>&1)
      rc=$?
      [ -z "${said}" ] || log "${said}"
      if [ "${rc}" = "2" ]; then
        NOTPUBLIC+=("${name}")
        cp "${src}" "${cdest}/${name}.tar.gz.tmp"
        rc=$?
      fi
      if [ "${rc}" = "0" ] && mv "${cdest}/${name}.tar.gz.tmp" "${cdest}/${name}.tar.gz"; then
        log "DELIVERED ${name}: ${cdest}/${name}.tar.gz"
        DELIVERED=$((DELIVERED + 1))
      else
        rm -f "${cdest}/${name}.tar.gz.tmp"
        log "ERROR ${name}: ${src} could not be put into ${cdest}"
        NOTDEL+=("${name}")
      fi
    fi
    src="${BULK}/${name}.qcow2"
    if [ -f "${src}" ]; then
      found=1
      if "${GZIP}" -c "${src}" > "${kdest}/${name}.qcow2.gz.tmp" && \
         mv "${kdest}/${name}.qcow2.gz.tmp" "${kdest}/${name}.qcow2.gz"; then
        log "DELIVERED ${name}: ${kdest}/${name}.qcow2.gz"
        DELIVERED=$((DELIVERED + 1))
      else
        rm -f "${kdest}/${name}.qcow2.gz.tmp"
        log "ERROR ${name}: ${src} could not be gzipped into ${kdest}"
        NOTDEL+=("${name}")
      fi
    fi
    if [ "${found}" = "0" ]; then
      NOTDEL+=("${name}")
      log "NOT DELIVERED ${name}: neither ${name}.tar.gz nor ${name}.qcow2 in ${BULK}"
    fi
  done
}

# The list of each directory delivered, read by cloonix get.
sums() {
  local d
  for d in "$@"; do
    ( cd "${d}" && ls ./*.gz >/dev/null 2>&1 && sha256sum ./*.gz | \
        sed 's| \./| |' > SHA256SUMS ) || log "WARNING ${d}: no SHA256SUMS, nothing in it"
  done
}

# ab_erase <name>...: every image of <name> in bulk, the extracted tree of
# the container with it.
ab_erase() {
  local name
  for name in "$@"; do
    { dc_erase_image cnt "${name}" && dc_erase_image kvm "${name}"; } 2>&1 | prefix allbulk
  done
  # their copies on the disc of the tests, which make it again
  rm -f "${BULK}/autotest_images.img" "${BULK}/autotest_images.img.txt"
}

# ab_renewed <name>...: a name with no image in bulk built by this run.
ab_renewed() {
  local name
  for name in "$@"; do
    [ "${BULK}/${name}.tar.gz" -nt "${STAMP}" ] || [ "${BULK}/${name}.qcow2" -nt "${STAMP}" ] || NOTNEW+=("${name}")
  done
}

# ab_run <dir> <what> <name>...: the doitall of <dir> building <what> to its
# end, then each <name> with an image of this run in bulk.
ab_run() {
  local dir="$1" what="$2" rc
  shift 2
  RAN+=("${dir}")
  log "RUN ${dir} ${what}, followed with: tail -f /var/log/doitall_${dir}.log"
  AB_OUT=$(mktemp)
  # shellcheck disable=SC2086
  "${HERE}/${dir}/doitall.sh" ${what} --wait > "${AB_OUT}" 2>&1
  rc=$?
  if ! grep -q -F '[doitall] DONE:' "/var/log/doitall_${dir}.log"; then
    log "ERROR ${dir}: its run ended without a report, its launch said:"
    grep -v -E '^[0-9-]+ [0-9:]+ \[' "${AB_OUT}" | prefix "${dir}"
  fi
  rm -f "${AB_OUT}"
  AB_OUT=""
  log "RUN ${dir}: ended with rc=${rc}"
  ab_failed "${dir}"
  ab_renewed "$@"
}

# The failed builds the DONE line of the doitall log of <dir> names.
ab_failed() {
  # shellcheck disable=SC2207
  FAILED+=($(sed -n 's/^.*\[doitall\] DONE: ok: .*; failed: //p' "/var/log/doitall_$1.log" \
             | tail -n 1 | sed 's/^none$//'))
}

ab_report() {
  local dir
  log "REPORT"
  for dir in "${RAN[@]}"; do
    sed -n '/\[doitall\] REPORT:/,/\[doitall\] DONE:/p' "/var/log/doitall_${dir}.log" \
      | sed "s/\[doitall\]/[${dir}]/"
  done
  [ "${#FAILED[@]}" = "0" ] || log "FAILED: ${FAILED[*]}, erased, not in ${BULK}"
  [ "${#NOTNEW[@]}" = "0" ] || log "NOT RENEWED: ${NOTNEW[*]}, no image of this run in ${BULK}"
  if [ "${STOPPED}" = "1" ]; then
    log "DONE: stopped before its end, ${#FAILED[@]} builds failed, not run: $(printf '%s\n' cnt_kvm cnt_kvm_demo | grep -v -x -F -f <(printf '%s\n' "${RAN[@]}") | tr '\n' ' ')"
  elif [ "${#FAILED[@]}" = "0" ] && [ "${#NOTNEW[@]}" = "0" ]; then
    log "DONE: every image renewed in ${BULK}, for the delivery: ${HERE}/allbulk.sh --deliver"
  else
    log "DONE: ${#FAILED[@]} builds failed, ${#NOTNEW[@]} names without an image of this run, the reports above say why"
  fi
}

# A stop also stops the doitall session this run started.
ab_stop() {
  local pid=""
  trap '' TERM INT HUP
  log "STOP: signal received"
  STOPPED=1
  [ -n "${AB_OUT}" ] && pid=$(grep -o -E 'running in session [0-9]+' "${AB_OUT}" | grep -o -E '[0-9]+$')
  if [ -n "${pid}" ]; then
    kill -TERM -- "-${pid}"
    # Its report is written when it ends.
    for _ in $(seq 1 60); do kill -0 "${pid}" 2>/dev/null || break; sleep 1; done
    ab_failed "${RAN[-1]}"
  fi
  kill -TERM 0
  wait
  ab_report
  rm -f "${STAMP}" "${AB_OUT}"
  rm_copy
  exit 1
}

# A run of allbulk.sh or of a doitall.sh going on, of any user: a lock held.
ab_busy() {
  local l busy=1
  for l in /tmp/allbulk.lock "${ALL_LOCK}" /tmp/doitall_*.lock; do
    [ -e "${l}" ] || continue
    exec 6<"${l}" || continue
    flock -n 6 || busy=0
    exec 6<&-
  done
  return ${busy}
}

# The tests of build_tools/vmbuild take their images from bulk, at their
# start and again for their long part: nothing erased under them.
ab_tests_run() {
  pgrep -af '^(/[^ ]*/)?(ba)?sh ([^ ]*/)?((not_so_)?top_|distro_)?baked\.sh( |$)' || return 1
  echo "FATAL: the tests above take their images from bulk, nothing erased."
  echo "Once they have ended, by itself:"
  echo "flock ~/.top_baked.lock true && ${HERE}/allbulk.sh $1"
}

# The sessions of the runs of this user in the background, by their copy;
# never the one of this shell.
ab_sessions() {
  ps -u "$(id -u)" -o sid=,args= | \
    awk -v me="$(ps -o sid= -p $$ | tr -d ' ')" \
        '$1 != me && /\/tmp\/doitall_run\.[^\/ ]+\// {print $1}' | sort -un | xargs -r
}

# After a kill by force: the build the log of <dir> shows started and not
# ended, what it wrote erased.
ab_unbuild_cut() {
  local line tag
  line=$(grep -E '\[doitall\] (START|END|ERROR) ' "/var/log/doitall_$1.log" 2>/dev/null | tail -n 1)
  case "${line}" in *"[doitall] START "*) ;; *) return 0 ;; esac
  tag=${line#*"[doitall] START "}
  tag=${tag%%:*}
  dc_unbuild "${tag%%_*}" "${tag#*_}" "$(date -d "${line:0:19}" +%s)"
}

# The net of the builders (cnt_kvm/desk_common.sh) down.
ab_net_down() {
  local net
  net=$(sed -n 's/^NET="\(.*\)"$/\1/p' "${HERE}/cnt_kvm/desk_common.sh")
  [ -n "${net}" ] || { log "WARNING: no NET in cnt_kvm/desk_common.sh, no net stopped"; return 1; }
  cloonix cli "${net}" dump pid 2>/dev/null | grep -q cloonix_server || return 0
  log "STOP ${net}: the net of the builders"
  cloonix stop "${net}" >/dev/null 2>&1
  for _ in $(seq 1 40); do
    cloonix cli "${net}" dump pid 2>/dev/null | grep -q cloonix_server || return 0
    sleep 1
  done
  log "WARNING: ${net} still answers 40s after its stop"
  return 1
}

# Every run in the background stopped as by its own stop: what its build
# left erased, its report written; by force after 180s.
ab_kill() {
  local sids sid left rc=0 dir
  sids=$(ab_sessions)
  if [ -z "${sids}" ]; then
    log "KILL: no run of allbulk.sh or doitall.sh in the background"
  else
    log "KILL: the runs of the sessions ${sids}"
    for sid in ${sids}; do pkill -TERM -s "${sid}"; done
    for _ in $(seq 1 180); do
      [ -z "$(ab_sessions)" ] && break
      sleep 1
    done
    left=$(ab_sessions)
    if [ -n "${left}" ]; then
      log "WARNING: sessions ${left} still there 180s after their stop, killed"
      for sid in ${left}; do pkill -KILL -s "${sid}"; done
      sleep 2
      declare -gA UNBUILT=()
      for dir in cnt_kvm cnt_kvm_demo; do ab_unbuild_cut "${dir}"; done
      left=$(ab_sessions)
      [ -z "${left}" ] || { log "ERROR: sessions ${left} will not die"; rc=1; }
    fi
  fi
  ab_net_down || rc=1
  find /tmp -maxdepth 1 -name 'doitall_run.*' -user "$(id -u)" -exec rm -rf {} +
  if ab_busy; then
    log "WARNING: a run of another user holds a lock of /tmp/allbulk.lock /tmp/doitall*.lock"
    rc=1
  fi
  [ "${rc}" = "0" ] && log "KILL: done, nothing of allbulk.sh or doitall.sh left"
  return ${rc}
}

ab_daemon() {
  local names demo
  trap ab_stop TERM INT HUP
  # Built after this, an image is of this run.
  STAMP=$(mktemp)
  names=$(names_cnt_kvm)
  demo=$(names_cnt_kvm_demo)
  log "LAUNCH session $$ from ${DC_ORIGIN}, run from its copy ${DC_COPY}"
  log "ERASE: every image to be rebuilt, in ${BULK}"
  # shellcheck disable=SC2086
  ab_erase ${names} ${demo}
  # shellcheck disable=SC2086
  ab_run cnt_kvm "--cnt --kvm" ${names}
  # shellcheck disable=SC2086
  ab_run cnt_kvm_demo "--all" ${demo}
  ab_report
  rm -f "${STAMP}"
  rm_copy
  exit $(( ${#FAILED[@]} + ${#NOTNEW[@]} > 0 ))
}

[ -n "${ALLBULK_DAEMON:-}" ] && ab_daemon

NAMES=$(names_cnt_kvm)
DEMO_NAMES=$(names_cnt_kvm_demo)
if [ -z "${NAMES}" ] || [ -z "${DEMO_NAMES}" ]; then
  echo "allbulk.sh: a doitall.sh --list gave no name"
  exit 1
fi
case "${1:-}" in
  --go)
    ab_tests_run --go && exit 1
    # Nothing is erased unless it can be built again: this machine ready and
    # every file the builders read served, check_www_links.sh linking it.
    dc_preflight || { echo "nothing erased."; exit 1; }
    sudo "${HERE}/get_distro/check_www_links.sh" | grep -v -E '^OK '
    if [ "${PIPESTATUS[0]}" != 0 ]; then
      echo "FATAL: nothing erased, check_www_links.sh above says what is not served"
      exit 1
    fi
    # The detached run has no terminal for sudo: the logs are made now.
    for f in /var/log/doitall_cnt_kvm.log /var/log/doitall_cnt_kvm_demo.log; do
      dc_logfile "${f}" || exit 1
    done
    dc_detach "allbulk" "${ABLOG}" "/tmp/allbulk.lock" "allbulk.sh" ALLBULK_DAEMON=1
    exit 0 ;;
  --erase)
    ab_tests_run --erase && exit 1
    if ab_busy; then
      echo "FATAL: allbulk.sh or a doitall.sh runs, nothing erased; to stop them:"
      echo "${HERE}/allbulk.sh --kill"
      exit 1
    fi
    # shellcheck disable=SC2086
    ab_erase ${NAMES} ${DEMO_NAMES}
    log "ERASED: the images of allbulk.sh, in ${BULK}, nothing built"
    exit 0 ;;
  --kill)
    ab_kill
    exit $? ;;
  --deliver)
    if ab_busy; then
      echo "FATAL: allbulk.sh or a doitall.sh runs, nothing delivered; once"
      echo "/var/log/allbulk.log says DONE, again:"
      echo "${HERE}/allbulk.sh --deliver"
      exit 1
    fi
    # made again: what it holds is what bulk holds now
    rm -rf "${DEST}" || { log "ERROR: ${DEST} cannot be erased"; exit 1; }
    # shellcheck disable=SC2086,SC2046
    deliver "${CNT_BULK}" "${KVM_BULK}" ${NAMES} $(desktops_held)
    # shellcheck disable=SC2086
    deliver "${CNT_DEMO_BULK}" "${KVM_DEMO_BULK}" ${DEMO_NAMES}
    sums "${CNT_BULK}" "${KVM_BULK}" "${CNT_DEMO_BULK}" "${KVM_DEMO_BULK}"
    log "DELIVERED: ${DELIVERED} images into ${DEST}"
    [ "${#NOTPUBLIC[@]}" = "0" ] || log "WARNING delivered as in bulk, no mirror named in them: ${NOTPUBLIC[*]}"
    [ "${#NOTDEL[@]}" = "0" ] || { log "NOT DELIVERED: ${NOTDEL[*]}"; exit 1; }
    du -sh "${CNT_BULK}" "${KVM_BULK}" "${CNT_DEMO_BULK}" "${KVM_DEMO_BULK}"
    exit 0 ;;
  *)
    sed -n '2,/^set -u/{/^set -u/d;s/^# \{0,1\}//p}' "$0"
    echo "cnt_kvm      :" ${NAMES}
    echo "cnt_kvm_demo :" ${DEMO_NAMES}
    exit 0 ;;
esac
