#!/bin/bash
# Sourced by create_<name>_toy_targz.sh (NAME, IMAGE, KEEP): the toy without
# kvm, its image merged into self_rootfs, KEEP demos and the demos of
# <name>_demo/, if it has any. IMAGE may name several: the first is read with
# <name>_demo/needs, each other one, an image of a KEEP demo, with
# <name>_demo/needs.<image>.
HERE=$(cd "$(dirname "$0")" && pwd)
set -eE
# the command that stops the making of the toy says itself, in the log of
# doitall.sh, a function's included; on stderr, not inside a $(...) whose
# failure the caller may take
trap 'ERR_RC=$?; [ ${BASH_SUBSHELL} -gt 0 ] || echo "${BASH_SOURCE[0]##*/} of ${NAME}: line ${LINENO} failed (exit ${ERR_RC}): ${BASH_COMMAND}" >&2' ERR
if [ -z "${NAME}" ] || [ -z "${IMAGE}" ] || [ ! -d ${HERE}/${NAME}_demo ]; then
  echo "lib/special_toy.sh is sourced by create_<name>_toy_targz.sh"
  exit 1
fi
# one line: the KEEP of a create_<name>_toy_targz.sh may span several
KEEP=$(echo ${KEEP})
AREA="${NAME}_demo"
SPEC_DEMO="${HERE}/${AREA}"
IMAGE_MAIN=${IMAGE%% *}
TOY_NAME="cloonix-${NAME}-toy"
WORK="/tmp/${TOY_NAME}_work_${USER}"
TOP="${WORK}/${TOY_NAME}"
CLOONFS="${TOP}/rootfs/cloonix/cloonfs"
DEMOS="${CLOONFS}/share/cloonix/demos"
AUDIO="${CLOONFS}/bin/jscloonix/audio"
# the demos of <name>_demo, none for a toy of demos of the bundle
OWN=$(cd ${SPEC_DEMO} && find . -maxdepth 1 -name "*.py" -printf "%f\n" | sort)
if [ -z "${OWN}${KEEP}" ]; then
  echo "no demo in ${SPEC_DEMO} and none kept"
  exit 1
fi
# every demo has its narration clip, every act line of voice its own:
# checked before the long part
CLIPS="$(for d in ${OWN}; do echo ${d%.py}.ogg; done)
$(awk '$2 == "act" { n = split($1, p, "/"); sub(/\.py$/, "", p[n])
                     print p[n] ".act" $3 ".ogg" }' ${SPEC_DEMO}/voice)"
for c in ${CLIPS}; do
  if [ ! -s ${SPEC_DEMO}/audio/${c} ]; then
    echo "${SPEC_DEMO}/audio/${c} missing: make it with"
    echo "cd ${HERE}/../debug"
    echo "./demo_voice.py ../toy_targz/${AREA}/voice ${c%%.*}.py"
    exit 1
  fi
done
for img in ${IMAGE}; do
  if [ ! -r /var/lib/cloonix/bulk/${img}.tar.gz ]; then
    echo "/var/lib/cloonix/bulk/${img}.tar.gz not found, fetch it:"
    echo "cloonix get ${img}"
    echo "or build it:"
    echo "cd vm_create/cnt_kvm_demo && ./cnt_${img}.sh"
    exit 1
  fi
  if [ ${img} != ${IMAGE_MAIN} ] && [ ! -r ${SPEC_DEMO}/needs.${img} ]; then
    echo "${SPEC_DEMO}/needs.${img} missing: what the toy takes from ${img}"
    exit 1
  fi
done
rm -rf ${WORK}
mkdir ${WORK}
cd ${HERE}
TOY_TREE=${TOP} ./create_toy_targz.sh > ${WORK}/create_toy_targz.log 2>&1 || {
  echo "create_toy_targz.sh failed, the end of ${WORK}/create_toy_targz.log:"
  tail -n 30 ${WORK}/create_toy_targz.log
  exit 1
}

cd ${DEMOS}
for f in ${KEEP}; do
  if [ ! -e "${f}" ]; then
    echo "${f} missing in ${DEMOS}"
    exit 1
  fi
