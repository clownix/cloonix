sysctl -qw net.ipv4.ip_forward=1
for vid in 10 20; do
    ip link add link eth0 name eth0.$vid type vlan id $vid
    ip addr add 10.0.$vid.254/24 dev eth0.$vid
    ip link set eth0.$vid up
done
