# autotest_common.sh - sourced by the scripts of build_tools/vmbuild that
# test what doitall.sh made, in kvm: baked.sh (trixie, deep), distro_baked.sh
# (every distro, fast), and builder_testqcow.sh, which makes their machines.
# The kvm of VMS on NET (nemo unless the caller names one), side by side,
# the toy in kvm2, the bundle in the others, a runner as "user" in each, logs
# in /home/user; none of them reaches the internet: baked.sh gives the bundles
# that of the tests (vms_outside). The inputs from ${HOME} (inputs_take), the images packed
# once (pack_images), then for a distro autotest_prepare, the runners,
# follow; at the end of each run the caller's ended <vm> <why>, which takes
# what the kvm gives (collect). baked.sh adds the autotap lan for the host
# browser (web_lan), web_ip of each kvm, autotap 10.9.9.3. HERE is
# build_tools/vmbuild.
NET="${NET:-nemo}"
. "${HERE}/baked_chain.sh"
BULK="/var/lib/cloonix/bulk"
DISTROS="trixie alpine arch fedora45 resolute rocky leap"
ROOT=$(cd "${HERE}/../.." && pwd)
KVM1="kvm1"
KVM2="kvm2"
KVM3="kvm3"
KVM4="kvm4"
VMS="${VMS:-${KVM1} ${KVM2}}"
kind_of() { [ "$1" = "${KVM2}" ] && echo toy || echo bundle; }
ram_of() { [ "$1" = "${KVM2}" ] && echo 4000 || echo 6000; }
web_ip() { case "$1" in ${KVM1}) echo ${WEBNET}.1 ;; ${KVM2}) echo ${WEBNET}.2 ;; ${KVM3}) echo ${WEBNET}.4 ;; *) echo ${WEBNET}.5 ;; esac; }
CPU="4"
TAP="autotap"
LAN="autolan"
WEBNET="10.9.9"
# What the suites and the runner call on a machine: builder_testqcow.sh
# refuses a machine missing one, the tests refuse to push to one.
TOOLS="bash tar gzip xz python3 gcc sudo newuidmap unshare setsid nohup pgrep pkill timeout ip truncate"
# The tap flow of testbigflows.py is measured only with this one.
TOOLS_OPT="iperf3"
# Modules for the demos and wifi tests, loaded here as root (a user container
# cannot); tun also gives /dev/net/tun to the containers (openvpn, tinc).
DEMO_MODULES="tun batman-adv openvswitch geneve wireguard nf_tables af_key xfrm_user esp4 vxlan mac80211_hwsim"
DEMO_PRESENT=""
PENDING=""
# The lines of a suite that say a failure: a step of a top_*.sh; a check of
# testitall.py or of a sub, a step of a sub, a checker of check_tree.sh, a
# demo of demo_test.py on two nets or on one, each failure a demo noted.
STEP_RE='^STEP FAILED: '
FAIL_RE='^FAILED:|^CHECK FAILED: |^      STEP .* FAILED|^  (FAIL|TIMEOUT|DIRTY|NOTE) |^  RUN .* (FAIL|TIMEOUT|DIRTY) '
# those of points.py: a point, a program or a file past its usual
GROWN_RE='^  (DEARER|BIGGER|GROWN) '
TMP=$(mktemp -d /tmp/autotest_XXXX)
# The images packed, links of those of bulk when they can be: no copy, and
# an image built again meanwhile changes nothing. In bulk, hidden from the
# servers, else in TMP; pack_drop at the end of the caller.
PACK=""
pack_drop() { [ -n "${PACK}" ] && [ "${PACK}" != "${TMP}" ] && rm -rf "${PACK}"; true; }
T_START=$(date +%s)
# Across runs: the sources.tar.gz last tested, runs.txt a line per run, the
# results of the last two runs of each name without their sources, the
# kinds of KERR of the last ten.
HIST=${HOME}/cloonix_baked_history

# Run as root in a machine, by builder_testqcow.sh and again by web_lan for
# a machine built before: every firewall service found is stopped, disabled
# and masked, its rules flushed, its name printed.
FIREWALL_OFF='
for s in firewalld ufw nftables iptables ip6tables; do
  if command -v systemctl >/dev/null 2>&1; then
    systemctl is-enabled -q $s 2>/dev/null || systemctl is-active -q $s 2>/dev/null || continue
    systemctl disable --now $s >/dev/null 2>&1
    systemctl mask $s >/dev/null 2>&1
    echo "firewall: $s found, stopped, disabled, masked"
  elif command -v rc-update >/dev/null 2>&1; then
    rc-update show | grep -qw $s || continue
    rc-service $s stop >/dev/null 2>&1
    rc-update del $s >/dev/null 2>&1
    echo "firewall: $s found, stopped, removed from the runlevels"
  fi
done
if command -v ufw >/dev/null 2>&1; then ufw disable >/dev/null 2>&1; fi
if command -v nft >/dev/null 2>&1; then nft flush ruleset 2>/dev/null; fi
for t in iptables ip6tables; do
  command -v $t >/dev/null 2>&1 || continue
  $t -P INPUT ACCEPT 2>/dev/null; $t -P FORWARD ACCEPT 2>/dev/null; $t -F 2>/dev/null
done
true'

# Stop the net and WAIT for it to be gone, then start it and wait until it
# answers: the lock outlives the process by a second or two.
net_restart()
{
  local tries=0
  set +e
  if cloonix cli ${NET} dump pid 2>/dev/null | grep -q cloonix_server; then
    cloonix stop ${NET}
  fi
  while cloonix cli ${NET} dump pid 2>/dev/null | grep -q cloonix_server; do
    tries=$((tries+1))
    [ ${tries} -ge 30 ] && { echo "FATAL: ${NET} will not stop"; exit 1; }
    sleep 2
  done
  tries=0
  while true; do
    said=$(cloonix start ${NET} 2>&1 | grep -v "^$")
    echo "${said}"
    case "${said}" in
      *"not a net of"*|*"not in config file"*)
        echo "FATAL: the cloonix installed here is older than this tree, it has no net ${NET}: install the bundle of this one first"
        exit 1 ;;
    esac
    sleep 2
    cloonix cli ${NET} dump pid 2>/dev/null | grep -q cloonix_server && break
    tries=$((tries+1))
    [ ${tries} -ge 15 ] && { echo "FATAL: ${NET} will not start"; exit 1; }
    sleep 2
  done
}

ssh_vm() { cloonix cli ${NET} ssh "$@"; }
scp_vm() { cloonix cli ${NET} scp "$@"; }

wait_ssh()
{
  local vm="$1" end=$(( $(date +%s) + 360 ))
  while ! ssh_vm ${vm} "echo" >/dev/null 2>&1; do
    [ $(date +%s) -ge ${end} ] && { echo "FATAL: ${vm} never answered ssh"; exit 1; }
    sleep 1
  done
  echo "${vm} answers"
  # Refused before anything is pushed: the machine lacks a tool of the suites.
  if ! ssh_vm ${vm} "rc=0; for t in ${TOOLS}; do command -v \$t >/dev/null 2>&1 || { echo MISSING \$t; rc=1; }; done; exit \$rc"; then
    echo "FATAL: ${vm} lacks a tool of TOOLS, its machine is older, made again by:"
    echo "./builder_testqcow.sh --erase ${distro}"
    echo "./builder_testqcow.sh --create ${distro}"
    exit 1
  fi
  if ! ssh_vm ${vm} "test -c /dev/kvm"; then
    echo "WARNING: no /dev/kvm in ${vm}: nested kvm is off on this host,"
    echo "         the kvm checks of the suites will fail (user book, Nested guests)"
  fi
}

