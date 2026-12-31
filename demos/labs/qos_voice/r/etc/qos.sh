sysctl -qw net.ipv4.ip_forward=1

# the line carries 2 Mbit/s: with 1800 kbit/s given, nothing waits in it
tc qdisc add dev eth1 root handle 1: htb default 20
tc class add dev eth1 parent 1: classid 1:1 htb rate 1800kbit

# the voice: served first, 600 kbit/s sure; the rest: 1200 sure, and all that
# the voice leaves
tc class add dev eth1 parent 1:1 classid 1:10 htb rate 600kbit ceil 1800kbit prio 0
tc class add dev eth1 parent 1:1 classid 1:20 htb rate 1200kbit ceil 1800kbit prio 1

# 40 packets wait at most in the second class, 200 ms
tc qdisc add dev eth1 parent 1:20 pfifo limit 40

# EF, 46, is 0xb8 in the byte tos of the header
tc filter add dev eth1 parent 1: protocol ip prio 1 u32 match ip tos 0xb8 0xfc flowid 1:10
