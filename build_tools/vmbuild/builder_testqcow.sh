#!/bin/bash
# builder_testqcow.sh - the machines of the tests in kvm (baked.sh,
# distro_baked.sh): kvm_autotest_<distro>.qcow2 of bulk from its base
# <distro>.qcow2, each booted on nemo with a nat to the mirror 10.117.0.1
# and given what the suites ask of a machine: TOOLS, user, passwordless
# sudo, subuid/subgid, hosts, a 777 bulk, no firewall, then its devices,
# vhost_net, user@ bus and syslog.
#   ./builder_testqcow.sh --list                  each machine: in bulk or missing
#   ./builder_testqcow.sh --create                every machine missing or old built
#   ./builder_testqcow.sh --create rocky alpine   those, when missing
#   ./builder_testqcow.sh --erase                 every machine erased
#   ./builder_testqcow.sh --erase rocky           that one
#   ./builder_testqcow.sh                         this text
# One made again: --erase it, then --create it. --create builds the bases
# bulk lacks first, with vm_create/cnt_kvm/doitall.sh --kvm, then each
# machine as kvm_autotest_<distro>_build.qcow2 renamed at its end: a build
# that fails leaves nothing and stops the rest.
# Logs: /tmp/builder_testqcow-<uid>/<distro>.log
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/autotest_common.sh"
VMNAME="pod"
MIRROR="10.117.0.1"
LOGDIR="/tmp/builder_testqcow-$(id -u)"
# One more when what a machine holds changes: --create makes again a machine
# of another number, kept beside it in bulk.
holds() { [ "$1" = trixie ] && echo 3 || echo 2; }
made_file() { echo ${BULK}/.kvm_autotest_$1.holds; }
is_old() { [ "$(cat $(made_file $1) 2>/dev/null)" != "$(holds $1)" ]; }
APT="DEBIAN_FRONTEND=noninteractive DEBCONF_NONINTERACTIVE_SEEN=true \
     apt-get -o Dpkg::Options::=--force-confdef \
     -o Acquire::Check-Valid-Until=false \
     --allow-unauthenticated --assume-yes"
ZYP="zypper --non-interactive --no-gpg-checks install --no-recommends"
trap 'rm -rf ${TMP}' EXIT

vm() { cloonix cli ${NET} ssh ${VMNAME} "$@"; }

# ---- mechanisms a distro picks from ---------------------------------------

# udev rules: the nested kvm devices for everybody.
udev_devices()
{
  vm "cat > /etc/udev/rules.d/80-autotest.rules << EOF2
KERNEL==\"kvm\", MODE=\"0666\"
KERNEL==\"vhost-net\", MODE=\"0666\"
KERNEL==\"tun\", MODE=\"0666\"
EOF2"
}

# openrc has mdev, not udev: the modes are set by a local.d script at boot.
openrc_devices()
{
  vm "cat > /etc/local.d/autotest.start << EOF2
#!/bin/sh
modprobe vhost_net 2>/dev/null
chmod 666 /dev/kvm /dev/vhost-net /dev/net/tun 2>/dev/null
exit 0
EOF2
chmod 755 /etc/local.d/autotest.start; rc-update add local default"
}

systemd_modules() { vm "echo vhost_net > /etc/modules-load.d/vhost_net.conf"; }

# user@<uid> and its bus with no login, for systemd-run --user.
systemd_linger()
{
  vm "loginctl enable-linger user || \
      { mkdir -p /var/lib/systemd/linger; touch /var/lib/systemd/linger/user; }"
}

# A unit that will not start says why before the build fails.
systemd_enable()
{
  vm "systemctl enable --now $1 || { systemctl status $1 --no-pager -l; \
      journalctl -u $1 -n 20 --no-pager; exit 1; }"
}