# The nameserver of this host in both kvm, as the nat of cloonix takes it,
# its first ipv4 one that is not a loopback: no warning of a host with none
# (unreachable from kvm2, a failure at once, no route); readable by user, as
# a resolv.conf is; a dhcpcd (arch) told to leave it as it is, the phy test
# takes eth2 from it and it rewrote it with no nameserver. lo up: the alpine
# machine came with it down. A syslog that writes every line at once:
# rsyslog holds back a line equal to the one before it (RepeatedMsgReduction,
# on in resolute and leap) until another comes, and a test waits for it in
# vain. In kvm2, the limits a toy cannot force past raised: no warning of a
# buffer short of its size.
bench_host()
{
  local vm=$1
  ssh_vm ${vm} "f=/etc/dhcpcd.conf; [ ! -f \$f ] || grep -q '^nohook resolv.conf' \$f || \
                { echo 'nohook resolv.conf' >> \$f && { dhcpcd -n >/dev/null 2>&1; true; }; }" || \
    echo "WARNING: ${vm} lets its dhcpcd rewrite its resolv.conf"
  ssh_vm ${vm} "rm -f /etc/resolv.conf && echo 'nameserver 9.9.9.9' > /etc/resolv.conf && \
                chmod 644 /etc/resolv.conf" || \
    echo "WARNING: ${vm} has no nameserver"
  ssh_vm ${vm} "ip link set lo up" || echo "WARNING: ${vm} has no lo up"
  # each port of a lan writes four lines of the kernel, the lock of the
  # network held while the screen of the kvm takes them: the syslog has them
  ssh_vm ${vm} "sysctl -q -w kernel.printk=4" || \
    echo "WARNING: ${vm} writes its kernel log on its screen"
  ssh_vm ${vm} "f=\$(grep -l -i -E '^[[:space:]]*\\\$RepeatedMsgReduction[[:space:]]+on' \
                     /etc/rsyslog*.conf /etc/rsyslog.d/*.conf 2>/dev/null); \
                [ -z \"\$f\" ] || { sed -i -E 's/^[[:space:]]*\\\$RepeatedMsgReduction[[:space:]]+on/\$RepeatedMsgReduction off/I' \$f && \
                  { systemctl restart rsyslog 2>/dev/null || rc-service rsyslog restart; }; }; \
                sleep 1; logger -t autotest-repeat twice; logger -t autotest-repeat twice; sleep 2; \
                [ \$(grep -c 'autotest-repeat.*twice' /var/log/syslog) -ge 2 ]" || \
    echo "WARNING: ${vm} holds back a syslog line equal to the one before it"
  [ "$(kind_of ${vm})" = "toy" ] || return 0
  ssh_vm ${vm} "sysctl -q -w net.core.rmem_max=8388608 net.core.wmem_max=8388608 \
                fs.pipe-user-pages-soft=0" || \
    echo "WARNING: ${vm} keeps the buffer limits of its kernel"
}

# eth0 of every kvm and the tap on one lan, no route; also FIREWALL_OFF for
# an older machine. A failure warns, the suites run.
web_lan()
{
  local tries=0 vm ip
  cloonix cli ${NET} add tap ${TAP} || { echo "WARNING: add tap ${TAP} failed"; return; }
  while ! { cloonix cli ${NET} dump json | grep -q "\"${TAP}\"" && \
            [ -e /sys/class/net/${TAP} ]; }; do
    tries=$((tries+1))
    [ ${tries} -ge 30 ] && { echo "WARNING: no ${TAP}, the web of the kvm is not reachable"; return; }
    sleep 1
  done
  cloonix cli ${NET} plug ${TAP} ${LAN} || echo "WARNING: ${TAP} is not on ${LAN}"
  { sudo ip addr add ${WEBNET}.3/24 dev ${TAP} && sudo ip link set ${TAP} up; } || \
    echo "WARNING: ${TAP} has no ${WEBNET}.3: sudo ip addr add ${WEBNET}.3/24 dev ${TAP}; sudo ip link set ${TAP} up"
  for vm in ${VMS}; do
    ip=$(web_ip ${vm})
    cloonix cli ${NET} plug ${vm} eth0 ${LAN} || echo "WARNING: ${vm} is not on ${LAN}"
    ssh_vm ${vm} "${FIREWALL_OFF}" || echo "WARNING: ${vm} firewall not checked"
    ssh_vm ${vm} "ip addr add ${ip}/24 dev eth0 && ip link set eth0 up" || \
      echo "WARNING: ${vm} eth0 has no ${ip}"
    tries=0
    while ! ping -c1 -W1 ${ip} >/dev/null 2>&1; do
      tries=$((tries+1))
      if [ ${tries} -ge 10 ]; then
        echo "WARNING: ${vm} does not answer the ping at ${ip}, its eth0 and rules:"
        ssh_vm ${vm} "ip addr show eth0; nft list ruleset 2>/dev/null | head -40" || true
        break
      fi
    done
  done
}

# The internet of the tests in each bundle, debug/outside.py: two addresses
# that answer a ping, a nameserver, a page; the same on a host that has
# internet and on one that has none. A failure warns, the suites run.
vms_outside()
{
  local vm
  for vm in ${VMS}; do
    [ "$(kind_of ${vm})" = "bundle" ] || continue
    ssh_vm ${vm} "python3 /home/user/sources/debug/outside.py" || \
      echo "WARNING: ${vm} has no internet of the tests, outside.py did not start"
  done
}

# inputs_take [file...]: what doitall.sh of build_tools/vmbuild leaves in
# ${HOME}, the bundle, the toy, the sources whose tests run, and the files
# named; the sources copied, whatever becomes of the tree, the md5 of each
# in ${TMP}/inputs.txt; nested kvm said when off.
inputs_take()
{
  local f
  for f in cloonix-bundle.tar.gz cloonix-toy.tar.xz sources.tar.gz "$@"; do
    [ -f ${HOME}/${f} ] || { echo "FATAL: no ${HOME}/${f}"; exit 1; }
  done
  cp -f ${HOME}/sources.tar.gz ${TMP}/sources.tar.gz
  ( cd ${HOME} && md5sum sources.tar.gz cloonix-bundle.tar.gz cloonix-toy.tar.xz "$@" && \
    ls -l --time-style=+%F_%T sources.tar.gz cloonix-bundle.tar.gz cloonix-toy.tar.xz ) \
    > ${TMP}/inputs.txt
  for f in /sys/module/kvm_intel/parameters/nested /sys/module/kvm_amd/parameters/nested; do
    if [ -f ${f} ] && ! grep -qE '^(Y|1)$' ${f}; then
      echo "WARNING: nested kvm is off (${f}), see the user book, Nested guests"
    fi
  done
}

