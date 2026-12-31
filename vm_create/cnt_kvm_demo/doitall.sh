#!/bin/bash
# Build the images the demos of demos/ ask for, container and kvm, WITHOUT
# sudo, in a detached run that tries every build: ../doitall_common.sh.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KVMDIR="${HERE}/../cnt_kvm"
# shellcheck source-path=SCRIPTDIR source=../doitall_common.sh
. "${HERE}/../doitall_common.sh"
[ -n "${DOITALL_DAEMON:-}" ] && dc_daemon
IMAGES="frr_trixie bird_trixie babel_trixie batman_trixie ovn_trixie"
IMAGES="${IMAGES} dns_trixie unbound_trixie knot_trixie dhcp_trixie"
IMAGES="${IMAGES} ntp_trixie wg_trixie strongswan_trixie libreswan_trixie"
IMAGES="${IMAGES} openvpn_trixie tinc_trixie proxy_trixie squid_trixie"
IMAGES="${IMAGES} smtp_trixie mqtt_trixie asterisk_trixie nft_trixie"
IMAGES="${IMAGES} suricata_trixie ebpf_trixie radius_trixie vrrp_trixie"
IMAGES="${IMAGES} cluster_trixie perf_trixie flow_trixie arp_trixie"
IMAGES="${IMAGES} ovs_trixie transport_trixie housekeeping_trixie v2x_trixie"
IMAGES="${IMAGES} drone_trixie tracking_trixie media_trixie"
# The kvm images a demo needs beyond the plain distributions, and the base
# each starts from (built first by ../cnt_kvm/kvm_<base>.sh when not in bulk).
# A name of both lists has a container and a qcow2 (def_<name>.sh).
KVM_IMAGES="python_trixie v2x_trixie drone_trixie bt_trixie"
KVM_BASES="python_trixie=trixie v2x_trixie=trixie drone_trixie=trixie"
KVM_BASES="${KVM_BASES} bt_trixie=trixie"
ALL_IMAGES="${IMAGES}"
for k in ${KVM_IMAGES}; do
  case " ${IMAGES} " in *" ${k} "*) : ;; *) ALL_IMAGES="${ALL_IMAGES} ${k}" ;; esac
