# eth0 the trunk, eth1 a port of vlan 10, eth2 one of vlan 20
ip link add br0 type bridge vlan_filtering 1 vlan_default_pvid 0
for eth in eth0 eth1 eth2; do ip link set $eth master br0; done
bridge vlan add vid 10 dev eth0
bridge vlan add vid 20 dev eth0
bridge vlan add vid 10 dev eth1 pvid untagged
bridge vlan add vid 20 dev eth2 pvid untagged
ip link set br0 up