# images_build: the images of IMAGES bulk lacks built first, each by the
# doitall of vm_create that holds it, followed here: a qcow2 and a distro
# container by cnt_kvm, any other by cnt_kvm_demo. One still missing after
# is fatal in pack_images. Two launchers side by side: the second waits,
# then finds them there.
images_build()
{
  ( flock 8; images_build_missing 8>&- ) 8> /tmp/.autotest_images_$(id -u)
}
images_build_missing()
{
  local img names want="" kvm="" cnt="" demo=""
  names=$(${ROOT}/vm_create/cnt_kvm/doitall.sh --list | \
          sed -n 's/^\(base images\|containers only\) *: *//p')
  for img in ${IMAGES}; do
    { [ -e "${BULK}/${img}" ] || [ -f "${BULK}/${img}.tar.gz" ]; } && continue
    want="${want} ${img}"
    case "${img}" in
      *.qcow2) kvm="${kvm} ${img%.qcow2}" ;;
      *) case " $(echo ${names}) " in
           *" ${img} "*) cnt="${cnt} ${img}" ;;
           *) demo="${demo} ${img}" ;;
         esac ;;
    esac
  done
  [ -n "${want}" ] || return 0
  echo "--- the images bulk lacks, built first:${want} ---"
  [ -z "${kvm}" ] || ${ROOT}/vm_create/cnt_kvm/doitall.sh --wait --kvm ${kvm}
  [ -z "${cnt}" ] || ${ROOT}/vm_create/cnt_kvm/doitall.sh --wait --cnt ${cnt}
  [ -z "${demo}" ] || ${ROOT}/vm_create/cnt_kvm_demo/doitall.sh --wait ${demo}
  true
}

# The images of IMAGES and DEMO_IMAGES packed into ${PACK} once, for every
# distro: one of IMAGES missing is fatal, one of DEMO_IMAGES warns and its
# demo skips in the guest. A container image goes as <image>.tar.gz, the
# form the server extracts at the first add.
pack_images()
{
  local img
  for img in ${IMAGES}; do
    if [ ! -e "${BULK}/${img}" ] && [ ! -f "${BULK}/${img}.tar.gz" ]; then
      echo "FATAL: ${BULK}/${img} is missing, the suites need it; its build:"
      echo "tail -100 /var/log/doitall_cnt_kvm.log /var/log/doitall_cnt_kvm_demo.log"
      exit 1
    fi
  done
  echo "--- packing the images ---"
  # what a run killed left, a day old
  find ${BULK} -maxdepth 1 -name ".autotest_*" -mmin +1440 -exec rm -rf {} + 2>/dev/null
  PACK=$(mktemp -d ${BULK}/.autotest_XXXX 2>/dev/null) || PACK=${TMP}
  for img in ${IMAGES}; do
    [ "${img%.qcow2}" != "${img}" ] && continue
    pack_one ${img} || \
      { echo "FATAL: cannot pack ${BULK}/${img} whole, neither with a subuid map nor with sudo"; exit 1; }
  done
  # each form an image has a builder of, cnt_<img>.sh and kvm_<img>.sh
  for img in ${DEMO_IMAGES}; do
    if [ -f "${BULK}/${img}.qcow2" ]; then
      # a kvm image goes from bulk as it is, as the qcow2 of IMAGES
      DEMO_PRESENT="${DEMO_PRESENT} ${img}.qcow2"
    elif [ -f "${ROOT}/vm_create/cnt_kvm_demo/kvm_${img}.sh" ]; then
      echo "WARNING: ${BULK}/${img}.qcow2 is not built, its demo will skip in the guest"
    fi
    [ -f "${ROOT}/vm_create/cnt_kvm_demo/cnt_${img}.sh" ] || continue
    if [ ! -d "${BULK}/${img}" ] && [ ! -f "${BULK}/${img}.tar.gz" ]; then
      echo "WARNING: ${BULK}/${img} is not built, its demo will skip in the guest"
    elif pack_one ${img}; then
      DEMO_PRESENT="${DEMO_PRESENT} ${img}"
    else
      echo "WARNING: cannot pack ${BULK}/${img}, its demo will skip in the guest"
    fi
  done
  images_disc
}

# pack_one <img>: ${PACK}/<img>.tar.gz, a link of that of bulk. A directory
# is packed as cnt_common_pack does: its content, owners as numbers; built
# with --map-auto its files belong to subuids, so from the same map.
pack_one()
{
  local from=${BULK}/$1 to=${PACK}/$1.tar.gz
  if [ ! -d "${from}" ]; then
    ln ${from}.tar.gz ${to} 2>/dev/null || cp -f ${from}.tar.gz ${to}
    return
  fi
  unshare --map-root-user --map-auto -- \
    tar --numeric-owner -czf ${to} -C ${from} . 2>/dev/null || \
    sudo -n tar --numeric-owner -czf ${to} -C ${from} .
}

# The images on one read only disc for all the machines, whose own disks they
# are then not copied to, ten minutes of a host disk at 100%: an ext4 in
# bulk, made once, again when one of its images has changed. DISC empty when
# it cannot be: they are copied.
DISC=""
image_file()
{
  [ "${1%.qcow2}" != "$1" ] && echo ${BULK}/$1 || echo ${PACK}/$1.tar.gz
}
# <name> <size> and the date, or the sum of one packed for this run
image_key()
{
  local f=$(image_file $1) n
  n=$(basename ${f})
  if [ ${f} -ef ${BULK}/${n} ]; then
    stat -L -c "${n} %s %Y" ${f}
  else
    echo "${n} $(stat -c %s ${f}) $(md5sum < ${f} | cut -c1-32)"
  fi
}
images_disc()
{
  DISC=autotest_images.img
  ( flock 8; images_disc_make 8>&- ) 8> /tmp/.autotest_disc_$(id -u) || {
    echo "WARNING: no disc of the images, see above: they are copied in each machine"
    DISC=""; }
}
images_disc_make()
{
  local img d mb f=${BULK}/${DISC} mk=$(PATH=${PATH}:/usr/sbin:/sbin command -v mke2fs)
  local keys=$(for img in ${IMAGES} ${DEMO_PRESENT}; do image_key ${img}; done)
  [ -f ${f} ] && [ -s ${f}.txt ] && \
    [ -z "$(echo "${keys}" | grep -v -x -F -f ${f}.txt)" ] && return 0
  [ -n "${mk}" ] || { echo "WARNING: no mke2fs on this host, package e2fsprogs"; return 1; }
  # in PACK, which pack_drop removes: a run stopped here leaves nothing
  [ "${PACK}" != "${TMP}" ] || { echo "WARNING: ${BULK} cannot be written"; return 1; }
  d=${PACK}/disc
  mkdir ${d} || return 1
  for img in ${IMAGES} ${DEMO_PRESENT}; do
    ln $(image_file ${img}) ${d} 2>/dev/null || cp $(image_file ${img}) ${d} || \
      { rm -rf ${d}; return 1; }
  done
  mb=$(( $(du -cm ${d} | tail -1 | cut -f1) * 102 / 100 + 64 ))
  if [ $(df -Pm ${BULK} | awk 'END {print $4}') -lt $(( mb + 20000 )) ]; then
    echo "WARNING: ${mb} MB for the disc of the images would leave less than 20 GB in ${BULK}"
    rm -rf ${d}
    return 1
  fi
  echo "--- the disc of the images, ${mb} MB, made once ---"
  truncate -s ${mb}M ${d}.img && \
    ${mk} -q -F -t ext4 -O ^has_journal -m 0 -N 256 -L cloonix_img -d ${d} ${d}.img && \
    rm -rf ${d} ${f}.txt && mv -f ${d}.img ${f} && echo "${keys}" > ${f}.txt && return 0
  rm -rf ${d} ${d}.img
  return 1
}
# disc_mount <vm>: the disc of the images at /images of the machine
disc_mount()
{
  ssh_vm $1 'dev=$(blkid | sed -n "s/^\(\/dev\/[^:]*\):.*LABEL=.cloonix_img.*/\1/p" | head -1)
             mkdir -p /images && test -n "$dev" && mount -t ext4 -o ro,noload $dev /images'
}

