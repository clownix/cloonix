#!/bin/bash
HERE=`pwd`
set -e
CLOONIX_CFG="/usr/libexec/cloonix/cloonfs/etc/cloonix.cfg"
if [ ! -e ${CLOONIX_CFG} ]; then
  echo NOT FOUND:
  echo ${CLOONIX_CFG}
  exit 1
fi
BASE="/var/lib/cloonix/bulk/trixie_base_rootfs.tar.gz"
if [ ! -s ${BASE} ]; then
  echo "NOT FOUND: ${BASE}, the root of the toy:"
  echo "build_tools/vmbuild/rootfs_targz_store.sh makes it, or"
  echo "wget -P /var/lib/cloonix/bulk https://clownix.net/downloads/trixie_base_rootfs.tar.gz"
  exit 1
fi
NAME="cloonix-toy"
# TOY_TREE: the tree alone, there, for a specialised toy that goes on from it
EXTRACT="${TOY_TREE:-/tmp/${NAME}}"
BOX="/usr/libexec/cloonix/cloonfs/bin/cloonix-box"
PROXY="/usr/libexec/cloonix/cloonfs/bin/cloonix-proxymous"
LD="/usr/libexec/cloonix/cloonfs/lib64/ld-linux-x86-64.so.2"
INIT_STARTER="${HERE}/tools_box/cloonix-init-starter"
TEMPLATE="${HERE}/tools_box/box.cnf.template"
SETUP="${HERE}/tools_box/setup.sh"
CLOONIX="${EXTRACT}/rootfs/cloonix"
CONFIG="${EXTRACT}/config"
BIN="${EXTRACT}/bin"
ELFSET_C="${HERE}/../build_tools/toolbox/elfset.c"
ELFSET="${BIN}/cloonix-elfset"
for i in ${BOX} ${LD} ${PROXY} ${ELFSET_C} \
         ${TEMPLATE} ${INIT_STARTER} ${SETUP} ; do
  if [ ! -e ${i} ]; then 
    echo ${i} missing 
    exit 1
  fi
done
if ! command -v gcc >/dev/null 2>&1; then
  echo "gcc is missing (package build-essential), it makes ${ELFSET}"
  exit 1
fi
# Libraries of the two host-side binaries, by the cloonfs loader.
LISTSO=""
for b in ${BOX} ${PROXY}; do
  OUTSIDE=$(${LD} --list ${b} | awk '$2 == "=>" && $3 !~ /^\/usr\/libexec\/cloonix\/cloonfs\// {print $1, $3}')
  if [ -n "${OUTSIDE}" ]; then
    echo "${b} loads from the host: ${OUTSIDE}"
    exit 1
  fi
  LISTSO="${LISTSO} $(${LD} --list ${b} | awk '$2 == "=>" {print $3}')"
done
LISTSO=$(echo ${LISTSO} | tr ' ' '\n' | sort -u)
for i in ${LISTSO}; do
  if [ ! -e "${i}" ]; then 
    echo ${i} missing 
    exit 1
  fi
done
if [ -e ${EXTRACT} ]; then 
  echo ${EXTRACT} already exists, removing it 
  rm -rf ${EXTRACT}
fi
cd ${HERE}
# the imported root whole, then cloonix as the bundle has it; no -p for the
# first, nobody else has made it
mkdir ${EXTRACT}
mkdir -p ${CLOONIX}/cloonfs
tar -C ${CLOONIX}/cloonfs -xf ${BASE}
for i in "cloonfs" "insider_agents"; do
  unshare -rm cp -rf /usr/libexec/cloonix/${i} ${CLOONIX}
done
# those of the bundle have only what cloonix calls, iperf3 and hostapd call more
WHOLE="./lib/x86_64-linux-gnu/libssl.so.3 ./lib/x86_64-linux-gnu/libcrypto.so.3"
tar -C ${CLOONIX}/cloonfs -xf ${BASE} ${WHOLE} || \
  echo "WARNING: ${BASE} has not both, those of the bundle stay"
# with those of the bundle, the licences of the imported root
LICENCES=${CLOONIX}/cloonfs/share/cloonix/licences
${HERE}/../build_tools/toolbox/licences.py ${CLOONIX}/cloonfs
if ! ls ${LICENCES}/coreutils_* >/dev/null 2>&1; then
  echo "WARNING: no licence of coreutils and others in ${BASE}, an older one:"
  echo "build_tools/vmbuild/rootfs_targz_store.sh makes it again"
