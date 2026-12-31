#!/bin/bash
# io_check.c built with the sources of lib_io_clownix and run, by gcc alone:
# no make, nothing written in the tree. A second watch of one fd took the
# slot of the first and left the loop stuck: refused now. hmac_cipher.c, the
# one user of openssl, has a stub here: the test kvm has no openssl headers.
# pcap_fan_check.c: a capture and its receivers, as the snf, the airs and
# the skies have them.
# nonblock_check.c: the write queue of the agent, its gathered writes.
# agent_check.c: the agent of a kvm with radios, its kernel and its host
# played by two sockets.
# watchq_check.c: watch_tx_queued of lib_io_clownix, messages queued
# behind a full socket and sent on its EPOLLOUT, seqpacket and stream.
# nlbatch_check.c: the netlink batch of the radios, several messages in one
# datagram, each answered by the kernel, a refused one alone.
# hangup_check.c: the last bytes of a writer that closes on a paused reader.
# fair_check.c: a crowd that comes and goes, a quiet channel served beside.
# rest_check.c: the loop asleep until its next timer, nothing late or lost.
# airlink_check.c: the records of a turn on the air link in one message,
# whole and in order, the refusals and the bound of its queue.
# math_check.c: small_math.c of glob_include against the libm.
# delay_check.c: the turns of an a2b on a clock of its own, its settings
# changed at random: the order, the delay, the rate and the count of each frame.
# topo_check.c: the topology sent to the canvas, read back as it was written.
# links_check.c: a gateway told of its plug, in a crowd of links too.
# exec_check.c: a kvm that resets is never taken for dead by suid_power.c.
# clone_check.c: a child of the server that ends after its daemon().
set -e
HERE=$(cd $(dirname $0) && pwd)
CLOONSRC=$(cd ${HERE}/../cloonix/cloonsrc && pwd)
LIB=${CLOONSRC}/lib_io_clownix
if ! command -v gcc >/dev/null 2>&1; then
  echo "(no gcc: the io library is not checked)"
  exit 0
fi
# a callback of the loop that never says it read something is left aside 5 ms
# at each eleventh event (handle_io_on_fd of channel.c): so the udp of an air
# toward a kvm lost all over 200 Mbit/s
if command -v python3 >/dev/null 2>&1; then
  python3 - ${CLOONSRC} << "PY"
import glob, re, sys
src = {f: open(f, errors="replace").read() for f in
       glob.glob(sys.argv[1] + "/**/*.c", recursive=True) if "webshark" not in f}
nb = bad = 0
for f, s in src.items():
    for cb in set(re.findall(r"msg_watch_fd\([^,;]*,\s*(\w+)\s*,", s)):
        body = re.search(r"^static int %s\([^)]*\)\n\{.*?^\}" % cb, s, re.S | re.M)
        if body:
            nb += 1
            if set(re.findall(r"return ([^;]*);", body.group(0))) <= {"0", "-1"}:
                bad += 1
                print("%s: %s() answers 0 whatever it read" % (f, cb))
print("loop callbacks: %d say what they read, %d do not" % (nb - bad, bad))
sys.exit(1 if bad or nb < 15 else 0)
PY
fi
# errors of gcc 14, warnings of the ones before
STRICT="-Werror=implicit-function-declaration -Werror=int-conversion \
        -Werror=incompatible-pointer-types -Werror=implicit-int"
OUT=$(mktemp -d /tmp/cloonix_check_io_XXXX)
cat > ${OUT}/hmac_stub.c << "STUB"
#include <stdio.h>
#include <stdlib.h>
char *compute_msg_digest(int len, char *data)
{
  (void) len; (void) data;
  fprintf(stderr, "io_check: the hmac of the doors is not in this check\n");
  abort();
}
void cipher_change_key(char *key) { (void) key; }
void cipher_myinit(void) { }
STUB
# the SRC list of its Makefile, found in src/ or in glob_include/
SRC=$(sed -n '/^SRC *=/,/[^\\]$/p' ${LIB}/Makefile | sed 's/^SRC *=//; s/\\//g')
FILES="${OUT}/hmac_stub.c"
for f in ${SRC}; do
  if [ "${f}" = "hmac_cipher.c" ]; then
    continue
  elif [ -e ${LIB}/src/${f} ]; then
    FILES="${FILES} ${LIB}/src/${f}"
  else
    FILES="${FILES} ${CLOONSRC}/glob_include/${f}"
  fi
