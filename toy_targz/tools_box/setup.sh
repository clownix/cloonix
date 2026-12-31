#!/bin/sh
cd "$(dirname "$0")" || exit 1
EXTRACT=`pwd`
if [ "$(uname -s)$(uname -m)" != Linuxx86_64 ]; then
  printf "\n\tERROR: a toy wants a linux on x86-64, this machine is a %s\n\n" \
         "$(uname -s) on $(uname -m)"
  exit 1
fi
# these paths go in the files below as they are
case "${EXTRACT}${HOME}" in
  *[[:space:]%\&]*)
    printf "\n\tERROR: no space, no %% and no & in the path of a toy, nor in your"
    printf " home %s:\nmv \"%s\" ~/\n\n" "${HOME}" "${EXTRACT}"
    exit 1 ;;
esac
# sudo typed by habit: a toy is of the user behind it
if [ "$(id -u)" = 0 ] && [ "${SUDO_UID:-0}" != 0 ]; then
  echo "no sudo for a toy, done for ${SUDO_USER}"
  [ -e config/box.cnf ] || chown -R "${SUDO_UID}:${SUDO_GID}" "${EXTRACT}"
  # by root alone first: some sudoers do not name it, opensuse
  export HOME="$(getent passwd "${SUDO_USER}" | cut -d: -f6)"
  [ -n "${HOME}" ] && command -v runuser >/dev/null 2>&1 && \
    exec runuser -u "${SUDO_USER}" -- sh ./setup.sh "$@"
  exec sudo -H -u "${SUDO_USER}" sh ./setup.sh "$@"
fi
if [ ! -w "${EXTRACT}" ] || [ ! -w config ]; then
  printf "\n\tERROR: %s is not yours, was it extracted by a sudo tar ?\n" "${EXTRACT}"
  printf "sudo chown -R %s %s\n\n" "$(id -un):" "${EXTRACT}"
  exit 1