done
# a special toy has one subject: no labs
rm -rf labs
# all.py plays the demos of the list: kept, with its packages line
for f in $(ls *.py */*.py | grep -v "^lib/"); do
  case " ${KEEP} all.py " in
    *" ${f} "*) ;;
    *) rm -f "${f}" ;;
  esac
done
find . -mindepth 1 -maxdepth 1 -type d ! -name lib -empty -delete
# packages and voice: kept demos only, a package without demo goes.
awk -v keep="${KEEP} all.py" '
  BEGIN { n = split(keep, k, " "); for (i = 1; i <= n; i++) kept[k[i]] = 1 }
  /^#/ { print; next }
  /^[0-9]+[ \t]/ { pending = $0; next }
  ($1 in kept) { if (pending != "") { print ""; print pending; pending = "" }
                 print }' packages > packages.tmp
mv -f packages.tmp packages
awk -v keep="${KEEP}" '
  BEGIN { n = split(keep, k, " "); for (i = 1; i <= n; i++) kept[k[i]] = 1 }
  /^#/ { print; next }
  ($1 in kept) { if (!sep) { print ""; sep = 1 } print }' voice > voice.tmp
mv -f voice.tmp voice
# The demos of <name>_demo: the examples of the documentation of the project.
if [ -n "${OWN}" ]; then
  mkdir -p ${AREA}
  cp -f ${SPEC_DEMO}/*.py ${AREA}
  cp -f ${HERE}/lib/toylib.py ${SPEC_DEMO}/lib/*.py lib
  # a directory of the demos besides lib and audio (ovs_demo/osken_book) is
  # data they copy into a guest: it goes along whole
  for d in ${SPEC_DEMO}/*/; do
    case $(basename ${d}) in
      lib|audio) ;;
      *) cp -r ${d%/} ${AREA}
         find ${AREA}/$(basename ${d}) -name __pycache__ -prune -exec rm -rf {} +
         find ${AREA}/$(basename ${d}) -type d -exec chmod 755 {} +
         find ${AREA}/$(basename ${d}) -type f -exec chmod 644 {} + ;;
    esac
  done
  chmod 755 ${AREA}
  chmod 644 ${AREA}/*.py
fi
awk '!/^#/' ${SPEC_DEMO}/packages >> packages
awk '!/^#/' ${SPEC_DEMO}/voice >> voice
chmod 644 lib/*.py packages voice
if [ -d ${AUDIO} ]; then
  cd ${AUDIO}
  # the clips of the kept demos, of all.py, and the one of a failure
  for f in $(find . -name "*.ogg" | sed 's%^\./%%'); do
    d=${f%.ogg}
    case " ${KEEP} all.py demo_failed.py " in
      *" ${d%.act[0-9]*}.py "*) ;;
      *) rm -f "${f}" ;;
    esac
  done
  find . -mindepth 1 -type d -empty -delete
fi
if [ -n "${OWN}" ]; then
  mkdir -p ${AUDIO}/${AREA}
  cp -f ${SPEC_DEMO}/audio/*.ogg ${AUDIO}/${AREA}
fi

# The demos run on self_rootfs, the root of the toy, which gets the images:
# a ROOTFS_CHOICES naming one of them, and each <X>_ROOTFS of them.
cd ${DEMOS}
for f in ${KEEP} $(for d in ${OWN}; do echo ${AREA}/${d}; done); do
  python3 - ${f} ${IMAGE} << "EOF"
import re, sys
path, imgs = sys.argv[1], sys.argv[2:]
s = open(path).read()
m = re.search(r"^ROOTFS_CHOICES = \(([^)]*)\)\n", s, re.M)
named = set(re.findall(r'"([^"]+)"', m.group(1))) if m else set()
named |= set(re.findall(r'\bneed_image\("([^"]+)"\)', s))
if not named & set(imgs):
    sys.exit("%s: no ROOTFS_CHOICES nor need_image() naming %s to turn into "
             "self_rootfs" % (path, " or ".join(imgs)))
if m:
    s = s[:m.start()] + 'ROOTFS_CHOICES = ("self_rootfs",)\n' + s[m.end():]
for img in imgs:
    s = s.replace('need_image("%s")' % img, 'need_image("self_rootfs")')
    s = re.sub(r'^([A-Z_]*_ROOTFS) = "%s"$' % re.escape(img),
               r'\1 = "self_rootfs"', s, flags=re.M)
    # and the image named in the add cnt lines written out whole
    s = re.sub(r'(\bcloonix\b[^\n]*\badd cnt\b[^\n]*?\s)%s(?=[\s"\']|$)'
               % re.escape(img), r'\1self_rootfs', s, flags=re.M)
left = re.findall(r'^[A-Z_]*_ROOTFS = "(?!self_rootfs")[^"]*"$', s, re.M)
left += re.findall(r'need_image\("(?!self_rootfs")[^"]*"\)', s)
if left:
    sys.exit("%s: %s, an image not merged into this toy" % (path, ", ".join(left)))
open(path, "w").write(s)
EOF
done

ROOTFS="${TOP}/rootfs"
in_root() { unshare -rm chroot ${CLOONFS} "$@"; }
SIZE0=$(du -sk ${ROOTFS} | cut -f1)

# No kvm: its program, the disc of its agent, the vnc console, and the
# libraries nothing else loads.
if [ ! -e ${CLOONFS}/bin/cloonix-kvm ]; then
  echo "${CLOONFS}/bin/cloonix-kvm missing"
  exit 1
fi
CAND=$(in_root /lib64/ld-linux-x86-64.so.2 --list /bin/cloonix-kvm | \
       awk '$2 == "=>" {print $3}')
rm -rf ${CLOONFS}/bin/cloonix-kvm ${CLOONFS}/bin/jscloonix/novnc \
       ${CLOONFS}/bin/jscloonix/cloonix-novnc.html \
       ${ROOTFS}/cloonix/insider_agents/*.iso
CAND=$(echo ${CAND} | tr ' ' '\n' | sort -u)
GONE=""
again=1
while [ ${again} = 1 ]; do
  again=0
  for l in ${CAND}; do
    if [ ! -e ${CLOONFS}${l} ]; then
      continue
    fi
    so=$(basename ${l})
    if ! grep -rqF --exclude=${so} "${so}" ${CLOONFS} ${ROOTFS}/cloonix/startup_bin; then
      rm -f ${CLOONFS}${l}
      GONE="${GONE} ${so}"
      again=1
    fi
  done
done
SIZE1=$(du -sk ${ROOTFS} | cut -f1)

# Of the image, only what the demos need (special_needs.py): the commands
# they run, the packages of ${AREA}/needs, the libraries of both; the toy
# root keeps its own files, the image accounts are added.
IMG="${WORK}/image"
NEEDS="${WORK}/needs"
PYMODS="${WORK}/pymods"
ADDED="${WORK}/added"
: > ${PYMODS}
: > ${ADDED}
for img in ${IMAGE}; do
  mkdir -p ${IMG}
  tar -C ${IMG} --no-same-owner --exclude=./dev \
      -xzf /var/lib/cloonix/bulk/${img}.tar.gz
  NEEDS_OF=${SPEC_DEMO}/needs
  # the KEEP demos and the libraries of demos/lib they import
  SRC="${KEEP} lib/demolib.py
       $(sed -n 's%^from \([a-z]*lib\) import.*%lib/\1.py%p' /dev/null ${KEEP})"
  if [ -n "${OWN}" ]; then
    SRC="${SRC} ${AREA}/*.py lib/toylib.py $(cd ${SPEC_DEMO} && ls lib/*.py)"
  fi
  SRC=$(echo ${SRC} | tr ' ' '\n' | sort -u)
  # another image serves only the KEEP demos, the rest comes from the first
  if [ ${img} != ${IMAGE_MAIN} ]; then
    NEEDS_OF=${SPEC_DEMO}/needs.${img}
    SRC="${KEEP}"
  fi
  echo "${img}: the commands taken, and for what:"
  SPECIAL_NEEDS_PYMODS=${PYMODS}.${img} \
  SPECIAL_NEEDS_OTHERS=$(echo ${IMAGE} | tr ' ' '\n' | grep -vx ${img} | tr '\n' ' ') \
  python3 ${HERE}/lib/special_needs.py ${IMG} ${NEEDS_OF} $(ls ${SRC}) \
    > ${NEEDS}
  if [ -s ${PYMODS}.${img} ]; then
    cat ${PYMODS}.${img} >> ${PYMODS}
  fi
  for f in passwd group shadow gshadow; do
    if [ -e ${IMG}/etc/${f} ] && [ -e ${CLOONFS}/etc/${f} ]; then
      awk -F: 'NR == FNR { have[$1] = 1; next } !($1 in have)' \
          ${CLOONFS}/etc/${f} ${IMG}/etc/${f} >> ${CLOONFS}/etc/${f}
    fi
  done
  while read -r p; do
    [ -e "${CLOONFS}/${p}" ] || [ -L "${CLOONFS}/${p}" ] || echo "${p}"
  done < ${NEEDS} >> ${ADDED}
  # usr/bin, usr/lib... are links of the root of the toy, which a tar of 2026
  # no longer goes through: the names without usr/, not where links point
  tar -C ${IMG} --no-recursion -cf - -T ${NEEDS} \
      --transform 's%^usr/\(bin\|sbin\|lib\|lib64\|share\)\(/\|$\)%\1\2%S' | \
    tar -C ${CLOONFS} --keep-directory-symlink --skip-old-files \
        --no-same-owner -xf -
  ${HERE}/../build_tools/toolbox/licences.py ${CLOONFS} ${IMG}
  rm -rf ${IMG}
done
sort -u -o ${PYMODS} ${PYMODS}
NB_ADDED=$(wc -l < ${ADDED})
# Every added executable or shared object must load in the toy root (an
# older kept library shows here); the elf's own directory is searched, as
# ld.so --list ignores a library's RUNPATH.
printf '\177ELF' > ${WORK}/elf_magic
BAD=$(cd ${CLOONFS} && while read -r p; do
        if [ -f "${p}" ] && [ ! -L "${p}" ] && \
           head -c 4 "${p}" | cmp -s - ${WORK}/elf_magic; then
          case "$(od -An -tu2 -j16 -N2 "${p}" | tr -d ' ')" in
            2|3) echo "/${p}" ;;
          esac
        fi
      done < ${ADDED} | in_root /bin/bash -c 'while read -r e; do
        /lib64/ld-linux-x86-64.so.2 --library-path "${e%/*}" --list "$e" \
          2>&1 | grep -E "not found|error while loading"; done; true')
if [ -n "${BAD}" ]; then
  echo "${IMAGE} does not load in the root of the toy:"
  echo "${BAD}"
  echo "build ${IMAGE} and trixie_base_rootfs.tar.gz from the same mirror"
  exit 1
fi
# @python: the standard library is cut to what the demo scripts import. Its
# sitecustomize tells a module cut by mistake (stderr and /dev/log of the
# container); the imports of the scripts are tried in the root of the toy.
if [ -s ${PYMODS} ]; then
  PYLIB=$(ls -d ${CLOONFS}/usr/lib/python3.[0-9]* 2>/dev/null)
  if [ $(echo ${PYLIB} | wc -w) != 1 ]; then
    echo "  TOY-PY KERR not one python in ${CLOONFS}/usr/lib: ${PYLIB}"
    exit 1
  fi
  rm -f ${PYLIB}/sitecustomize.py
  cat > ${PYLIB}/sitecustomize.py << "EOF"
# cloonix toy: this standard library is cut to what the demo scripts import
# (toy_targz/lib/special_needs.py, @python). A module cut by mistake is told
# on stderr and to /dev/log; "@python:<module>" in the needs of the toy adds it.
import sys

CLOONIX_TOY_HOOK = 1


def _cloonix_toy_hook(t, v, tb, _prev=sys.excepthook):
    if issubclass(t, ImportError):
        line = ("KERR: toy python %s: %s: %s, not in this toy, add "
                "@python:%s to the needs of the toy"
                % (sys.argv[0], t.__name__, v, getattr(v, "name", None) or "?"))
        sys.stderr.write(line + "\n")
        try:
            import socket
            s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            s.connect("/dev/log")
            s.send(("<11>cloonix-toy-python: " + line).encode())
            s.close()
        except Exception:
            pass
    _prev(t, v, tb)


sys.excepthook = _cloonix_toy_hook
EOF
  chmod 644 ${PYLIB}/sitecustomize.py
  PYSTART=$(in_root /usr/bin/python3 -c "pass" 2>&1) || \
    PYSTART="${PYSTART:-exit $?, nothing said}"
  if [ -n "${PYSTART}" ]; then
    echo "  TOY-PY KERR the python of the toy says at its start: ${PYSTART}"
    exit 1
  fi
  PYCHECK='import importlib, sys
import sitecustomize
bad = 0 if getattr(sitecustomize, "CLOONIX_TOY_HOOK", 0) else 1
if bad:
    print("  TOY-PY KERR the sitecustomize of the toy is not the one loaded")
for m in sys.argv[1:]:
    try:
        importlib.import_module(m)
    except Exception as e:
        print("  TOY-PY KERR %s: %s: %s" % (m, type(e).__name__, e))
        bad = 1
sys.exit(bad)'
  if ! in_root /usr/bin/python3 -c "${PYCHECK}" $(cat ${PYMODS}); then
    echo "  TOY-PY KERR the demo scripts or the python programs taken do not import"
    echo "  in the root of the toy: what each one above lacks goes in ${SPEC_DEMO}/needs,"
    echo "  @python:<module> or the package holding it"
    exit 1
  fi
  echo "  TOY-PY ok: $(wc -l < ${PYMODS}) modules import in the root of the toy:" \
       $(cat ${PYMODS})
fi
SIZE2=$(du -sk ${ROOTFS} | cut -f1)

. ${HERE}/lib/pack_toy.sh
pack_toy ${WORK} ${TOY_NAME}
mv -f ${WORK}/${TOY_NAME}.tar.xz ${HOME}
rm -rf ${WORK}
echo "demos: ${KEEP}${OWN:+ and ${AREA}/:} ${OWN}, on self_rootfs"
echo "kvm: $((SIZE0 - SIZE1)) kB removed, libraries:${GONE}"
echo "${IMAGE}: ${NB_ADDED} files and directories, $((SIZE2 - SIZE1)) kB merged into rootfs/cloonix/cloonfs"
echo END SCRIPT ${HOME}/${TOY_NAME}.tar.xz DONE