done
# build <check> <the files it is made with...>
build() {
  local name=$1
  shift
  if ! gcc ${STRICT} -O2 -fno-strict-aliasing -g -Wall ${INC} \
       ${HERE}/${name}.c "$@" -lrt -lm -o ${OUT}/${name} \
       >${OUT}/gcc.log 2>&1; then
    echo "check_io: ${name} does not build:"
    cat ${OUT}/gcc.log
    rm -rf ${OUT}
    exit 1
  fi
}
INC="-I${LIB}/src -I${LIB}/include -I${CLOONSRC}/glob_include"
for i in io_check pcap_fan_check hangup_check fair_check; do
  build ${i} ${FILES}
  timeout 60 ${OUT}/${i}
done
build rest_check ${FILES} -Wl,--wrap=epoll_ctl
# it judges delays: a second try on a loaded machine
timeout 60 ${OUT}/rest_check || timeout 60 ${OUT}/rest_check
build watchq_check ${FILES}
timeout 90 ${OUT}/watchq_check seqpacket
timeout 90 ${OUT}/watchq_check stream
build airlink_check ${FILES}
timeout 90 ${OUT}/airlink_check
build math_check
timeout 60 ${OUT}/math_check
build delay_check ${CLOONSRC}/glob_include/net_bytes.c -iquote \
      ${CLOONSRC}/a2b/src -ffunction-sections -Wl,--gc-sections
timeout 120 ${OUT}/delay_check
RPC=${CLOONSRC}/lib_rpc_clownix
mkdir -p ${OUT}/ssl/openssl
echo "int EVP_EncodeBlock(unsigned char *t, const unsigned char *f, int n);" > ${OUT}/ssl/openssl/evp.h
echo "int EVP_EncodeBlock(unsigned char *t, const unsigned char *f, int n) { return (t == f) + n; }" >> ${OUT}/hmac_stub.c
INC="-I${OUT}/ssl ${INC} -I${RPC}/src -I${RPC}/include"
build topo_check ${FILES} ${RPC}/src/json_interface.c
timeout 60 ${OUT}/topo_check
build links_check ${FILES}
if unshare -rn true 2>/dev/null; then
  timeout 60 unshare -rn ${OUT}/links_check
else
  echo "(no namespace for a user here: links_check is skipped)"
fi
build nlbatch_check ${CLOONSRC}/glob_include/radio_wifi.c
timeout 30 ${OUT}/nlbatch_check
sed -n '/^static int check_pid_is_clownix(/,/^}/p;/^static int is_in_exec(/,/^}/p
        /^static int read_umid_pid(/,/^}/p' \
    ${CLOONSRC}/suid_power/src/suid_power.c > ${OUT}/exec_check_look.h
INC="-I${OUT} ${INC}"
build exec_check ${FILES}
mkdir ${OUT}/exec
timeout 60 ${OUT}/exec_check ${OUT}/exec
SERVER=${CLOONSRC}/uml_cloonix_switch/src
INC="${INC} -I${SERVER}"
build clone_check ${FILES} ${SERVER}/pid_clone.c
timeout 30 ${OUT}/clone_check
AGENT=${CLOONSRC}/insider_agents/cloonix_agent/src
mkdir ${OUT}/stub
cat > ${OUT}/stub/glob_common.h << "STUB"
#include <stdio.h>
#include <stdlib.h>
#define KERR(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#define KOUT(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(1); } while (0)
STUB
INC="-I${OUT}/stub -I${AGENT}"
build nonblock_check ${AGENT}/nonblock.c
timeout 60 ${OUT}/nonblock_check
INC="-DGUEST_AGENT -I${AGENT} -I${CLOONSRC}/glob_include"
WRAP=$(echo genl_{sock,family,request} daemon mkdir unlink bind access \
            setsockopt wifi_beat | sed 's/[^ ]*/-Wl,--wrap=&/g')
build agent_check ${AGENT}/{cloonix_agent,action,wifi,bt,sock,nonblock}.c \
      ${CLOONSRC}/glob_include/{hwsim_nl,radio_wifi,sock_header,rx_pktbuf}.c \
      ${WRAP}
timeout 60 ${OUT}/agent_check
rm -rf ${OUT}
