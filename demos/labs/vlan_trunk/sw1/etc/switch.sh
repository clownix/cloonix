# eth0 the trunk, eth1 the router, eth2 a port of vlan 10, eth3 one of vlan 20
ip link add br0 type bridge vlan_filtering 1 vlan_default_pvid 0
for eth in eth0 eth1 eth2 eth3; do ip link set $eth master br0; done
for eth in eth0 eth1; do
    bridge vlan add vid 10 dev $eth
    bridge vlan add vid 20 dev $eth
done
bridge vlan add vid 10 dev eth2 pvid untagged
bridge vlan add vid 20 dev eth3 pvid untagged
ip link set br0 up
