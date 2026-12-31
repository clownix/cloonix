#!/bin/bash
# cloonix-wifi-toy.tar.xz: the toy without kvm, trixie, v2x_trixie and
# drone_trixie merged into its root, and the wifi demos of the bundle played
# by containers: open, WPA2, WPA3, a bridge, roaming, a mesh, a station
# walking away on the map, cars in 802.11p and a drone of ArduPilot.
NAME="wifi"
IMAGE="trixie v2x_trixie drone_trixie"
KEEP="cloonix/cntwifi.py wifi/cnt_wpa2.py wifi/cnt_open.py wifi/cnt_walk.py
      wifi/cnt_wpa3.py wifi/cnt_bridge.py wifi/cnt_roaming.py wifi/cnt_mesh.py
      wifi/cnt_v2x.py wifi/cnt_denm.py wifi/cnt_drone.py"
. "$(dirname "$0")/lib/special_toy.sh"