fi
# of the user who runs it, whatever su left in USER
USER=$(id -un)
# in the names of files: that of a windows domain is DOM\bob
NAME=$(printf %s "${USER}" | tr -c 'A-Za-z0-9._@-' _)
USER_UID=$(id -u)
USER_GID=$(id -g)
if [ $# -gt 1 ]; then
  printf "\n\tERROR: one net for a toy, nemo when none is given:\n./setup.sh %s\n\n" "$1"
  exit 1
fi
IDENT=${1:-nemo}
ROOTFS="${EXTRACT}/rootfs"
CLOONIX_CFG="${ROOTFS}/cloonix/cloonfs/etc/cloonix.cfg"
LIST=$(cat ${CLOONIX_CFG} |grep "CLOONIX_NET:" | awk '{print $2}')
FOUND="no"
for i in ${LIST} ; do
  if [ "${IDENT}" = "${i}" ]; then
    FOUND="yes"
    break
  fi
done
if [ "${FOUND}" = "no" ]; then
  printf "\n\tERROR: no net %s, those there are: %s\n\n" "${IDENT}" "$(echo ${LIST})"
  exit 1
fi
BIN="${EXTRACT}/bin"
CONFIG="${EXTRACT}/config"
# setup.sh moves and patches files: it runs once per extraction. A second
# run would break what the first one made, the binaries of a running toy
# included: say what was made and leave everything as it is.
if [ -e ${CONFIG}/box.cnf ]; then
  DONE=$(ls ${EXTRACT}/*cmd 2>/dev/null | head -1)
  # Moved or copied since: its paths are those of here.
  WAS=$(sed -n 's%^root \(.*\)/rootfs$%\1%p' ${CONFIG}/box.cnf)
  if [ -n "${DONE}" ] && [ ! "${WAS}" -ef "${EXTRACT}" ]; then
    if sed -i "s%${WAS}\([/\"]\)%${EXTRACT}\1%g" ${CONFIG}/box.cnf ${DONE} &&
       ${BIN}/cloonix-elfset ${BIN}/ld-linux-x86-64.so.2 ${BIN} ${BIN} >/dev/null
    then
      printf "\n\tThis toy was in %s, it is now set to %s\n" "${WAS}" "${EXTRACT}"
      exit 0
    fi
    printf "\n\tERROR: this toy was in %s and could not be set to %s\n" \
           "${WAS}" "${EXTRACT}"
    exit 1
  fi
  printf "\n\t./setup.sh was already run in this directory"
  if [ -n "${DONE}" ]; then
    printf ", for the net %s.\n" "$(basename ${DONE} cmd)"
    printf "\tFor another net, extract the tarball again in another directory.\n"
    sh ${DONE}
  fi
  printf "\n"
  exit 0
fi
CLOONFS="${ROOTFS}/cloonix/cloonfs"
# The images: those of this host, else a directory of this user for all his
# toys, made here.
HOST_BULK="/var/lib/cloonix/bulk"
if [ ! -r ${HOST_BULK} ]; then
  HOST_BULK="${HOME:-${EXTRACT}}/cloonix_bulk"
  mkdir -p ${HOST_BULK}
fi
# The sockets of the net, in memory: the same path on the host and in the
# toy, a link of its work dir leads to them from both.
PROXYSHARE_IN="/dev/shm/cloonix"
PROXYSHARE_OUT="${PROXYSHARE_IN}_${IDENT}"
# The KERR lines of the toys of this user, kept on the host after them.
KERR_DIR="${HOME:-${EXTRACT}}/cloonix_kerr"
mv ${CONFIG}/cloonix-init-starter   ${ROOTFS}/cloonix/cloonix-init-${NAME}-${IDENT}
mv ${CONFIG}/box.cnf.template            ${CONFIG}/box.cnf
mv ${BIN}/cloonix-box                    ${BIN}/cloonix-box-${IDENT}
mv ${BIN}/cloonix-proxymous        ${BIN}/cloonix-proxymous-${IDENT}
sed -i s"%__HOST_BULK__%${HOST_BULK}%g"             ${CONFIG}/box.cnf
sed -i s"%__IDENT__%${IDENT}%g"                     ${EXTRACT}/setup.sh
sed -i s"%__IDENT__%${IDENT}%g"                     ${ROOTFS}/cloonix/cloonix-init-${NAME}-${IDENT}
sed -i s"%__USER__%${NAME}%g"                       ${ROOTFS}/cloonix/cloonix-init-${NAME}-${IDENT}
sed -i s"%__PROXYSHARE_IN__%${PROXYSHARE_IN}%g"     ${ROOTFS}/cloonix/cloonix-init-${NAME}-${IDENT}
sed -i s"%__IDENT__%${IDENT}%g"                     ${CONFIG}/box.cnf
sed -i s"%__USER__%${NAME}%g"                       ${CONFIG}/box.cnf
sed -i s"%__PROXYSHARE_IN__%${PROXYSHARE_IN}%g"     ${CONFIG}/box.cnf
sed -i s"%__PROXYSHARE_OUT__%${PROXYSHARE_OUT}%g"   ${CONFIG}/box.cnf
sed -i s"%__KERR_DIR__%${KERR_DIR}%g"               ${CONFIG}/box.cnf
sed -i s"%__ROOTFS__%${ROOTFS}%g"                   ${CONFIG}/box.cnf
sed -i s"%__USER_UID__%${USER_UID}%g"               ${CONFIG}/box.cnf
sed -i s"%__USER_GID__%${USER_GID}%g"               ${CONFIG}/box.cnf
# a host that has no module to show: WSL, a container
[ -d /lib/modules ] || sed -i '\%^bind /lib/modules %d' ${CONFIG}/box.cnf
# Toy userns: a single mapping denies setgroups (privilege-dropping daemons
# die); a second one (subuid/subgid onto 1..) needs the host's
# newuidmap/newgidmap. config/idmap says which.
subid_range() {
  # first range of $1 in $2, by name then by numeric id: "start count"
  U="${USER}" awk -F: -v n="$1" '$1 == ENVIRON["U"] || $1 == n { print $2, $3; exit }' "$2" 2>/dev/null
}
IDMAP="single"
IDMAP_WHY=""
SUBUID=$(subid_range ${USER_UID} /etc/subuid)
SUBGID=$(subid_range ${USER_GID} /etc/subgid)
# as the printf below want it, to be pasted
USER=$(printf %s "${USER}" | sed 's/\\/\\\\\\\\/g')
if ! command -v newuidmap >/dev/null 2>&1 || ! command -v newgidmap >/dev/null 2>&1; then
  IDMAP_WHY="newuidmap and newgidmap are not on this host (package uidmap, or shadow-utils)"
elif [ -z "${SUBUID}" ]; then
  IDMAP_WHY="/etc/subuid has no line for ${USER} (uid ${USER_UID})"
elif [ -z "${SUBGID}" ]; then
  IDMAP_WHY="/etc/subgid has no line for ${USER} (gid ${USER_GID})"
else
  SUBUID_START=$(echo ${SUBUID} | awk '{print $1}')
  SUBUID_COUNT=$(echo ${SUBUID} | awk '{print $2}')
  SUBGID_START=$(echo ${SUBGID} | awk '{print $1}')
  SUBGID_COUNT=$(echo ${SUBGID} | awk '{print $2}')
  if [ "${SUBUID_COUNT}" -lt 65536 ] || [ "${SUBGID_COUNT}" -lt 65536 ]; then
    IDMAP_WHY="the subuid or subgid range of ${USER} is shorter than 65536 (${SUBUID}, ${SUBGID})"
  else
    IDMAP="subuid"
    # the second mapping, beside the one of the user
    echo "uid 1 ${SUBUID_START} ${SUBUID_COUNT}" >> ${CONFIG}/box.cnf
    echo "gid 1 ${SUBGID_START} ${SUBGID_COUNT}" >> ${CONFIG}/box.cnf
  fi
fi
if [ "${IDMAP}" = "subuid" ]; then
  echo "${IDMAP} ${SUBUID_START} ${SUBUID_COUNT} ${SUBGID_START} ${SUBGID_COUNT}" > ${CONFIG}/idmap
else
  echo "${IDMAP}" > ${CONFIG}/idmap
fi
# The two host-side binaries and every library of bin load from bin only,
# never from the host nor from a cloonix installed on it.
if ! ${BIN}/cloonix-elfset ${BIN}/ld-linux-x86-64.so.2 ${BIN} ${BIN} >/dev/null
then
  echo "ERROR: the binaries of ${BIN} could not be set to this directory"
  exit 1
fi
# Every library the two host-side binaries load is in bin: a missing one
# is a packing fault of the tarball, said here rather than at start.
for i in "cloonix-box-${IDENT}" \
         "cloonix-proxymous-${IDENT}" ; do
  missing=$(${BIN}/ld-linux-x86-64.so.2 --list ${BIN}/${i} | grep "not found")
  if [ -n "${missing}" ]; then
    echo "ERROR: ${BIN}/${i} cannot load, this tarball lacks:"
    echo "${missing}"
    exit 1
  fi
done
# One certificate for every cloonix of this machine, the browser accepts it
# once: that of the installed cloonix, else the one of the toys, made by the
# first of them.
CERT="/usr/share/cloonix/cert"
if [ ! -r ${CERT}/cloonix_cert.pem ] || [ ! -r ${CERT}/cloonix_key.pem ]; then
  CERT="${HOME:-${EXTRACT}}/.cloonix_cert"
  mkdir -p ${CERT} && chmod 700 ${CERT}
  sh ${BIN}/make_cloonix_cert ${CERT} cloonix-toy
fi
if cp -f ${CERT}/cloonix_cert.pem ${CERT}/cloonix_key.pem ${CONFIG}; then
  chmod 600 ${CONFIG}/cloonix_key.pem
else
  CERT="none, made at the first start"
fi
if [ -r /etc/resolv.conf ]; then
  cp -f /etc/resolv.conf ${CLOONFS}/etc
elif [ -e /etc/resolv.conf ]; then
  printf "\n\t/etc/resolv.conf cannot be read by ${USER}: the toy does not take the nameserver of this host"
fi
mkdir -p ${EXTRACT}/worktmp
cat > ${EXTRACT}/${IDENT}cmd << EOF
#!/bin/sh

# A host without C.UTF-8 (tumbleweed) makes bash warn here, for nothing.
export LC_ALL=C.UTF-8 2>/dev/null
IDENT="${IDENT}"
INIT="cloonix-init-${NAME}-${IDENT} "
PROXYSHARE_OUT="${PROXYSHARE_OUT}"
EXTRACT="${EXTRACT}"
KERR_DIR="${KERR_DIR}"
# As setup.sh does with a sudo.
if [ "\$(id -u)" = 0 ] && [ "\${SUDO_UID:-0}" != 0 ]; then
  echo "no sudo for a toy, done as \${SUDO_USER}"
  export HOME="\$(getent passwd "\${SUDO_USER}" | cut -d: -f6)"
  [ -n "\${HOME}" ] && command -v runuser >/dev/null 2>&1 && \\
    exec runuser -u "\${SUDO_USER}" -- sh "\$0" "\$@"
  exec sudo -H -u "\${SUDO_USER}" sh "\$0" "\$@"
fi
# The directory was moved: setup.sh writes the new one here.
HERE=\$(cd "\$(dirname "\$0")" && pwd)
if [ "\$1" != stop ] && [ ! "\${HERE}" -ef "\${EXTRACT}" ]; then
  (cd "\${HERE}" && sh ./setup.sh) || exit 1
  exec "\${HERE}/\${IDENT}cmd" "\$@"
fi
# proxymous runs on the host: its KERR lines go to the syslog of the toy once
# it listens on this socket, to the host's before.
export CLOONIX_LOG_SOCKET="\${PROXYSHARE_OUT}/syslog.sock"
export CLOONIX_NET="\${IDENT}"
# of the cfg as it is now
of_cfg() {
  awk -v net="\${IDENT}" -v key="\$1" '
    (\$1 == "CLOONIX_NET:") && (\$2 == net) { inblock = 1; next }
    inblock && (\$1 == "}") { exit }
    inblock && (\$1 == key) { print \$2; exit }
  ' "\${HERE}/rootfs/cloonix/cloonfs/etc/cloonix.cfg"
}
WEB_PORT=\$(of_cfg cloonix_web)
# port_taken <port>: a program of this host listens on it
port_taken() {
  cat /proc/net/tcp /proc/net/tcp6 2>/dev/null | \\
       grep -qE ":\$(printf %04X \$1) [0-9A-F]+:0000 0A "
}

PROXY="\${EXTRACT}/bin/cloonix-proxymous-\${IDENT}"
BOX="\${EXTRACT}/bin/cloonix-box-\${IDENT}"
BOX_PID="\${EXTRACT}/worktmp/box.pid"
# The demos played from the web gui run on the host, under the proxymous
# started here: they find demos/lib (demolib.py, frrlib.py) of this toy
# through this, not the /usr/share/cloonix/demos of a bundle on the host.
export CLOONIX_DEMO_DIR="\${EXTRACT}/rootfs/cloonix/cloonfs/share/cloonix/demos"
# No cgroup of its own: the toy stays in the cgroup it is started from, beside
# its proxymous, the same on every host. A kernel (RHEL 10, 6.12) starves for
# tens of seconds what runs outside a busy cgroup, proxymous first, and the
# net then destroys itself. The price: systemd as pid 1 of a container of the
# toy has no cgroup to write in, the starter says so and runs without it.
# One of the host's systemd, for them:
# systemd-run --user --scope -p Delegate=yes ./<net>cmd start

# "pid args" of every process, from /proc: a busybox ps (alpine) knows
# no -axo.
procs() {
  for p in /proc/[0-9]*; do
    a=\$( { tr '\\0' ' ' < \${p}/cmdline; } 2>/dev/null)
    [ -n "\${a}" ] && echo "\${p#/proc/} \${a}"
  done
}

# The demos and everything else are played from the web gui.
web_gui() {
  host_ip=\$(ip -4 route get 1.1.1.1 2>/dev/null | \\
            sed -n 's/.* src \\([0-9.]*\\).*/\\1/p')
  printf "\\n\\tTHE WEB GUI of \${IDENT}, the demos are in its Demo button:\\n"
  printf "https://127.0.0.1:\${WEB_PORT}  or  https://\${host_ip:-<address of this machine>}:\${WEB_PORT}"
  printf "   user: \${IDENT}   password: \$(of_cfg cloonix_passwd)\\n\\n"
}

# the container init, the pid 1 of the toy
init_pids() {
  procs | grep "\${INIT}" | \\
         grep -v grep | awk '{print \$1}'
}

init_gone() {
  for i in 1 2 3 4 5 6 7 8 9 10; do
    [ -z "\$(init_pids)" ] && return 0
    sleep 0.1
  done
}

# the same net of the installed cloonix or of another toy, its server
others() {
  procs | grep "cloonix-main-server" | grep " \${IDENT} " | grep -v grep
}

stop_toy() {
  # all of the toy ends with its pid 1, which drops any other signal
  kill -9 \$(init_pids) 2>/dev/null
  init_gone
  rm -f \${BOX_PID}
  if [ -n "\$(others)" ]; then
    echo "a net \${IDENT} runs that is not of this toy: left as it is"
    return
  fi
  rm -rf \${PROXYSHARE_OUT}
  # proxymous ends by itself once its net is gone
  for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    left=\$(procs | grep -E "\${INIT}|\${PROXY}" | \\
           grep -v grep)
    [ -z "\${left}" ] && break
    sleep 0.2
  done
  if [ -z "\${left}" ]; then
    echo "\${IDENT} stopped, nothing of it is left"
  else
    echo "WARNING these are still running:"
    echo "\${left}"
  fi
}

usage_cmd() {
  printf "\\n\\tCHOICE:\\n"
  printf "./${IDENT}cmd start\\n"
  printf "./${IDENT}cmd stop\\n"
  printf "./${IDENT}cmd shell\\n"
  web_gui
  exit 
}

if [ \${#} -ne 1 ]; then
  usage_cmd
fi
cmd=\$1

case \$cmd in

  start)
    exists=\$(procs | grep  \${PROXY} | grep -v grep)
    if [ -n "\$exists" ] && [ -n "\$(init_pids)" ]; then
      echo "\${IDENT} runs already"
      web_gui
      exit 0
    fi
    # one doors port and one \${PROXYSHARE_OUT} for the two, the second would
    # wait for ever
    other=\$(others)
    if [ -n "\${other}" ]; then
      echo
      echo "ERROR: a net \${IDENT} runs already on this machine, of the installed"
      echo "       cloonix or of another toy, its server:"
      echo "       \${other}"
      echo "       Stop it, or for both extract the toy again in another directory,"
      echo "       and there:"
      echo "./setup.sh <another name from cloonix.cfg>"
      echo
      exit 1
    fi
    if [ -e "\${PROXYSHARE_OUT}" ] && [ ! -O "\${PROXYSHARE_OUT}" ]; then
      echo
      echo "ERROR: \${PROXYSHARE_OUT} belongs to another user, a net \${IDENT}"
      echo "       of theirs or what it left. If nothing of theirs runs:"
      echo "sudo rm -rf \${PROXYSHARE_OUT}"
      echo "       or extract the toy again in another directory, and there:"
      echo "./setup.sh <another name from cloonix.cfg>"
      echo
      exit 1
    fi
    # What a cloonix stop leaves, or a crash: cleared, not refused.
    if [ -e \${BOX_PID} ] || [ -n "\$exists" ] || \\
       [ ! -z "\$(init_pids)" ]; then
      echo "leftovers of a previous run, clearing them"
      stop_toy
    fi
    PORT=\$(of_cfg cloonix_port)
    if port_taken \${PORT}; then
      echo "ERROR: another program has the port \${PORT} of \${IDENT}, which one:"
      echo "sudo ss -ltnp 'sport = :\${PORT}'"
      echo "       or extract the toy again in another directory, and there:"
      echo "./setup.sh <another name from cloonix.cfg>"
      exit 1
    fi
    WEB_TAKEN=""
    port_taken \${WEB_PORT} && WEB_TAKEN=yes
    # The certificate is config/, put there by setup.sh, yours to replace
    # (a new one per start broke the browser trust). A config/ without the
    # pair is filled by proxymous at its first start.
    mkdir -p \${KERR_DIR}
    \${PROXY} \${PROXYSHARE_OUT} \${IDENT}
    if ! \${BOX} create \${EXTRACT}/config/box.cnf \${BOX_PID} || \\
       ! kill -USR1 \$(cat \${BOX_PID}); then
      echo "Fail: the container of the toy was not made, why is said above"
      pkill -f "cloonix-proxymous-\${IDENT} "
      rm -rf \${PROXYSHARE_OUT}
      exit 1
    fi
    # looked at each 0.1 s: 3 s at most, then 30 s for the server
    count_loop=0
    while [ ! -e "\${PROXYSHARE_OUT}/proxymous_start_status" ]; do
      sleep 0.1
      count_loop=\$((count_loop+1))
      if [ \$count_loop -gt 30 ]; then
        echo Fail launching:
        echo \${PROXY} \${PROXYSHARE_OUT} \${IDENT}
        exit 1
      fi
    done
    echo \${PROXY} launched and OK
    count_loop=0
    while [ -z "\$(grep server_is_ready \${PROXYSHARE_OUT}/proxymous_start_status)" ]; do
      count_loop=\$((count_loop+1))
      if [ \$count_loop -gt 300 ]; then
        echo Fail waiting for server look at:
        echo \${EXTRACT}/rootfs/root/cloonix-init-starter.log
        echo \${EXTRACT}/rootfs/cloonix/cloonfs/var/log/syslog
        echo \${KERR_DIR}/\${IDENT}.log
        exit 1
      fi
      if [ \$((count_loop % 30)) = 0 ]; then
        cat \${PROXYSHARE_OUT}/proxymous_start_status
        echo " \$((count_loop / 10)) s"
      fi
      sleep 0.1
    done
    echo server started and ready
    printf "\\n\\tTHE WARNINGS of \${IDENT}, kept on this host after it stops:\\n"
    echo "\${KERR_DIR}/\${IDENT}.log"
    web_gui
    if [ -n "\${WEB_TAKEN}" ]; then
      echo "WARNING no web gui until the port \${WEB_PORT} is free, which program has it:"
      echo "sudo ss -ltnp 'sport = :\${WEB_PORT}'"
    fi
  ;;

  stop)
    # its server ends its machines and says its end in the syslog, then the rest
    [ -n "\${CLOONIX_TOY_STOP}" ] || [ -z "\$(init_pids)" ] || \\
      CLOONIX_TOY_STOP=1 timeout 20 "\${HERE}/bin/cloonix" stop \${IDENT} > /dev/null 2>&1
    stop_toy
  ;;

  shell)
    exec \${BOX} exec \$(init_pids | head -1) /bin/bash
  ;;

  *)
    usage_cmd
  ;;