# The tree packed from its root (./debug) or with its directory
# (sources/debug), in /home/user/sources either way.
push_sources()
{
  local vm="$1" strip=1
  tar tzf ${TMP}/sources.tar.gz | grep -q '^\(\./\)\?debug/top_testitall\.sh$' && strip=0
  scp_vm ${TMP}/sources.tar.gz ${vm}:/home/user
  ssh_vm ${vm} "rm -rf /home/user/sources && mkdir -p /home/user/sources && \
                tar xzf /home/user/sources.tar.gz -C /home/user/sources \
                    --strip-components=${strip} && \
                rm -f /home/user/sources.tar.gz && \
                chown -R user:user /home/user/sources && \
                test -f /home/user/sources/debug/top_testitall.sh" || \
    { echo "FATAL: no debug/top_testitall.sh in the sources of ${vm}"; exit 1; }
}

# the selftests of the radios are in it, for debug/, wherever it is played
push_debug()
{
  local f=cloonix-debug.tar.gz
  { scp_vm ${HOME}/${f} $1:/home/user && ssh_vm $1 "chmod 644 /home/user/${f}"; } || \
    echo "WARNING: no ${HOME}/${f} in $1, that doitall.sh makes with the bundle: the selftests of the sat, the lte, the nr and the bt fail there"
}

# push_images <vm>: IMAGES and, of the demo images there, those demo_of <vm>
# names, none unless the caller has its own demo_of.
demo_of() { :; }
push_images()
{
  local vm="$1" img demo="" f disc=""
  if [ -n "${DISC}" ]; then
    disc_mount ${vm} && disc=1 || \
      echo "WARNING: ${vm} does not mount the disc of the images, they are copied"
  fi
  for img in $(demo_of ${vm}); do
    case " ${DEMO_PRESENT} " in *" ${img} "*) demo="${demo} ${img}" ;; esac
  done
  for img in ${IMAGES} ${demo}; do
    f=$(basename $(image_file ${img}))
    # a file at its place in bulk, that of the disc under it
    if [ -n "${disc}" ] && ssh_vm ${vm} "f=${BULK}/${f}; touch \$f && mount --bind /images/${f} \$f && \
         { su user -c \"head -c 1 \$f\" > /dev/null || { umount \$f; false; }; }"; then
      echo "${vm} has ${img} in bulk, from the disc"
    else
      scp_vm $(image_file ${img}) ${vm}:${BULK} > /dev/null
      echo "${vm} has ${img} in bulk"
    fi
  done
}

