#!/bin/bash
# ardupilot_build.sh <ardupilot.tar.gz> <out.deb>, as root in a trixie holding
# the packages "ardupilot_build.sh deps" prints: arducopter, the copter of
# ArduPilot in sitl, software in the loop, its flight code the one of a real
# copter, its sensors and its motors simulated; its defaults copter.parm in
# /usr/share/ardupilot; pymavlink, the MAVLink of python, for a ground
# station. One .deb by deb_build.sh, beside it. Run by cnt_drone_trixie.sh
# in a build root; the tarball comes from get_distro/get_sources.sh.
DEPS="build-essential,binutils,python3,python3-empy,python3-pexpect"
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
if [ "$1" = "deps" ]; then
  echo "${DEPS}"
  exit 0
fi
if [ $# -ne 2 ] || [ ! -r "$1" ]; then
  echo "ERROR: ardupilot_build.sh <ardupilot.tar.gz> <out.deb>"
  exit 1
fi
W=$(mktemp -d)
DEB_NAME=ardupilot
DEB_DEPENDS=python3
. "$(dirname "$0")/deb_build.sh"
tar -C ${W} -xzf "$1" || { echo "ERROR: $1 does not unpack"; exit 1; }
SRC=${W}/ardupilot
[ -s ${SRC}/.commit ] || { echo "ERROR: no ardupilot/.commit in $1"; exit 1; }
# the build asks git rev-parse for the commit of a tree without .git
mkdir -p ${W}/bin
cat > ${W}/bin/git << EOF
#!/bin/sh
case "\$*" in
  "rev-parse HEAD") cat ${SRC}/.commit ;;
  "rev-parse --short="*" HEAD") n=\${2#--short=}; cut -c1-\${n} ${SRC}/.commit ;;
  *) echo "git \$*: not in this tree" >&2; exit 1 ;;
esac
EOF
chmod +x ${W}/bin/git
export PATH=${W}/bin:${PATH}
step "waf configure" "cd ${SRC} && python3 modules/waf/waf-light configure --board sitl --no-submodule-update --disable-networking --disable-scripting"
step "waf copter" "cd ${SRC} && python3 modules/waf/waf-light copter -j$(nproc)"
P=${W}/pkg
PY=${P}/usr/lib/python3/dist-packages/pymavlink
mkdir -p ${P}/usr/bin ${P}/usr/share/ardupilot ${PY}/generator ${PY}/dialects/v20
cp ${SRC}/build/sitl/bin/arducopter ${P}/usr/bin/ || { echo "ERROR: no arducopter built"; exit 1; }
cp ${SRC}/Tools/autotest/default_params/copter.parm ${P}/usr/share/ardupilot/
# pymavlink: mavutil and what it loads, the ardupilotmega dialect of MAVLink 2
M=${SRC}/modules/mavlink
for f in __init__.py mavutil.py mavexpression.py mavextra.py rotmat.py \
         generator/__init__.py \
         generator/mavcrc.py generator/mavparse.py; do
  cp ${M}/pymavlink/${f} ${PY}/${f} || { echo "ERROR: no pymavlink/${f}"; exit 1; }
done
touch ${PY}/dialects/__init__.py ${PY}/dialects/v20/__init__.py
step "mavgen" "cd ${M} && python3 -m pymavlink.tools.mavgen --lang=Python3 --wire-protocol=2.0 --no-validate --output=${PY}/dialects/v20/ardupilotmega.py message_definitions/v1.0/ardupilotmega.xml"
V=$(sed -n 's/^#define THISFIRMWARE "ArduCopter V\([0-9.]*\)".*/\1/p' ${SRC}/ArduCopter/version.h)
deb_pack ${P} ${V:-0} misc "$2" \
  "arducopter of ArduPilot in sitl, and pymavlink" \
  "Compiled by vm_create/cnt_kvm_demo/ardupilot_build.sh from the ardupilot tree of the local mirror, Debian trixie carrying no ArduPilot: the copter of ArduPilot with its sensors and its motors simulated, its defaults in /usr/share/ardupilot, and pymavlink with the ardupilotmega dialect of MAVLink 2, for a ground station."
rm -rf ${W}
