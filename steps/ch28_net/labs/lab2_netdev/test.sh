# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
T=/sys/kernel/tracing
tool=./user/nettool
delay=/sys/module/lkdnet/parameters/irq_delay_us

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

ns() { ip netns exec ns1 "$@"; }
pingpeer() { timeout 20 busybox ping -c ${1:-3} -i 0.1 -W 5 -q 10.2.0.2 >/dev/null; }
stat0() { cat /sys/class/net/lkd0/statistics/$1; }
stat1() { ns cat /sys/class/net/lkd1/statistics/$1; }
e0() { $tool stats lkd0 | awk -v k="$1:" '$1 == k { print $2 }'; }
e1() { ns $tool stats lkd1 | awk -v k="$1:" '$1 == k { print $2 }'; }

trace_on() {
	echo 0 > $T/tracing_on
	echo 8192 > $T/buffer_size_kb
	echo > $T/trace
	for e in napi/napi_poll net/netif_rx; do echo 1 > $T/events/$e/enable; done
	echo 1 > $T/tracing_on
}
trace_off() {
	echo 0 > $T/tracing_on
	for e in napi/napi_poll net/netif_rx; do echo 0 > $T/events/$e/enable; done
}
# the "work" value of every poll of card $1, one per line
works() { sed -n "s/.*napi_poll: .* for device $1 work \([0-9]*\) budget .*/\1/p" $T/trace; }

# transfer FROM-NS TO-NS TO-IP BYTES: a TCP transfer whose content is checked
transfer() {
	$2 $tool sink 5001 > /tmp/sink & pid=$!
	until grep -q ready /tmp/sink 2>/dev/null; do sleep 0.05; done
	$1 timeout 120 $tool send $3 5001 $4 || { kill $pid; fail "sending over TCP fails or hangs"; return 1; }
	wait $pid
	r=$(tail -1 /tmp/sink); rm /tmp/sink
	[ "$r" = $4 ] || fail "TCP: $4 bytes sent, the receiver says: $r"
}
# blast N: N datagrams lkd0 -> lkd1, print how many arrive
blast() {
	ns $tool udprecv 5002 > /tmp/udp & pid=$!
	until grep -q ready /tmp/udp 2>/dev/null; do sleep 0.05; done
	timeout 60 $tool udpsend 10.2.0.2 5002 $1 1000
	wait $pid
	tail -1 /tmp/udp; rm /tmp/udp
}

setup() {
	ip link set lo up &&
	ip netns add ns1 && ip link set lkd1 netns ns1 &&
	sysctl -qw net.ipv6.conf.lkd0.disable_ipv6=1 &&
	ns sysctl -qw net.ipv6.conf.lkd1.disable_ipv6=1 &&
	ip addr add 10.2.0.1/24 dev lkd0 && ip link set lkd0 up &&
	ns ip addr add 10.2.0.2/24 dev lkd1 && ns ip link set lkd1 up && ns ip link set lo up
}

step1() {
	trace_on
	pingpeer || { trace_off; fail "ping over the cable fails"; return 1; }
	timeout 20 busybox ping -c 3 -i 0.1 -W 5 -s 1400 -q 10.2.0.2 >/dev/null || fail "ping with 1400 bytes fails" || return 1
	trace_off
	[ -n "$(works lkd0)" ] && [ -n "$(works lkd1)" ] || fail "no NAPI poll of lkd0 and lkd1 in the trace: receive must go through NAPI" || return 1
	! grep -q 'netif_rx: dev=lkd' $T/trace || fail "frames are handed over with netif_rx(), not from your poll function" || return 1
	transfer "" ns 10.2.0.2 2000000 || return 1
	transfer ns "" 10.2.0.1 2000000
}

step2() {
	echo 200000 > $delay	# slow interrupts: the ring has to fill up
	trace_on
	# every time ndo_start_xmit() of lkd0 hands a frame back (16 = NETDEV_TX_BUSY)
	echo 'rc == 16' > $T/events/net/net_dev_xmit/filter
	echo 1 > $T/events/net/net_dev_xmit/enable
	r=$(blast 2000)
	echo 0 > $T/events/net/net_dev_xmit/enable
	echo 0 > $T/events/net/net_dev_xmit/filter
	trace_off
	echo 100 > $delay
	[ "$r" = 2000 ] || fail "2000 datagrams sent, $r arrived: a full ring must stop the queue, not lose frames" || return 1
	max=$(works lkd1 | sort -n | tail -1)
	[ "$max" = 16 ] || fail "the largest poll of lkd1 did $max frames, expected the budget, 16" || return 1
	q=$(grep -c 'net_dev_xmit: dev=lkd0 ' $T/trace)
	[ "$q" = 0 ] || fail "$q frames were handed back to the queue: stop it before the ring overflows" || return 1
	transfer "" ns 10.2.0.2 4000000
}