# Guest bulk images owned by the user: they run in a user namespace, the
# real user's path and the harder one, the one to test.
own_bulk()
{
  local vm="$1"
  ssh_vm ${vm} "chown user:user ${BULK}
                for f in ${BULK}/*; do
                  grep -q \" \$f \" /proc/mounts || chown -R user:user \$f
                done"
  echo "${vm} bulk owned by user"
}

# The modules the demo images need, loaded in the guest kernel as root
# before the suite runs as user. Best effort: a module the guest kernel does
# not carry warns, and the demo that needs it will skip or say so.
load_modules()
{
  local vm="$1" m
  for m in ${DEMO_MODULES}; do
    # no radio of its own: every radio is a container's
    local args=""
    [ "${m}" = "mac80211_hwsim" ] && args="radios=0"
    if ssh_vm ${vm} "modprobe ${m} ${args} 2>/dev/null"; then
      echo "${vm} loaded ${m}"
    else
      echo "WARNING: ${vm} has no ${m} module, a demo that needs it will skip"
    fi
  done
  ssh_vm ${vm} "test -c /dev/net/tun" || \
    echo "WARNING: ${vm} has no /dev/net/tun, openvpn and tinc demos will skip"
}

install_bundle()
{
  local vm="$1"
  scp_vm ${HOME}/cloonix-bundle.tar.gz ${vm}:/root
  ssh_vm ${vm} "cd /root && tar xzf cloonix-bundle.tar.gz && cd cloonix-bundle && ./install_cloonfs"
}

# package_cmd <distro> install|remove: by the manager of the distro, with
# nothing of a repository: the machines of a distro have no nat
package_cmd()
{
  case "$1 $2" in
    "resolute install"|"trixie install") echo "dpkg -i /root/cloonix_*_amd64.deb" ;;
    "resolute remove"|"trixie remove") echo "dpkg -P cloonix" ;;
    "arch install") echo "pacman -U --noconfirm /root/cloonix-*.pkg.tar.*" ;;
    "arch remove") echo "pacman -R --noconfirm cloonix" ;;
    "alpine install") echo "apk add --no-network --allow-untrusted /root/cloonix-*.apk" ;;
    "alpine remove") echo "apk del --no-network cloonix" ;;
    "leap install") echo "zypper --non-interactive --no-remote install --allow-unsigned-rpm /root/cloonix-*.x86_64.rpm" ;;
    "leap remove") echo "zypper --non-interactive --no-remote remove cloonix" ;;
    *" install") echo "{ dnf install -y --disablerepo='*' --nogpgcheck /root/cloonix-*.x86_64.rpm || rpm -i --nosignature /root/cloonix-*.x86_64.rpm; }" ;;
    *" remove") echo "dnf remove -y --disablerepo='*' cloonix" ;;
  esac
}

# packages_made: those of cloonix_packages are of the build under test; a
# doitall.sh quick makes none, those of a build before are not its
packages_made()
{
  [ "$(cat ${HOME}/cloonix_packages/made_with 2>/dev/null)" = \
    "$(md5sum < ${HOME}/sources.tar.gz)" ]
}

# leap_one_db <vm>: an image of leap made before rpm_one_db of vm_create has
# two databases of its packages, zypper may read the one that does not know
# python3; the fuller one stays. What they know of python3 is said.
leap_one_db()
{
  ssh_vm $1 'a=/var/lib/rpm; b=/usr/lib/sysimage/rpm; ls -ld $a $b
    na=$(rpm --dbpath $a -qa | wc -l); nb=$(rpm --dbpath $b -qa | wc -l)
    echo "rpm: $na packages in $a, $nb in $b"
    if [ -d $a ] && [ ! -L $a ]; then
      if [ $na -gt $nb ]; then mv $b $b.old; mv $a $b; else mv $a $a.old; fi
      ln -s ../../usr/lib/sysimage/rpm $a
      rm -rf /var/cache/zypp/solv/@System
    fi
    rpm -q --whatprovides python3 /usr/bin/python3; true'
}

# install_package <vm> <distro>: the package installed, removed, nothing of
# it left but what is of the users, installed again and tested. One refused
# is said, PACKAGE_KO, and the bundle takes its place: its tests are played.
install_package()
{
  local vm=$1 distro=$2 left p
  case ${distro} in
    trixie|resolute) p="cloonix_*_amd64.deb" ;;
    arch) p="cloonix-*.pkg.tar.*" ;;
    alpine) p="cloonix-*.apk" ;;
    *) p="cloonix-*.x86_64.rpm" ;;
  esac
  p=$(ls ${HOME}/cloonix_packages/${p} 2>/dev/null || true)
  if [ -z "${p}" ]; then
    echo "PACKAGE_KO ${distro}: not in ~/cloonix_packages; the bundle instead"
    install_bundle ${vm}
    return
  fi
  scp_vm ${p} ${vm}:/root
  [ ${distro} != leap ] || leap_one_db ${vm}
  if ! ssh_vm ${vm} "$(package_cmd ${distro} install) && $(package_cmd ${distro} remove)"; then
    echo "PACKAGE_KO ${distro}: refused by its manager, see above; the bundle instead."
    install_bundle ${vm}
    return
  fi
  left=$(cloonix cli ${NET} ssh ${vm} "ls -d /usr/libexec/cloonix /usr/bin/cloonix /usr/share/cloonix 2>/dev/null; true")
  [ -z "${left}" ] || echo "PACKAGE_KO ${distro}: left after its removal: ${left}"
  ssh_vm ${vm} "$(package_cmd ${distro} install)"
  echo "PACKAGE_OK ${distro}: $(package_cmd ${distro} install)"
}

# toy_put <vm> <tar.xz>...: in /home/user, where top_testitalltoy.sh looks.
toy_put()
{
  local vm="$1" t
  shift
  for t in "$@"; do
    scp_vm ${HOME}/${t} ${vm}:/home/user
    ssh_vm ${vm} "chown user:user /home/user/${t} && chmod 644 /home/user/${t}"
  done
}

# The runner of a kvm: runner_write (suite), runner_start. Logs in
# /home/user:
#   results_outputs.log   the suite, a summary, its KERR lines at the end
#   kerr1_outputs.log     those KERR lines alone
# kvm1 runs the bundle, kvm2 the toy.
runner_write()
{
  local vm="$1" suite="$2" cmd="$3" expect="$4" prep toylogs=""
  prep=$(( $(date +%s) - T_START ))
  # the toys of top_testitalltoy.sh, NETS and SPECIAL_NET, a file each
  [ "$(kind_of ${vm})" = "toy" ] && toylogs="/home/user/cloonix_kerr/nemo.log /home/user/cloonix_kerr/mito.log /home/user/cloonix_kerr/fido.log"
  cat > ${TMP}/autotest_run.sh << EOF
#!/bin/bash
# autotest_run.sh - written by build_tools/vmbuild: in ${vm} as user, ${suite}:
# ${cmd}
# The spare interfaces of the outside vm, for the phy sub test: eth1 for
# macvlan, eth2 for absorb. eth0 is the lifeline and never named here.
export TESTITALL_PHY=eth1
export TESTITALL_PHY_ABSORB=eth2
# the turns of the floods and of the storm, granted by follow() of the host
export TESTITALL_FLOWS_TURN=/home/user/flows_turn
rm -rf \${TESTITALL_FLOWS_TURN}
LOG=/home/user/results_outputs.log
KERR1=/home/user/kerr1_outputs.log
KINDS=/home/user/kerr_kinds.txt
# the kinds reviewed as made on purpose: a run whose every kind is there,
# and PASSED, is perfect
ACCEPTED=/home/user/sources/debug/kerr_accepted.txt
SYSLOG=/var/log/syslog
# The KERR lines of every toy, its proxymous included, copied by the toys.
TOYLOGS="${toylogs}"
rm -f \${LOG} \${KERR1} \${KINDS}

# The KERR lines of the syslogs as they come, tail -F picking the toy's up
# when they appear, one tail per file: a line written in two pieces is not
# cut by the lines of another file. kerr_stop ends the tails, the greps
# follow them. The copies top_testitalltoy.sh makes of the toys' lines
# (KERR-TOY) are read here from the toys' own files; the run told again by
# run_report.py (KERR-RUN) is the results file already.
kerr_follow() { local f; : > \$1; for f in \${SYSLOG} \${TOYLOGS}; do tail -n0 -F \${f} 2>/dev/null | grep --line-buffered -E "KERR|CLOONIX-PHASE" | grep --line-buffered -v -E "KERR-TOY:|KERR-RUN:" >> \$1 & done; }
kerr_stop() { local f; for f in \${SYSLOG} \${TOYLOGS}; do pkill -f "tail -n0 -F \${f}\$"; done; }

summary()
{
  local rc=\$1 t=\$2 nb_ok nb_skip nb_others nb_toyno nb_nobulk nb_step nb_fail nb_kerr nb_trace nb_new verdict d
  nb_ok=\$(grep -v "^      \[" \${LOG} | grep -c "ok in")
  nb_skip=\$(grep "^  SKIP  " \${LOG} | grep -c " no image: ")
  nb_others=\$(grep "^  SKIP  " \${LOG} | grep -c " plays the others")
  nb_toyno=\$(grep "^  SKIP  " \${LOG} | grep -c " toy: not possible")
  nb_nobulk=\$(grep -c "SKIP .*a toy run \\(takes no image of bulk\\|makes no kvm\\)" \${LOG})
  nb_step=\$(grep -c "${STEP_RE}" \${LOG})
  nb_fail=\$(grep -c -E "${FAIL_RE}" \${LOG})
  nb_trace=\$(grep -cE "line:[0-9]+ TRACE " \${KERR1})
  nb_kerr=\$(( \$(wc -l < \${KERR1}) - nb_trace ))
  d=\$(( \$(date +%s) - t ))
  if [ -f \${KINDS} ] && [ -f \${ACCEPTED} ]; then
    nb_new=\$(LC_ALL=C sort \${ACCEPTED} | LC_ALL=C comm -23 \${KINDS} - | wc -l)
  else
    nb_new="unknown, no \${KINDS} or no \${ACCEPTED}"
  fi
  if [ \${rc} -ne 0 ]; then verdict="FAILED (exit \${rc})"
  elif [ "\${nb_new}" = "0" ]; then verdict="PASSED, perfect: every KERR kind reviewed"
  else verdict="PASSED"; fi
  echo
  echo "=========================================================="
  echo "SUMMARY ${suite} in ${vm}: \${verdict}"
  echo "=========================================================="
  echo "  duration:           \${d}s"
  echo "  preparation:        ${prep}s (host side, before the suite)"
  echo "  total:              \$(( d + ${prep} ))s"
  echo "  phases reached:"
  grep -E "^[0-9]+\\.[0-9]* " \${LOG} | sed "s/^/    /"
  echo "  steps failed:       \${nb_step}"
  grep "${STEP_RE}" \${LOG} | sed -e "s/^STEP FAILED: /    /" -e "s/, the run goes on\$//"
  echo "  checks ok:          \${nb_ok}"
  echo "  demos skipped:      \${nb_skip} (image not in the bulk of this kvm, see DEMO_IMAGES)"
  [ \${nb_others} -eq 0 ] || echo "  demos of demos:     \${nb_others} (all.py plays the others, each tested on its own)"
  [ \${nb_toyno} -eq 0 ] || echo "  demos not for a toy: \${nb_toyno} (TOY_NO of demo_test.py)"
  [ \${nb_nobulk} -eq 0 ] || echo "  skipped, no image of bulk: \${nb_nobulk} (the toy run, /tmp/test_skips.txt and /tmp/demo_skips.txt)"
  grep "^  SKIP  " \${LOG} | awk '!seen[\$0]++' | sed "s/^/  /"
  echo "  failed:             \${nb_fail}"
  grep -E "${FAIL_RE}" \${LOG} | sed "s/^/    /"
  echo "  KERR lines of syslog during the suite: \${nb_kerr} (folded and listed at the end of this file)"
  echo "  TRACE lines of the recorders, before a fault, at a failure, at the check recorders: \${nb_trace}"
  echo "  KERR kinds not reviewed: \${nb_new} (not in debug/kerr_accepted.txt: new, or not on purpose)"
  [ -f \${ACCEPTED} ] && LC_ALL=C sort \${ACCEPTED} | LC_ALL=C comm -23 \${KINDS} - 2>/dev/null | head -40 | cut -c1-200 | sed "s/^/    /"
  if grep -q -E "${GROWN_RE}" \${LOG}; then
    echo "  test points past their usual (points.py, their table is above):"
    grep -E "${GROWN_RE}" \${LOG} | sed "s/^/  /"
  fi
  if grep -q -E "^  MAX " \${LOG}; then
    echo "  maximum flows (testbigflows.py, udp and frames at 1% loss at most):"
    grep -E "^  MAX " \${LOG} | awk '!seen[\$0]++' | sed "s/^/  /"
    awk '/^  LOW /{on=1; print; next} on && /^      /{print; next} {on=0}' \${LOG} | awk '!seen[\$0]++' | sed "s/^/  /"
  fi
  echo "=========================================================="
  if [ \${rc} -ne 0 ]; then
    echo
    for i in 1 2 3 4 5; do
      echo "FAILED FAILED FAILED  ${suite} in ${vm} exited \${rc}  FAILED FAILED FAILED"
    done
    echo
  fi
}

# SIGURG asks the trace recorders: the suite must neither block nor ignore it
echo "signals of the suite shell, SIGURG (23) in neither: \$(grep -E "^Sig(Blk|Ign)" /proc/self/status | tr -s '\\t\\n' '  ')" > \${LOG}
sudo -n truncate -s 0 \${SYSLOG}
# The syslog path is proven before the KERR counts are trusted.
python3 -c 'import syslog; syslog.syslog("autotest-probe")'; sleep 2
grep -q autotest-probe \${SYSLOG} || \
  { echo "WARNING: nothing reaches \${SYSLOG}, the KERR logs will be empty"; \
    systemctl status rsyslog syslog-ng@default 2>&1 | grep -E "Active|Loaded" ; } >> \${LOG}
kerr_follow \${KERR1}
t0=\$(date +%s)
cd /home/user/sources/debug
( ${cmd} ) 2>&1 | python3 -u progress.py ${expect} >> \${LOG}
rc=\${PIPESTATUS[0]}
sleep 2
kerr_stop
# Fold the whole KERR log into the one results file, so it is complete on its
# own and a single file is enough to hand over: the output, the summary, then
# every KERR line the suite produced. The kinds first, for the summary, the
# faults of the host and of the toys run_report.py told among them.
python3 /home/user/sources/debug/kerr_triage.py --kinds \${KINDS} --faults \${SYSLOG} \${KERR1} > /tmp/kerr_triage.txt 2>&1
summary \${rc} \${t0} >> \${LOG}
{ echo; cat /tmp/kerr_triage.txt; \\
  echo; echo "=========================================================="; \\
  echo "all KERR lines of syslog during the suite (\$(wc -l < \${KERR1}) lines)"; \\
  echo "=========================================================="; \\
  cat \${KERR1} 2>/dev/null; } >> \${LOG}
if [ \${rc} -ne 0 ]; then
  { echo "--- the machine ---"; ls -ld /var/lib/cloonix /var/lib/cloonix/bulk; ls -l /var/lib/cloonix/bulk; \\
    ls -l /var/lib/cloonix/*/dtach/ 2>/dev/null; \\
    echo "kernel.io_uring_disabled = \$(cat /proc/sys/kernel/io_uring_disabled 2>&1)"; \\
    grep -E "^(kvm|openvswitch|vhost|tun)" /proc/modules; \\
    free -m; grep -E "^(pswpin|pswpout|pgmajfault|allocstall|oom_kill)" /proc/vmstat; } >> \${LOG} 2>&1
  { echo "--- dmesg ---"; sudo -n dmesg | tail -20; \\
    echo "--- dmesg: every oom kill ---"; \\
    sudo -n dmesg | grep -E "invoked oom-killer|oom-kill:|Killed process|oom_reaper" | tail -20; \\
    echo "--- dmesg: stalls, lockups, full tables ---"; \\
    sudo -n dmesg | grep -i -E "stall|lockup|hung|blocked for|clocksource|backlog|table full|throttl" | tail -20; \\
    echo "--- pressure, file systems ---"; \\
    grep -H . /proc/pressure/cpu /proc/pressure/io /proc/pressure/memory 2>/dev/null; \\
    df -T /tmp /home /var/log ${BULK}; uname -r; nproc; \\
    sudo -n sh -c "cat /sys/kernel/debug/sched/features 2>/dev/null || echo '(no debugfs)'" | head -3; } >> \${LOG} 2>&1
  for f in /var/lib/cloonix/*/dtach/*.stderr \\
           /home/user/testitalltoy/*/rootfs/cloonix/cloonfs/var/lib/cloonix/*/dtach/*.stderr \\
           /home/user/testitalltoy/*/rootfs/root/cloonix-init-starter.log; do
    [ -f "\${f}" ] && { echo "--- \${f} ---"; tail -30 "\${f}"; } >> \${LOG}
  done
  echo >> \${LOG}
  echo "RESULTS COMPLETE: ${suite} in ${vm} FAILED. This file is final." >> \${LOG}
  exit \${rc}