fi
# The shell tools of the init of the toy, run before cloonfs is its root:
# copies of those of cloonfs, pointed below at /cloonix/cloonfs.
mkdir -p ${CLOONIX}/startup_bin
for i in "bash" "sleep" "mkdir" "cat" "ln" "mount" "echo" "rm"; do
  cp -f ${CLOONIX}/cloonfs/bin/${i} ${CLOONIX}/startup_bin
done
mkdir -p ${CLOONIX}/cloonfs/share/cloonix/demos
mkdir -p ${CLOONIX}/cloonfs/share/cloonix/pcap
chmod 755  ${CLOONIX}/cloonfs/share/cloonix
chmod 1777 ${CLOONIX}/cloonfs/share/cloonix/demos \
           ${CLOONIX}/cloonfs/share/cloonix/pcap
for i in ${CLOONIX}/cloonfs/share/cloonix/demos/*; do
  [ -e "${i}" ] || continue
  if [ -d "${i}" ]; then
    chmod -R 755 "${i}"
  else
    chmod 644 "${i}"
  fi
done
# The demos of toy_drop are left out: their files, packages and voice lines,
# their clips; a package left without demo goes.
DROP=$(grep -v "^#" ${HERE}/toy_drop | awk '{print $1}' | tr '\n' ' ')
cd ${CLOONIX}/cloonfs/share/cloonix/demos
for f in ${DROP}; do
  rm -f "${f}" "${CLOONIX}/cloonfs/bin/jscloonix/audio/${f%.py}".ogg \
        "${CLOONIX}/cloonfs/bin/jscloonix/audio/${f%.py}".act*.ogg
done
awk -v drop="${DROP}" '
  BEGIN { n = split(drop, d, " "); for (i = 1; i <= n; i++) gone[d[i]] = 1 }
  /^#/ { print; next }
  /^$/ { next }
  /^[0-9]+[ \t]/ { pending = $0; next }
  ($1 in gone) { next }
  { if (pending != "") { print ""; print pending; pending = "" } print }' \
  packages > packages.tmp
mv -f packages.tmp packages
awk -v drop="${DROP}" '
  BEGIN { n = split(drop, d, " "); for (i = 1; i <= n; i++) gone[d[i]] = 1 }
  !($1 in gone)' voice > voice.tmp
mv -f voice.tmp voice
chmod 644 packages voice
cd ${HERE}
NB_DEMO=$(find ${CLOONIX}/cloonfs/share/cloonix/demos -maxdepth 3 -type f \
               -not -path "*/demos/lib/*" -name "*.py" | wc -l)
if [ "${NB_DEMO}" = "0" ]; then
  echo "WARNING: no demo was found in the toy"
else
  echo "  ${NB_DEMO} demos in share/cloonix/demos, seen as /usr/share/cloonix/demos"
fi
mkdir -p ${BIN}
cp -f ${CLOONIX}/cloonfs/bin/cloonix ${BIN}/cloonix
cp -f ${CLOONIX}/cloonfs/bin/cloonix_*.py ${BIN}
chmod 755 ${BIN}/cloonix ${BIN}/cloonix_*.py
# One configuration: the client's cloonix_config.py is the server's cloonix.cfg.
ln -sf ../rootfs/cloonix/cloonfs/etc/cloonix.cfg ${BIN}/cloonix_config.py
cp -f ${CLOONIX}/cloonfs/bin/make_cloonix_cert ${BIN}/make_cloonix_cert
chmod 755 ${BIN}/make_cloonix_cert
mkdir -p ${CONFIG}
cat > ${CLOONIX}/cloonfs/bin/cloonix << "EOF"
#!/bin/sh
# cloonix, container edition: ssh and start, without python.
CLOONFS="/cloonix/cloonfs"
CXP="${CLOONFS}/bin/cloonix-cxp-cli"
CFG="${CLOONFS}/etc/cloonix.cfg"
AWK="${CLOONFS}/bin/awk"

# PROXYSHARE_IN of glob_common.h. It is written out here because sh cannot
# read a C header; if it ever moves, it moves in both places.
PROXYSHARE="/dev/shm/cloonix"

# One field out of the block of one net in the config.
net_field()
{
  ${AWK} -v n="$1" -v k="$2" '
    $1=="CLOONIX_NET:" { inside = ($2==n) }
    inside && $1==k    { print $2; exit }' ${CFG}
}

verb=$1
[ $# -ge 1 ] && shift
case "${verb}" in
  ssh)
    if [ $# -lt 2 ]; then
      echo "usage: cloonix cli <net> ssh <vm> [command]" >&2
      exit 1
    fi
    net=$1; vm=$2; shift 2
    pass=$(net_field ${net} cloonix_passwd)
    if [ -z "${pass}" ]; then
      echo "no net called '${net}' in ${CFG}" >&2
      exit 1
    fi
    # The proxy socket when there is one, the tcp address otherwise. Same
    # test as web_pty.c: a net running in this container is reached through
    # its socket, another one only by its address.
    sock="${PROXYSHARE}_${net}/proxy_pmain.sock"
    if [ -S "${sock}" ]; then
      target=${sock}
    else
      target="$(net_field ${net} cloonix_ip):$(net_field ${net} cloonix_port)"
    fi
    if [ $# -eq 0 ]; then
      CLOONIX_PASSWD=${pass} exec ${CXP} ${target} - ${vm}
    else
      CLOONIX_PASSWD=${pass} exec ${CXP} ${target} - ${vm} "$*"
    fi
    ;;
  start)
    if [ $# -lt 1 ]; then
      echo start wants a net name:
      ${CLOONFS}/bin/grep CLOONIX_NET: ${CFG} | ${AWK} '{print $2}'
      exit 1
    fi
    exec ${CLOONFS}/bin/cloonix-main-server ${CFG} $1
    ;;
  list|stop|cli|add|del|plug|unplug|cnf|dump|sniff|save|rpc|demo|scp|files|trace)
    echo "cloonix ${verb} is not run from inside: the toy is driven from" >&2
    echo "its web gui, given by ./<net>cmd on the host." >&2
    exit 1
    ;;
  *)
    echo "usage: cloonix start <net> | cloonix cli <net> ..." >&2
    exit 1
    ;;
esac
EOF
chmod 755 ${CLOONIX}/cloonfs/bin/cloonix
rm -rf ${CLOONIX}/cloonfs/bin/cloonix_*.py ${CLOONIX}/cloonfs/bin/__pycache__
# the same files as in cloonfs, packed once, and what the whole ones load
cd ${CLOONIX}/cloonfs
for i in ${LISTSO}; do
  cp -f ${i#/usr/libexec/cloonix/cloonfs/} ${BIN}
done
for i in $(readelf -d ${WHOLE} | sed -n 's/.*(NEEDED).*\[\(.*\)\]$/\1/p' | sort -u); do
  cp -f lib/x86_64-linux-gnu/${i} ${BIN}
done
cd ${HERE}
for i in ${LD} ${BOX} ${PROXY} ; do
  cp -f ${i} ${BIN}
done
cp -f  ${SETUP}     ${EXTRACT}
cp -f  ${TEMPLATE}  ${CONFIG}
cp -f  ${INIT_STARTER} ${CONFIG}
# static: setup.sh runs it on the host of the toy
gcc -O2 -static -s -o ${ELFSET} ${ELFSET_C}
LDLINUX="/cloonix/cloonfs/lib64/ld-linux-x86-64.so.2"
RPATH_LIB="/cloonix/cloonfs/lib:/cloonix/cloonfs/lib/x86_64-linux-gnu"
${ELFSET} ${LDLINUX} ${RPATH_LIB} ${CLOONIX}/startup_bin
LDLINUX="/lib64/ld-linux-x86-64.so.2"
RPATH_LIB="/lib:/lib/x86_64-linux-gnu"
DIRS=""
for j in "bin" \
         "bin/jscloonix" \
         "sbin" \
         "lib" \
         "lib/systemd" \
         "lib/x86_64-linux-gnu" \
         "lib/x86_64-linux-gnu/rsyslog" \
         "lib/x86_64-linux-gnu/systemd" ; do
  if [ -e ${CLOONIX}/cloonfs/${j} ]; then
    DIRS="${DIRS} ${CLOONIX}/cloonfs/${j}"
  fi
done
${ELFSET} ${LDLINUX} ${RPATH_LIB} ${DIRS}
if [ -n "${TOY_TREE}" ]; then
  echo END SCRIPT ${TOY_TREE} DONE
  exit 0
fi
. ${HERE}/lib/pack_toy.sh
pack_toy /tmp ${NAME}
mv -f /tmp/${NAME}.tar.xz ${HOME}
rm -rf ${EXTRACT}
echo END SCRIPT ${HOME}/${NAME}.tar.xz DONE

