#!/bin/bash
# cloonix-lte-toy.tar.xz: the toy without kvm, trixie, perf_trixie and
# drone_trixie merged into its root, and the cellular demos of the bundle:
# the lte item, its radio, the three sectors of a mast, the handover, the
# idle phones and their paging, a call on a bearer of QCI 1, the IPv6 of
# two phones, a phone walking out of its home wifi into the cell, a drone
# above the roofs.
NAME="lte"
IMAGE="trixie perf_trixie drone_trixie"
KEEP="cloonix/lte.py cellular/radio.py cellular/sectors.py
      cellular/handover.py cellular/idle.py cellular/bearer.py
      cellular/dualstack.py cellular/phone.py cellular/drone.py"
. "$(dirname "$0")/lib/special_toy.sh"