# A line sent through syslog(3) must land in /var/log/syslog and be
# readable by user, who tails it, or the suites cannot be read on this
# machine.
syslog_check()
{
  vm "python3 -c 'import syslog; syslog.syslog(\"autotest-probe\")'; sleep 2; \
      grep -q autotest-probe /var/log/syslog || \
      { echo 'ERROR: nothing reaches /var/log/syslog'; exit 1; }; \
      su user -c 'grep -q autotest-probe /var/log/syslog' || \
      { ls -l /var/log/syslog; echo 'ERROR: user cannot read /var/log/syslog'; exit 1; }"
}

# Debian's rsyslog already writes /var/log/syslog, root:adm 0640.
adm_reads_syslog() { vm "usermod -aG adm user"; }

# Elsewhere rsyslog writes /var/log/messages: one more file, readable. The
# unit's umask (0066 on RHEL) would mask the mode of the rule.
rsyslog_syslog_file()
{
  vm "mkdir -p /etc/systemd/system/rsyslog.service.d; \
      printf '[Service]\nUMask=0022\n' > /etc/systemd/system/rsyslog.service.d/autotest.conf; \
      systemctl daemon-reload 2>/dev/null; true"
  vm "mkdir -p /etc/rsyslog.d; \
      echo '*.* action(type=\"omfile\" file=\"/var/log/syslog\" fileCreateMode=\"0644\")' \
        > /etc/rsyslog.d/50-autotest.conf; \
      grep -q 'rsyslog.d' /etc/rsyslog.conf || \
        echo 'include(file=\"/etc/rsyslog.d/*.conf\" mode=\"optional\")' >> /etc/rsyslog.conf"
}

# syslog-ng, where the distro has no rsyslog: its system() source reads the
# journal, so nothing to forward; the config is checked before the machine
# is kept.
syslogng_syslog_file()
{
  vm "src=\$(sed -n 's/^source[[:space:]]*\([A-Za-z0-9_]*\).*/\1/p' /etc/syslog-ng/syslog-ng.conf | head -1); \
      [ -n \"\$src\" ] || { echo 'ERROR: no source in syslog-ng.conf'; exit 1; }; \
      printf 'destination d_autotest { file(\"/var/log/syslog\" perm(0644)); };\nlog { source(%s); destination(d_autotest); };\n' \"\$src\" \
        >> /etc/syslog-ng/syslog-ng.conf; \
      syslog-ng -s"
}

# rsyslog reading /dev/log through imuxsock gets nothing from journald
# unless journald forwards.
journald_forward()
{
  vm "mkdir -p /etc/systemd/journald.conf.d; \
      printf '[Journal]\nForwardToSyslog=yes\n' > /etc/systemd/journald.conf.d/autotest.conf; \
      systemctl restart systemd-journald"
}

# The common systemd machine: devices, vhost_net, the user bus.
systemd_base() { udev_devices; systemd_modules; systemd_linger; }

# ---- each distro: <distro>_install, <distro>_setup ------------------------
# with the tools of the suites; of cloonix, bundle or package, python3 alone:
# both are tested with no network

# trixie: the default machine; its apt names the mirror here.
trixie_install()
{
  local p
  vm "cat > /etc/apt/sources.list << EOF2
deb [ trusted=yes allow-insecure=yes ] http://${MIRROR}/trixie trixie main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] http://${MIRROR}/trixie trixie-updates main contrib non-free non-free-firmware
deb [ trusted=yes allow-insecure=yes ] http://${MIRROR}/trixie-security trixie-security main contrib non-free non-free-firmware
EOF2"
  resolute_install
  # what baked.sh plays and no other: the pages in a browser, the canvas in
  # node, the books, the fuzz
  for p in chromium nodejs python3-sphinx libssl-dev clang \
           'libclang-rt-$(clang -dumpversion | cut -d. -f1)-dev'; do
    vm "${APT} install --no-install-recommends ${p}" || echo "WARNING: no ${p}, its tests are skipped"
  done
}
trixie_setup() { resolute_setup; }

# resolute: the base names the mirror already.
resolute_install()
{
  vm "${APT} update"
  vm "${APT} install --no-install-recommends python3 gcc libc6-dev uidmap rsyslog dbus dbus-user-session sudo iperf3 xz-utils"
}
resolute_setup() { systemd_base; adm_reads_syslog; systemd_enable rsyslog; }

