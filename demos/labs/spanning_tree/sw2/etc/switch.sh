# eth0 and eth1 the other switches, eth2 the machine; $1 the priority, the
# least is the root. The times are those of a lesson, in 1/100 s: a port that
# opens waits twice 2 s, not twice 15 s, a mac is forgotten after 3 s, not 300
ip link add br0 type bridge stp_state 1 priority $1 hello_time 100 \
   forward_delay 200 max_age 600 ageing_time 300
for eth in eth0 eth1 eth2; do ip link set $eth master br0; done
ip link set br0 up