fi
echo >> \${LOG}
echo "RESULTS COMPLETE: ${suite} in ${vm} PASSED. This file is final." >> \${LOG}
EOF
}

# su gives no session: the two variables name the bus of the lingering user@
# (its cgroups); exec'd through python and setsid -f to reset signals.
runner_start()
{
  local vm="$1"
  scp_vm ${TMP}/autotest_run.sh ${vm}:/home/user
  ssh_vm ${vm} "chown user:user /home/user/autotest_run.sh; chmod 755 /home/user/autotest_run.sh"
  cat > ${TMP}/autotest_launch.py << EOF
import os, signal
for s in (signal.SIGINT, signal.SIGQUIT, signal.SIGTERM, signal.SIGPIPE,
          signal.SIGCHLD):
    signal.signal(s, signal.SIG_DFL)
signal.pthread_sigmask(signal.SIG_SETMASK, [])
os.execv("/home/user/autotest_run.sh", ["/home/user/autotest_run.sh"])
EOF
  scp_vm ${TMP}/autotest_launch.py ${vm}:/home/user
  ssh_vm ${vm} "command -v systemctl > /dev/null || exit 0; u=\$(id -u user); \
                test -S /run/user/\$u/bus || echo \"WARNING: no user bus for user \
in ${vm}: linger \$(loginctl show-user user -p Linger --value 2>&1), user@\$u \
\$(systemctl is-active user@\$u 2>&1) (\$(journalctl -b -u user@\$u -o cat --no-pager 2>&1 | \
grep -v '^Starting\|^Failed to start\|Failed with result\|Consumed\|Main process exited' | \
tail -n 3 | tr '\n' ' ')), in /run/user/\$u: \$(ls /run/user/\$u 2>&1 | tr '\n' ' '), \
pam_systemd: \$(ls /usr/lib*/security/pam_systemd.so 2>/dev/null || echo none)\""
  ssh_vm ${vm} "su - user -c 'XDG_RUNTIME_DIR=/run/user/\$(id -u) \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/\$(id -u)/bus \
                CLOONIX_TOY_CGROUPM=${CLOONIX_TOY_CGROUPM} \
                setsid -f nohup python3 /home/user/autotest_launch.py \
                > /home/user/autotest_run.err 2>&1 </dev/null'" || return 1
  case " ${PENDING} " in
    *" ${vm} "*) : ;;
    *) PENDING="${PENDING} ${vm}" ;;
  esac
}