# alpine: openrc (no user bus, no systemd cgroups), mdev (device modes in
# local.d), busybox (GNU tools added).
alpine_install()
{
  local p
  vm "apk update"
  for p in bash coreutils grep sed findutils procps-ng util-linux-misc tar gzip xz \
           python3 gcc musl-dev linux-headers shadow shadow-uidmap \
           rsyslog dbus sudo iperf3 iproute2; do
    vm "apk --allow-untrusted add ${p}" || echo "WARNING: apk add ${p} failed"
  done
}
alpine_setup()
{
  openrc_devices
  vm "rc-update del syslog boot 2>/dev/null; rc-service syslog stop 2>/dev/null; rc-update add rsyslog default; rc-update add dbus default"
  rsyslog_syslog_file
  vm "rc-service rsyslog restart"
}

# arch: the base names the mirror; no rsyslog in core/extra, syslog-ng
# writes /var/log/syslog.
arch_install() { vm "pacman -Sy --noconfirm --needed python gcc shadow syslog-ng dbus sudo iperf3 xz"; }
arch_setup() { systemd_base; syslogng_syslog_file; systemd_enable syslog-ng@default; }

# fedora45 and rocky: the base names the mirror and has selinux off; their
# rsyslog reads the journal (imjournal). fedora45 splits pam_systemd out,
# systemd-pam: with none user@ has no XDG_RUNTIME_DIR and fails, no bus.
FEDORA_PKGS="python3 gcc glibc-devel shadow-utils rsyslog dbus sudo tar gzip xz procps-ng util-linux iproute iperf3"
fedora45_install() { vm "dnf -y --nogpgcheck install ${FEDORA_PKGS} systemd-pam"; }
fedora45_setup() { systemd_base; rsyslog_syslog_file; systemd_enable rsyslog; }
rocky_install() { vm "dnf -y --nogpgcheck install ${FEDORA_PKGS}"; }
rocky_setup() { fedora45_setup; }

# leap: zypper; rsyslog gets /dev/log, journald forwards. gzip and xz only
# where the base has no command of that name: a busybox-gzip or busybox-xz
# provides it and conflicts.
leap_install()
{
  vm "${ZYP} python3 gcc glibc-devel shadow rsyslog dbus-broker sudo tar procps util-linux iproute2 iperf"
  vm "command -v gzip >/dev/null || ${ZYP} gzip"
  vm "command -v xz >/dev/null || ${ZYP} xz"
}
leap_setup() { systemd_base; rsyslog_syslog_file; journald_forward; systemd_enable rsyslog; }

# ---- the build ------------------------------------------------------------

boot_with_nat()
{
  local tries=0
  cp -vf ${BULK}/${SRC} ${BULK}/${QCOW2}
  sync
  cloonix cli ${NET} add kvm ${VMNAME} ram=2000 cpu=2 eth=1 ${QCOW2} --persistent
  while ! vm "echo" >/dev/null 2>&1; do
    tries=$((tries+1))
    [ ${tries} -ge 100 ] && { echo "FATAL: ${VMNAME} never answered ssh"; exit 1; }
    echo "${VMNAME} not ready, waiting 3 sec"
    sleep 3
  done
  cloonix cli ${NET} add nat nat
  cloonix cli ${NET} plug nat lan_nat
  cloonix cli ${NET} plug ${VMNAME} eth0 lan_nat
  # Whichever dhcp client the base has, each bringing the link up itself;
  # a base whose service already did it answers the ping below.
  vm "dhclient -4 eth0 2>/dev/null || dhcpcd -4 eth0 2>/dev/null || \
      udhcpc -i eth0 -n -q 2>/dev/null; true"
  tries=0
  while ! vm "ping -c1 -W2 ${MIRROR} >/dev/null 2>&1"; do
    tries=$((tries+1))
    [ ${tries} -ge 20 ] && { echo "FATAL: mirror ${MIRROR} not reachable"; exit 1; }
    echo "network not ready, waiting 3 sec"
    sleep 3
  done
}