done
# A demo name from demos/ may be given instead of an image name.
DEMOMAP="frr=frr_trixie bird=bird_trixie babel=babel_trixie"
DEMOMAP="${DEMOMAP} batman=batman_trixie ovn=ovn_trixie dns=dns_trixie"
DEMOMAP="${DEMOMAP} unbound=unbound_trixie knot=knot_trixie dhcp=dhcp_trixie"
DEMOMAP="${DEMOMAP} ntp=ntp_trixie wg=wg_trixie"
DEMOMAP="${DEMOMAP} ipsec=strongswan_trixie,libreswan_trixie"
DEMOMAP="${DEMOMAP} openvpn=openvpn_trixie tinc=tinc_trixie"
DEMOMAP="${DEMOMAP} proxy=proxy_trixie squid=squid_trixie smtp=smtp_trixie"
DEMOMAP="${DEMOMAP} mqtt=mqtt_trixie asterisk=asterisk_trixie"
DEMOMAP="${DEMOMAP} nftables=nft_trixie suricata=suricata_trixie"
DEMOMAP="${DEMOMAP} ipv6=frr_trixie isis=frr_trixie tls=openvpn_trixie"
DEMOMAP="${DEMOMAP} vxlan=frr_trixie arp=arp_trixie"
DEMOMAP="${DEMOMAP} ebpf=ebpf_trixie radius=radius_trixie"
DEMOMAP="${DEMOMAP} vrrp=vrrp_trixie cluster=cluster_trixie perf=perf_trixie bigflows=flow_trixie"
DEMOMAP="${DEMOMAP} realnet=python_trixie.qcow2 phy=python_trixie.qcow2"
DEMOMAP="${DEMOMAP} phone=perf_trixie v2x=v2x_trixie.tar.gz"
DEMOMAP="${DEMOMAP} denm=v2x_trixie.tar.gz drone=drone_trixie.tar.gz"
DEMOMAP="${DEMOMAP} frrspider=frr_trixie frrspider_bgp=frr_trixie"
DEMOMAP="${DEMOMAP} frrmix=frr_trixie a2b=proxy_trixie snf=wg_trixie"
DEMOMAP="${DEMOMAP} nat=nft_trixie nginx=proxy_trixie internet=proxy_trixie"
DEMOMAP="${DEMOMAP} leo=proxy_trixie priorities=proxy_trixie"
DEMOMAP="${DEMOMAP} sensors=mqtt_trixie radio=perf_trixie sectors=perf_trixie"
DEMOMAP="${DEMOMAP} bearer=perf_trixie tdd=perf_trixie beams=perf_trixie"
DEMOMAP="${DEMOMAP} mmwave=perf_trixie nsa=perf_trixie"
DEMOMAP="${DEMOMAP} cnt_v2x=v2x_trixie.tar.gz"
DEMOMAP="${DEMOMAP} cnt_denm=v2x_trixie.tar.gz cnt_drone=drone_trixie.tar.gz"
DEMOMAP="${DEMOMAP} kvm_v2x=v2x_trixie.qcow2 kvm_denm=v2x_trixie.qcow2"
DEMOMAP="${DEMOMAP} kvm_drone=drone_trixie.qcow2 cntkvm_home=dhcp_trixie"
DEMOMAP="${DEMOMAP} cntkvm_enterprise=radius_trixie"
DEMOMAP="${DEMOMAP} adsb=tracking_trixie ais=tracking_trixie"
DEMOMAP="${DEMOMAP} hls=media_trixie dash=media_trixie webrtc=media_trixie"
DEMOMAP="${DEMOMAP} live=media_trixie bt=bt_trixie.qcow2 bt_gatt=bt_trixie.qcow2"
usage() {
  cat <<EOF
doitall.sh -- build the demo container images, without sudo.

Usage: ./doitall.sh --all
       ./doitall.sh --allcnt
       ./doitall.sh --allkvm
       ./doitall.sh <name> [name ...]
       ./doitall.sh --list
       ./doitall.sh --all --wait

  --all              every image below. This is the whole set the demos
                     of demos/ need, and takes a while
  --allcnt           every container image below, and no qcow2: the
                     kvm images (${KVM_IMAGES}) are left untouched
  --allkvm           the kvm images only (${KVM_IMAGES}), rebuilt, no
                     container touched
  --list             print what would be built, build nothing
  --wait             follow the run here, return its status
  -h, --help         this text

A <name> is either an image name or a demo name from demos/. The demo name
is usually the one you want, and asks for every image that demo needs:

  ./doitall.sh ipsec           strongswan_trixie and libreswan_trixie
  ./doitall.sh frr             frr_trixie
  ./doitall.sh dns dhcp        those two images
  ./doitall.sh frr_trixie      the image, named directly
  ./doitall.sh kvm_v2x         v2x_trixie.qcow2, the qcow2 alone

An image of both lists below has a container and a qcow2 made from one
definition, def_<name>.sh: its name builds both, <name>.tar.gz the
container alone, <name>.qcow2 the qcow2 alone:

  ./doitall.sh v2x_trixie      v2x_trixie.tar.gz and v2x_trixie.qcow2
  ./doitall.sh drone_trixie.qcow2

With no argument at all this help is printed and nothing is built.

The distributions -- plain trixie, alpine, rocky and the rest, container
and VM -- are not here. They are in ../cnt_kvm/doitall.sh. The one a kvm
image here starts from, trixie.qcow2 for each of ${KVM_IMAGES},
is built first by ../cnt_kvm/kvm_trixie.sh when it is not in bulk.

Images : ${ALL_IMAGES}

The run is detached: it goes on without the terminal, from a copy of
vm_create made at launch, and tries every build even after a failure. Its
whole output, then a report of the failures, of the warnings the ok builds
went on with and of the images, go to ${LOG}:

  tail -f ${LOG}

With --wait it is followed here and its status returned, as allbulk.sh
uses it. A doitall of the other directory waits for this one to end.

Each image is built where the server does not take it and put in place of
the old one in one rename at its end: a net, top_testitall.sh's included,
goes on with the old image until then, and a failed build leaves it.
EOF
}
if [ "$#" = "0" ]; then
  usage
  exit 0