# prepare_vm <vm>: a kvm that boots, filled: the sources, the selftests, the
# modules, and in a bundle the images and the installation, in a toy the toy
# and those toys_put_of <vm> of the caller names.
toys_put_of() { :; }
prepare_vm()
{
  local vm=$1
  wait_ssh ${vm}
  push_sources ${vm}
  push_debug ${vm}
  # the toy run takes no image of bulk
  if [ "$(kind_of ${vm})" = "bundle" ]; then
    push_images ${vm}
    own_bulk ${vm}
  fi
  load_modules ${vm}
  bench_host ${vm}
  if [ "$(kind_of ${vm})" = "bundle" ]; then
    if [ -n "${DIST}" ] && packages_made; then
      install_package ${vm} ${DIST}
    else
      install_bundle ${vm}
    fi
  else
    toy_put ${vm} cloonix-toy.tar.xz $(toys_put_of ${vm})
    # the site of a user who has nothing yet (sub_toy_first.py)
    ssh_vm ${vm} "mkdir -p /home/user/cloonix_site/cnt_bulk" && \
      scp_vm $(image_file trixie) ${vm}:/home/user/cloonix_site/cnt_bulk > /dev/null && \
      ssh_vm ${vm} "chown -R user:user /home/user/cloonix_site" || \
      echo "WARNING: ${vm} has no cloonix_site, the first download of a toy is not tested"
  fi
  # what was just copied reaches the disk now, not in the middle of a test
  cloonix cli ${NET} ssh ${vm} sync
}

# autotest_prepare <distro>: NET restarted, the kvm of VMS of that distro
# booted and prepared side by side, what each said one after the other; one
# that could not be is named in UNREADY, for the caller to end it, the
# others go on.
UNREADY=""
PREP_PIDS=""
# prep_stop: what a launcher stopped meanwhile left behind
prep_stop() { local p; for p in ${PREP_PIDS}; do pkill -P ${p}; kill ${p}; done 2>/dev/null; true; }
autotest_prepare()
{
  local image vm pid
  distro="${1:-trixie}"
  set -e
  T_START=$(date +%s)
  case " ${DISTROS} " in
    *" ${distro} "*) : ;;
    *) echo "FATAL: '${1}' is not a distro of the autotest, one of: ${DISTROS}"; exit 1 ;;
  esac
  image="kvm_autotest_${distro}.qcow2"
  if [ ! -f "${BULK}/${image}" ]; then
    echo "FATAL: ${BULK}/${image} is missing: ./builder_testqcow.sh --create ${distro}"
    exit 1
  fi
  echo "======================================================================"
  echo " $(basename $0): ${image} on ${NET}"
  for vm in ${VMS}; do
    echo "   ${vm}  cloonix-$(kind_of ${vm} | sed 's/bundle/bundle.tar.gz/;s/toy/toy.tar.xz/')"
  done
  echo "======================================================================"
  net_restart
  set -e
  # Four interfaces each: eth0 stays the lifeline (autolan of baked.sh),
  # the others are spare so the guest's cloonix can macvlan and absorb
  # them (the phy sub test) without touching the connection.
  PREP_PIDS=""
  for vm in ${VMS}; do
    ( set -e
      add="cloonix cli ${NET} add kvm ${vm} ram=$(ram_of ${vm}) cpu=${CPU} eth=4"
      if [ -z "${DISC}" ] || [ "$(kind_of ${vm})" = toy ]; then
        ${add} ${image}
      else
        ${add} added_cdrom=${DISC} ${image} || ${add} ${image}
      fi
      prepare_vm ${vm} ) > ${TMP}/prepare_${vm}.txt 2>&1 &
    PREP_PIDS="${PREP_PIDS} $!"
  done
  UNREADY=""
  set -- ${PREP_PIDS}
  for vm in ${VMS}; do
    pid=$1
    shift
    wait ${pid} || UNREADY="${UNREADY} ${vm}"
    echo "--- preparing ${vm} ---"
    cat ${TMP}/prepare_${vm}.txt
  done
  PREP_PIDS=""
  sync
  [ -z "${UNREADY}" ] || echo "WARNING: not prepared, the others go on:${UNREADY}"
  echo "--- prepared in $(( $(date +%s) - T_START ))s ---"
}