# The tools by name, and gcc with a libc to link: a missing one fails the
# build, its name printed.
machine_check()
{
  vm "rc=0; for t in ${TOOLS}; do command -v \$t >/dev/null 2>&1 || { echo MISSING \$t; rc=1; }; done; \
      for t in ${TOOLS_OPT}; do command -v \$t >/dev/null 2>&1 || echo \"WARNING: no \$t, optional\"; done; \
      echo 'int main(void){return 0;}' > /tmp/cc.c; \
      gcc -o /tmp/cc /tmp/cc.c || { echo 'MISSING a libc to compile with'; rc=1; }; \
      rm -f /tmp/cc /tmp/cc.c; exit \$rc"
}

common_setup()
{
  machine_check
  vm "id user >/dev/null 2>&1 || useradd -m -s /bin/bash user"
  vm "mkdir -p /etc/sudoers.d; \
      echo 'user ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/user; chmod 440 /etc/sudoers.d/user; \
      grep -qE '^[@#]includedir /etc/sudoers.d' /etc/sudoers || echo '@includedir /etc/sudoers.d' >> /etc/sudoers"
  vm "grep -q '^user:' /etc/subuid || echo 'user:100000:65536' >> /etc/subuid; \
      grep -q '^user:' /etc/subgid || echo 'user:100000:65536' >> /etc/subgid"
  vm "h=\$(uname -n); grep -q \"\$h\" /etc/hosts || echo \"127.0.1.1 \$h\" >> /etc/hosts"
  # Ubuntu closes the user namespaces of the toy by AppArmor: opened, as the
  # user book says to
  vm "k=kernel.apparmor_restrict_unprivileged_userns; \
      [ -e /proc/sys/kernel/apparmor_restrict_unprivileged_userns ] || exit 0; \
      echo \"\$k=0\" > /etc/sysctl.d/60-autotest-userns.conf && sysctl -q -w \$k=0"
  vm "mkdir -p ${BULK}; chmod 755 /var/lib/cloonix; chmod 777 ${BULK}"
  vm "${FIREWALL_OFF}"
}

# Clean stop, verified by the vm leaving the topology: over the agent there
# is no session bus, poweroff on systemd 257 fails, the fallbacks do not
# need the bus.
poweroff_and_kill()
{
  local tries=0
  set +e
  vm "rm -f /etc/resolv.conf; sync; sleep 1; sync"
  vm "poweroff 2>/dev/null || systemctl --force poweroff 2>/dev/null || \
      { sync; echo o > /proc/sysrq-trigger; }"
  while cloonix cli ${NET} dump commands 2>/dev/null | grep -q " ${VMNAME} "; do
    tries=$((tries+1))
    [ ${tries} -ge 30 ] && { echo "FATAL: ${VMNAME} did not power off, ${QCOW2} is not usable"; exit 1; }
    echo "waiting for ${VMNAME} to power off"
    sleep 2
  done
  sleep 2
  cloonix stop ${NET}
  sleep 1
}

# The build file erased, then said.
build_undo()
{
  [ -n "${DONE}" ] && return
  DONE=1
  rm -f ${BULK}/${QCOW2}
  cloonix stop ${NET} >/dev/null 2>&1
  echo "FATAL: ${FINAL} not made, ${QCOW2} erased"
}

# build <distro>, in a subshell: kvm_autotest_<distro>.qcow2 made as its
# _build.qcow2 and renamed at its end; any other end erases the build file.
build()
{
  set +u
  DISTRO=$1
  SRC="${DISTRO}.qcow2"
  FINAL="kvm_autotest_${DISTRO}.qcow2"
  QCOW2="kvm_autotest_${DISTRO}_build.qcow2"
  DONE=""
  net_restart
  # A subshell stopped by a signal runs no EXIT trap after its exit.
  trap build_undo EXIT
  trap 'build_undo; exit 130' INT TERM HUP
  boot_with_nat
  set -e
  ${DISTRO}_install
  common_setup
  ${DISTRO}_setup
  syslog_check
  poweroff_and_kill
  mv -f ${BULK}/${QCOW2} ${BULK}/${FINAL} || exit 1
  holds ${DISTRO} > $(made_file ${DISTRO})
  DONE=1
  echo "${BULK}/${FINAL} done"
}

