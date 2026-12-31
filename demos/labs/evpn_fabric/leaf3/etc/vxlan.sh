# the lan 100: a bridge, the port of the machine and the tunnel of this leaf
ip link add br100 type bridge
ip link add vxlan100 type vxlan id 100 dstport 4789 local $1 nolearning
ip link set vxlan100 master br100
ip link set eth2 master br100
ip link set vxlan100 up mtu 1450
ip link set br100 up