esac
EOF
chown -R ${USER_UID}:${USER_GID} ${EXTRACT}
chmod -R ug-s ${EXTRACT}
chmod 1777 ${CLOONFS}/share/cloonix/demos ${CLOONFS}/share/cloonix/pcap
# A specialised toy has no kvm and says nothing about it.
if [ -e ${CLOONFS}/bin/cloonix-kvm ]; then
  if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then 
    printf "\n\t/dev/kvm usable as ${USER}"
    if [ -r /dev/vhost-net ] && [ -w /dev/vhost-net ]; then 
      printf "\n\t/dev/vhost-net usable as ${USER}"
      if [ -r /dev/net/tun ] && [ -w /dev/net/tun ]; then 
        printf "\n\t/dev/net/tun usable as ${USER}"
        printf "\n\t${USER} should be able to use kvm"
        if [ -r "${HOST_BULK}/trixie.qcow2" ]; then
          printf "\n\ttrixie.qcow2 exists in bulk, kvm demos should work"
        else
          printf "\n\ttrixie.qcow2 does not exist in bulk, kvm demos will not work"
        fi
      else
        printf "\n\t/dev/net/tun not usable, to use kvm try:"
        printf "\nsudo chmod 666 /dev/net/tun"
      fi
    else
      printf "\n\t/dev/vhost-net not usable, to use kvm try, then log in again:"
      printf "\nsudo usermod -a -G kvm ${USER}"
    fi
  else
    printf "\n\t/dev/kvm not usable, to use kvm try, then log in again:"
    printf "\nsudo usermod -a -G kvm ${USER}"
  fi