# state <distro>: its machine in bulk, its size and date, or missing and
# whether its base is there too; a build file left said.
state()
{
  local d=$1 q=${BULK}/kvm_autotest_$1.qcow2
  if [ -f ${q} ]; then
    printf "  %-30s %6s  %s%s\n" kvm_autotest_${d}.qcow2 "$(du -h ${q} | cut -f1)" \
           "$(date -r ${q} '+%F %T')" "$(is_old ${d} && echo ', old: --create makes it again')"
  elif [ -f ${BULK}/${d}.qcow2 ]; then
    printf "  %-30s %6s  %s\n" kvm_autotest_${d}.qcow2 missing "its base ${d}.qcow2 is in bulk"
  else
    printf "  %-30s %6s  %s\n" kvm_autotest_${d}.qcow2 missing \
           "its base ${d}.qcow2 too, --create builds both"
  fi
  [ -f ${BULK}/kvm_autotest_${d}_build.qcow2 ] && \
    echo "    kvm_autotest_${d}_build.qcow2: a build running, or one killed (--erase ${d})"
  true
}

# One --create or --erase at a time, whoever runs it: a file any user can
# open, flock needs no write access. Not the bulk: the image builders of
# vm_create, which --create runs for the bases, lock that one.
lock()
{
  local f=/tmp/builder_testqcow.lock
  [ -e ${f} ] || { : > ${f} && chmod 644 ${f}; } || { echo "FATAL: no lock file ${f}"; exit 1; }
  exec 9<${f}
  flock -n 9 || { echo "FATAL: a builder_testqcow.sh --create runs: wait for it, or stop it"; exit 1; }
}

usage()
{
  cat <<EOF
builder_testqcow.sh -- the machines of baked.sh and distro_baked.sh,
kvm_autotest_<distro>.qcow2 of ${BULK},
for ${DISTROS}

./builder_testqcow.sh --list [<distro>...]     in bulk or missing
./builder_testqcow.sh --create [<distro>...]   the missing and the old ones built
./builder_testqcow.sh --erase [<distro>...]    erased
./builder_testqcow.sh                          this text and the list

No distro named: every one. One made again: --erase it, then --create it.
--create builds the bases <distro>.qcow2 bulk lacks first, with
vm_create/cnt_kvm/doitall.sh --kvm (its log /var/log/doitall_cnt_kvm.log),
then the machines; it stops at the first machine that fails. It needs
cloonix installed and the mirror at ${MIRROR}.
Logs: ${LOGDIR}/<distro>.log
EOF
}

VERB=""
NAMES=""
for arg in "$@"; do
  case "${arg}" in
    --list|--create|--erase)
      [ -z "${VERB}" ] || { echo "FATAL: one of --list --create --erase"; exit 1; }
      VERB=${arg} ;;
    -h|--help) usage; exit 0 ;;
    -*) echo "unknown option: ${arg}"; echo "try: $0 --help"; exit 1 ;;
    *)  NAMES="${NAMES} ${arg}" ;;
  esac
done
for d in ${NAMES}; do
  case " ${DISTROS} " in
    *" ${d} "*) : ;;
    *) echo "FATAL: unknown distro '${d}', one of: ${DISTROS}"; exit 1 ;;
  esac
done
[ -n "${NAMES}" ] || NAMES=${DISTROS}
if [ -z "${VERB}" ]; then
  usage
  echo
  VERB=--list