fi
DO_ALL=0
SELECTED=""
for arg in "$@"; do
  case "${arg}" in
    --all|-all|all)   DO_ALL=1 ;;
    --allcnt|-allcnt|allcnt)
                      DO_ALL=2 ;;
    --allkvm|-allkvm|allkvm)
                      DO_ALL=3 ;;
    --list|-list|list)
      echo "images : ${ALL_IMAGES}"
      echo "kvm images : ${KVM_IMAGES}"
      echo "demos  : $(for e in ${DEMOMAP}; do printf "%s " "${e%%=*}"; done)"
      exit 0 ;;
    --wait|-wait|wait) DOITALL_WAIT=1 ;;
    -h|--help|-help|help)
      usage
      exit 0 ;;
    -*) echo "unknown option: ${arg}"; echo "try: $0 --help"; exit 1 ;;
    *)  SELECTED="${SELECTED} ${arg}" ;;
  esac
done
if [ "${DO_ALL}" = "0" ]; then
  if [ -z "${SELECTED}" ]; then
    echo "nothing named, and no --all. Nothing to build."
    echo "try: $0 --help"
    exit 1
  fi
  resolved=""
  for s in ${SELECTED}; do
    hit=""
    for e in ${DEMOMAP}; do
      if [ "${e%%=*}" = "${s}" ]; then
        hit=$(echo "${e#*=}" | tr ',' ' ')
        break
      fi
    done
    if [ -z "${hit}" ]; then
      n=${s%.qcow2}
      case " ${ALL_IMAGES} " in
        *" ${n%.tar.gz} "*) hit="${s}" ;;
        *) echo "FATAL: '${s}' is neither an image nor a demo here."
           echo "try: $0 --list"
           exit 1 ;;
      esac
    fi
    for h in ${hit}; do
      case " ${resolved} " in
        *" ${h} "*) : ;;
        *) resolved="${resolved} ${h}" ;;
      esac
    done
  done
  IMAGES="${resolved}"
elif [ "${DO_ALL}" = "1" ]; then
  IMAGES="${ALL_IMAGES}"
elif [ "${DO_ALL}" = "2" ]; then
  IMAGES=$(for d in ${IMAGES}; do printf '%s.tar.gz ' "${d}"; done)
else
  IMAGES=$(for d in ${KVM_IMAGES}; do printf '%s.qcow2 ' "${d}"; done)
fi
if [ ! -f "${KVMDIR}/cnt_common.sh" ]; then
  echo "MISSING: ${KVMDIR}/cnt_common.sh"
  echo "         Every builder here sources it. It lives in cnt_kvm and is"
  echo "         shared, not copied."
  exit 1
fi
# <name>: its container and its qcow2, those it has a builder of;
# <name>.tar.gz the container, <name>.qcow2 the qcow2.
BUILDS=""
for d in ${IMAGES}; do
  n=${d%.qcow2}
  n=${n%.tar.gz}
  if [ "${d}" != "${n}.qcow2" ] && [ -e "${HERE}/cnt_${n}.sh" ]; then
    b="cnt:${n}"
    case " ${BUILDS} " in *" ${b} "*) : ;; *) BUILDS="${BUILDS} ${b}" ;; esac
  fi
  if [ "${d}" != "${n}.tar.gz" ] && [ -e "${HERE}/kvm_${n}.sh" ]; then
    base=""
    for e in ${KVM_BASES}; do [ "${e%%=*}" = "${n}" ] && base=":${e#*=}"; done
    b="kvm:${n}${base}"
    case " ${BUILDS} " in *" ${b} "*) : ;; *) BUILDS="${BUILDS} ${b}" ;; esac
  fi
  if [ ! -e "${HERE}/cnt_${n}.sh" ] && [ ! -e "${HERE}/kvm_${n}.sh" ]; then
    echo "FATAL: no builder of ${d} here, neither cnt_${n}.sh nor kvm_${n}.sh"
    exit 1
  fi
done
DOITALL_BUILDS="${BUILDS# }"
dc_launch