step3() {
	# no ARP during the measurement: a stray frame would upset the accounting
	ip neigh replace 10.2.0.2 lladdr $(ns cat /sys/class/net/lkd1/address) dev lkd0 nud permanent &&
	ns ip neigh replace 10.2.0.1 lladdr $(cat /sys/class/net/lkd0/address) dev lkd1 nud permanent || return 1
	sleep 1
	a=$(stat0 tx_packets); b=$(stat1 rx_packets); c=$(e1 polls); d=$(e1 full_polls); i=$(e1 irqs)
	[ -n "$c" ] && [ -n "$d" ] && [ -n "$i" ] || { fail "ethtool statistics are missing (nettool stats lkd0):"; $tool stats lkd0; return 1; }
	$tool stats lkd0 | grep -q 'driver: lkdnet' || fail "driver name is not lkdnet" || return 1
	echo 200000 > $delay
	trace_on
	r=$(blast 500)
	sleep 0.3
	trace_off
	echo 100 > $delay
	[ "$r" = 500 ] || fail "500 datagrams sent, $r arrived" || return 1
	tx=$(( $(stat0 tx_packets) - a )); rx=$(( $(stat1 rx_packets) - b ))
	sum=0; npoll=0; full=0
	for w in $(works lkd1); do
		sum=$((sum + w)); npoll=$((npoll + 1))
		[ $w = 16 ] && full=$((full + 1))
	done
	[ $rx = $sum ] || fail "lkd1 rx_packets grew by $rx, its NAPI polls did $sum frames" || return 1
	[ $tx = $rx ] || fail "lkd0 tx_packets grew by $tx, lkd1 rx_packets by $rx" || return 1
	[ "$(stat0 tx_bytes)" = "$(stat1 rx_bytes)" ] || fail "tx_bytes of lkd0 and rx_bytes of lkd1 differ" || return 1
	[ $(( $(e1 polls) - c )) = $npoll ] || fail "polls: the driver says $(( $(e1 polls) - c )), the trace $npoll" || return 1
	[ $(( $(e1 full_polls) - d )) = $full ] || fail "full_polls: the driver says $(( $(e1 full_polls) - d )), the trace $full" || return 1
	i=$(( $(e1 irqs) - i ))
	[ $i -gt 0 ] && [ $i -lt $((rx / 4)) ] || fail "$i interrupts for $rx frames: NAPI should need far fewer interrupts than frames" || return 1
	[ "$(e0 tx_stops)" -gt 0 ] && [ "$(e0 tx_wakes)" -gt 0 ] || fail "tx_stops=$(e0 tx_stops) tx_wakes=$(e0 tx_wakes), expected both above 0" || return 1
	a=$(stat0 tx_dropped)
	ns ip link set lkd1 down
	busybox ping -c 2 -i 0.2 -W 1 -q 10.2.0.2 >/dev/null
	ns ip link set lkd1 up
	[ "$(stat0 tx_dropped)" -gt $a ] || fail "frames sent to a card that is down must count in tx_dropped"
}

# traffic in both directions until flood_stop
flood_start() {
	# ip netns exec itself, not ns(): $! must be the loop, so that kill stops it
	ip netns exec ns1 sh -c 'while :; do ./user/nettool udpsend 10.2.0.1 5009 500 1000; done' >/dev/null 2>&1 & f1=$!
	sh -c 'while :; do ./user/nettool udpsend 10.2.0.2 5009 500 1000; done' >/dev/null 2>&1 & f2=$!
}
flood_stop() { { kill $f1 $f2; wait $f1 $f2; } 2>/dev/null; }

step4() {
	# take the receiver down while the sender's ring is full: with an interrupt
	# this late, the ring is still full however slowly "ip" starts
	echo 3000000 > $delay
	timeout 20 $tool udpsend 10.2.0.2 5009 500 1000 & pid=$!
	sleep 0.3
	ns ip link set lkd1 down
	echo 100 > $delay
	ns ip link set lkd1 up
	wait $pid || fail "the sender hangs after the peer went down" || return 1
	pingpeer || fail "ping fails after down/up of lkd1: is the queue of lkd0 still stopped?" || return 1

	flood_start
	i=0
	while [ $i -lt 20 ]; do
		ip link set lkd0 down && ip link set lkd0 up &&
		ns ip link set lkd1 down && ns ip link set lkd1 up || fail "down/up under traffic failed" || break
		i=$((i + 1))
	done
	# quiet the cable first: under a flood a single ping may well get lost
	flood_stop
	pingpeer 3 || fail "ping fails after 20 rounds of down/up under traffic"; ok=$?
	flood_start
	echo 3000 > $delay
	sleep 0.2
	timeout 30 rmmod lkdnet || { fail "rmmod under traffic fails or hangs"; ok=1; }
	flood_stop
	[ $ok = 0 ] || return 1
	! ip link show lkd0 >/dev/null 2>&1 || fail "lkd0 still exists after rmmod"
}

insmod lkdnet.ko || { echo "✗ insmod lkdnet.ko failed"; exit 1; }
setup || { echo "✗ cannot set up lkd0 and lkd1"; exit 1; }

check 1 "ping 和 TCP 通过 NAPI 走过虚拟网线" step1
check 2 "环满就停队列，有空再唤醒；轮询守预算" step2
check 3 "统计和 ethtool 与实际一致" step3
check 4 "有流量时 down/up、卸载" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|exceeding its budget|unregister_netdevice: waiting|NETDEV WATCHDOG'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