fi
case "${VERB}" in
  --list)
    for d in ${NAMES}; do state ${d}; done
    exit 0 ;;
  --erase)
    lock
    for d in ${NAMES}; do
      if [ -f ${BULK}/kvm_autotest_${d}.qcow2 ] || [ -f ${BULK}/kvm_autotest_${d}_build.qcow2 ]; then
        rm -f ${BULK}/kvm_autotest_${d}.qcow2 ${BULK}/kvm_autotest_${d}_build.qcow2 $(made_file ${d})
        echo "kvm_autotest_${d}.qcow2 erased"
      fi
    done
    exit 0 ;;
esac
# The missing and the old machines; the bases bulk lacks built first by the doitall of
# vm_create/cnt_kvm, a machine whose base it did not build said at the end.
SELECTED=""
BASES=""
for d in ${NAMES}; do
  [ -f ${BULK}/kvm_autotest_${d}.qcow2 ] && ! is_old ${d} && continue
  SELECTED="${SELECTED} ${d}"
  [ -f ${BULK}/${d}.qcow2 ] || BASES="${BASES} ${d}"
done
if [ -z "${SELECTED}" ]; then
  echo "every machine asked is in bulk:"
  for d in ${NAMES}; do state ${d}; done
  exit 0
fi
command -v cloonix >/dev/null 2>&1 || { echo "FATAL: cloonix is not installed"; exit 1; }
# asked before any work: is the disk of the mirror there
"${ROOT}/vm_create/get_distro/check_www_links.sh" --served \
  $(echo "${SELECTED} " | sed 's/ trixie / trixie trixie-security /; s/ fedora45 / fedora /') || exit 1
lock
mkdir -p "${LOGDIR}"
START=$(date +%s)
NOBASE=""
if [ -n "${BASES}" ]; then
  echo "----------------------------------------------------------------------"
  echo " the bases first:${BASES}   ($(date '+%H:%M:%S'))"
  echo "----------------------------------------------------------------------"
  # fd 9 closed: the session doitall leaves must not hold the lock
  ${ROOT}/vm_create/cnt_kvm/doitall.sh --wait --kvm ${BASES} 9<&-
  for d in ${BASES}; do
    [ -f ${BULK}/${d}.qcow2 ] && continue
    NOBASE="${NOBASE} ${d}"
    SELECTED=$(echo ${SELECTED} | tr ' ' '\n' | grep -vx ${d} | tr '\n' ' ')
  done
fi
for d in ${SELECTED}; do
  log="${LOGDIR}/${d}.log"
  echo
  echo "----------------------------------------------------------------------"
  echo " kvm_autotest_${d}   ($(date '+%H:%M:%S'))"
  echo "----------------------------------------------------------------------"
  t0=$(date +%s)
  # fd 9 closed: the server the build starts must not hold the lock
  ( exec 9<&-; build ${d} ) 2>&1 | ( trap '' INT TERM HUP; exec tee "${log}" )
  rc=${PIPESTATUS[0]}
  if [ "${rc}" != "0" ]; then
    echo
    echo "======================================================================"
    echo " FAILED: kvm_autotest_${d}.qcow2 (exit ${rc}) after $(( $(date +%s) - t0 ))s"
    echo " log:    ${log}"
    echo " Nothing after this point has been built. Once fixed:"
    echo "./builder_testqcow.sh --create"
    echo "======================================================================"
    exit "${rc}"
  fi
  echo " ok: kvm_autotest_${d}.qcow2 in $(( $(date +%s) - t0 ))s"
done
END=$(date +%s)
echo
echo "======================================================================"
if [ -z "${NOBASE}" ]; then
  echo " ALL OK  (total $(( (END-START)/60 ))m $(( (END-START)%60 ))s)"
else
  echo " FAILED: no base built for${NOBASE}  (total $(( (END-START)/60 ))m $(( (END-START)%60 ))s)"
  echo " log:    /var/log/doitall_cnt_kvm.log"
fi
echo "======================================================================"
for d in ${NAMES}; do state ${d}; done
echo "======================================================================"
[ -z "${NOBASE}" ]
exit $?
}