fi
if [ "${IDMAP}" = "subuid" ]; then
  printf "\n\tuser namespace: ${USER} onto 0 and subuid ${SUBUID_START}+${SUBUID_COUNT} onto 1..,"
  printf "\n\t                written by newuidmap/newgidmap of the host: every daemon runs"
  printf "\n\t                to erase this directory later:"
  printf "\nunshare --map-root-user --map-auto rm -rf ${EXTRACT}"
else
  printf "\n\tuser namespace: ${USER} onto 0 only, because ${IDMAP_WHY}"
  printf "\n\t                setgroups is denied inside: named, dnsmasq, postfix, mosquitto,"
  printf "\n\t                nginx, haproxy, asterisk cannot drop their privileges and die at start;"
  printf "\n\t                the demos address/dns, address/dhcp, services/* will not run here;"
  printf "\n\t                for them, then ./setup.sh ${IDENT} again in a fresh extraction:"
  printf "\nsudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 ${USER}"
fi
if [ -d /sys/module/mac80211_hwsim ]; then
  printf "\n\tmac80211_hwsim loaded wifi emulation should work"
else
  printf "\n\tmac80211_hwsim not loaded wifi emulation will not work"
fi
printf "\n\thttps certificate: ${CERT}"
printf "\n\timages: ${HOST_BULK}, ./bin/cloonix get puts them there"
printf "\n\n"
chmod +x ${EXTRACT}/${IDENT}cmd
sh ${EXTRACT}/${IDENT}cmd