# collect <vm> <suite> <toy dir or ""> <dest>: what the kvm gives back,
# packed there by root with debug/handback.sh of this tree (that of the
# tests may be older): the logs of its runner, the KERR lines of the launch
# of the suite, the files the suite bounds; 1 when it gives nothing.
collect()
{
  local vm=$1 suite=$2 toys=$3 dest=$4
  [ -f ${TMP}/autotest_collect.sh ] || cat > ${TMP}/autotest_collect.sh << 'EOF'
#!/bin/bash
# autotest_collect.sh <suite> [toy directory] - in a kvm of the autotest, as
# root: /tmp/autotest_vm.tar.gz
. /tmp/autotest_handback.sh
export HOME=/home/user
name=${1%.sh}
name=${name#top_}
eval "$(handback_kerr_cmd $1)" > /tmp/kerr_${name}.txt 2>/dev/null
tar czf /tmp/autotest_vm.tar.gz --ignore-failed-read /tmp/kerr_${name}.txt \
    /home/user/results_outputs.log /home/user/kerr1_outputs.log \
    /home/user/kerr_kinds.txt /home/user/autotest_run.err \
    /home/user/.cache/cloonix/testbigflows_*.hist \
    /home/user/.cache/cloonix/steps_*.hist \
    /home/user/.cache/cloonix/demos_*.hist \
    /home/user/.cache/cloonix/points_*.hist \
    $(handback_files $1 $2) 2>/dev/null
test -s /tmp/autotest_vm.tar.gz
EOF
  mkdir -p ${dest}
  scp_vm ${ROOT}/debug/handback.sh ${vm}:/tmp/autotest_handback.sh && \
  scp_vm ${TMP}/autotest_collect.sh ${vm}:/tmp/autotest_collect.sh && \
  ssh_vm ${vm} "bash /tmp/autotest_collect.sh ${suite} ${toys}" && \
  scp_vm ${vm}:/tmp/autotest_vm.tar.gz ${TMP}/collected.tar.gz && \
  tar xzf ${TMP}/collected.tar.gz -C ${dest}
}

# kinds_since <name> <kerr_kinds.txt> <out>: the kinds of KERR of a run of
# name compared with those of the run of name before, into out; kept in HIST.
kinds_since()
{
  local name=$1 new=$2 out=$3 prev
  [ -f ${new} ] || return 0
  mkdir -p ${HIST}/kinds
  prev=$(ls ${HIST}/kinds/${name}_*.txt 2>/dev/null | tail -1)
  if [ -n "${prev}" ]; then
    { echo "kinds of KERR new since ${prev##*/}:"
      LC_ALL=C comm -13 ${prev} ${new} | sed "s/^/  /"
      echo "gone since ${prev##*/}:"
      LC_ALL=C comm -23 ${prev} ${new} | sed "s/^/  /"; } > ${out}
  else
    echo "kinds of KERR: no run of ${name} before" > ${out}
  fi
  cp -f ${new} ${HIST}/kinds/${name}_$(date +%Y%m%d_%H%M%S).txt
  ls ${HIST}/kinds/${name}_*.txt | head -n -10 | xargs -r rm -f
}

# flows_put <name> <vm>, flows_take <name> <dest>: the histories of a kvm
# (~/.cache/cloonix), the maximum flows of testbigflows.py, the step times
# of steps.sh, the demo times of demo_test.py and the test points of
# points.py, kept in HIST from run to run of name, so that their LOW, SLOWER
# and DEARER lines tell a fall from one bake to the next; that of host_state.py stays with its kvm, made anew. The
# maxima of a quick run that has none yet are those of the whole runs: the
# same measures.
flows_put()
{
  local name=$1 vm=$2 f ok=1
  if ! ls ${HIST}/flows/${name}/testbigflows_*.hist >/dev/null 2>&1; then
    mkdir -p ${HIST}/flows/${name}
    cp -f ${HIST}/flows/${name/quick_/}/testbigflows_*.hist ${HIST}/flows/${name}/ 2>/dev/null || true
  fi
  ls ${HIST}/flows/${name}/*.hist >/dev/null 2>&1 || return 0
  ssh_vm ${vm} "mkdir -p /home/user/.cache/cloonix" || ok=0
  for f in ${HIST}/flows/${name}/*.hist; do
    scp_vm ${f} ${vm}:/home/user/.cache/cloonix > /dev/null || ok=0
  done
  ssh_vm ${vm} "chown -R user:user /home/user/.cache" || ok=0
  [ ${ok} = 1 ] || echo "WARNING the histories not put in ${vm}: this run has none to compare with"
}

flows_take()
{
  local name=$1 from=$2/home/user/.cache/cloonix hists
  # the times of a bundle that counts (COUNT=1 ./doitall.sh) are no history
  [ ! -e ${HOME}/cloonix-count.tar.xz ] || return 0
  hists=$(ls ${from}/testbigflows_*.hist ${from}/steps_*.hist \
             ${from}/demos_*.hist ${from}/points_*.hist 2>/dev/null)
  [ -n "${hists}" ] || return 0
  mkdir -p ${HIST}/flows/${name} && cp -f ${hists} ${HIST}/flows/${name}/ || \
    echo "WARNING the histories of ${name} not kept in ${HIST}"
}

# history_keep <name> <parent> <dir> <verdict>: parent/dir, the results of a
# run, into HIST without its sources.tar.gz, its line, its summary verdict
# (perfect or not), its kinds not reviewed, failures, SLOWER steps and what
# points.py found grown in runs.txt; the sources tested kept.
history_keep()
{
  local name=$1 parent=$2 dir=$3 stamp=$(date +%Y%m%d_%H%M%S)
  mkdir -p ${HIST}/runs
  { echo "${stamp} ${name}: $4"
    find ${parent}/${dir} -name results_outputs.log -exec \
      grep -h -E "^SUMMARY |^  KERR kinds not reviewed:|${STEP_RE}|${FAIL_RE}|  SLOWER, |${GROWN_RE}" {} + 2>/dev/null | \
      sed "s/^ */    /"; } >> ${HIST}/runs.txt
  tar czf ${HIST}/runs/${name}_${stamp}.tar.gz --exclude=sources.tar.gz -C ${parent} ${dir}
  ls ${HIST}/runs/${name}_*.tar.gz | head -n -2 | xargs -r rm -f
  cp -f ${TMP}/sources.tar.gz ${HIST}/sources.tar.gz 2>/dev/null
}

# The verdict of a run collected in dest: its RESULTS COMPLETE line.
verdict_of() { grep -h "^RESULTS COMPLETE" $1/home/user/results_outputs.log 2>/dev/null | tail -1; }

# flows_turns: the floods of phase 7 one kvm at a time (flows_turn of
# debug/steps.sh): a kvm that asked is granted the turn when no kvm still
# pending holds it, granted and not over, the first of PENDING first; the
# endurances of the floods and the storms of phase 8 all together, once no
# kvm of PENDING that plays floods (floods_in <vm> of the caller) has its
# maxima still to measure.
floods_in() { return 1; }
flows_turns()
{
  local vm st holder="" asking="" left="" storms=""
  for vm in ${PENDING}; do
    st=$(ssh_vm ${vm} "ls /home/user/flows_turn 2>/dev/null; true" 2>/dev/null | tr '\n' ' ')
    case " ${st}" in
      *" flows_over "*) ;;
      *" flows_granted "*) holder=${vm} ;;
      *" flows_asked "*) left=1; [ -z "${asking}" ] && asking=${vm} ;;
      *) floods_in ${vm} && left=1 ;;
    esac
    case " ${st}" in
      *" storm_granted "*) ;;
      *" storm_asked "*) storms="${storms} ${vm}" ;;
    esac
  done
  if [ -z "${holder}" ] && [ -n "${asking}" ]; then
    ssh_vm ${asking} "touch /home/user/flows_turn/flows_granted" && \
      echo "[$(date '+%F %T')] the turn of the floods to ${asking}"
  fi
  if [ -z "${holder}${left}" ]; then
    for vm in ${storms}; do
      ssh_vm ${vm} "touch /home/user/flows_turn/storm_granted" && \
        echo "[$(date '+%F %T')] the storm of ${vm}"
    done
  fi
  return 0
}

# follow <hours>: each kvm of PENDING watched every minute until its
# RESULTS COMPLETE line, its runner gone, 10 minutes of silence or the hours
# passed; then ended <vm> <why>, of the caller, which collects it and calls
# pending_drop. Meanwhile the turn of the floods (flows_turns).
follow()
{
  local end=$(( $(date +%s) + $1 * 3600 )) vm st last
  for vm in ${PENDING}; do eval seen_${vm}=$(date +%s); done
  while [ -n "$(echo ${PENDING})" ]; do
    sleep 60
    for vm in ${PENDING}; do
      st=$(ssh_vm ${vm} "if grep -q '^RESULTS COMPLETE' /home/user/results_outputs.log 2>/dev/null; then echo done; \
                         elif pgrep -f '[/]home/user/autotest_run.sh' >/dev/null; then echo running; \
                         else echo gone; fi" 2>/dev/null | tail -1)
      case "${st}" in
        done) ended ${vm} "its run ended" ;;
        gone) ended ${vm} "its runner ended with no RESULTS COMPLETE line" ;;
        running) eval seen_${vm}=$(date +%s) ;;
        *) eval last=\${seen_${vm}}
           [ $(( $(date +%s) - last )) -ge 600 ] && \
             ended ${vm} "${vm} has not answered for 10 minutes" ;;
      esac
    done
    if [ $(date +%s) -ge ${end} ]; then
      for vm in ${PENDING}; do
        ended ${vm} "its run not over after $1 hour(s)"
      done
    fi
    [ -n "$(echo ${PENDING})" ] && flows_turns
  done
}

# pending_drop <vm>: deleted, out of PENDING.
pending_drop()
{
  cloonix cli ${NET} del $1 >/dev/null 2>&1
  PENDING=$(echo ${PENDING} | tr ' ' '\n' | grep -vx $1 | tr '\n' ' ')
}
