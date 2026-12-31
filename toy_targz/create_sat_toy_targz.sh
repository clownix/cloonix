#!/bin/bash
# cloonix-sat-toy.tar.xz: the toy without kvm, trixie, proxy_trixie and
# mqtt_trixie merged into its root, and the satellite demos of the bundle:
# the sat item modelled on OpenSAND, star and mesh, its rain fades and
# regions, an internet access and sensors behind a geostationary hop.
NAME="sat"
IMAGE="trixie proxy_trixie mqtt_trixie"
KEEP="cloonix/sat.py cloonix/a2b.py satellite/broadcast.py satellite/rain.py
      satellite/regions.py satellite/internet.py satellite/sensors.py"
. "$(dirname "$0")/lib/special_toy.sh"
