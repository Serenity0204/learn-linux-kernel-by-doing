# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
P=/proc/skbfw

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

n() { awk -v k="$1" '$1 == k { print $2 }' $P; }
ns() { ip netns exec ns1 "$@"; }
# send DPORT COUNT [options]: UDP datagrams built by hand, from ns1
send() { p=$1; c=$2; shift 2; ns ./user/pkt send v1 $mac 10.1.0.2 10.1.0.1 $p $c "$@"; }
# got PORT COMMAND...: how many datagrams arrive on PORT while COMMAND runs
got() {
	port=$1; shift
	./user/pkt recv $port 500 > /tmp/got.$port & pid=$!
	until grep -q ready /tmp/got.$port 2>/dev/null; do sleep 0.05; done
	"$@"
	wait $pid
	tail -1 /tmp/got.$port
}

setup() {
	ip netns add ns1 &&
	ip link add v0 mtu 9000 type veth peer name v1 mtu 9000 netns ns1 &&
	ip addr add 10.1.0.1/24 dev v0 && ip link set v0 up &&
	ns ip addr add 10.1.0.2/24 dev v1 && ns ip link set v1 up && ns ip link set lo up &&
	ip link set lo up
}

step1() {
	[ -r $P ] || fail "no $P" || return 1
	a=$(n seen)
	ns busybox ping -c 3 -i 0.2 -W 5 -q 10.1.0.1 >/dev/null || fail "ping from ns1 fails" || return 1
	d=$(( $(n seen) - a ))
	[ $d -ge 3 ] || fail "3 pings came in, 'seen' grew by $d: is the hook registered?"
}

step2() {
	a=$(n udp); b=$(n nonlinear)
	r=$(got 7001 send 7001 20)
	[ "$r" = 20 ] || fail "20 datagrams sent, $r received" || return 1
	r=$(got 7002 send 7002 20 -s 6000)
	[ "$r" = 20 ] || fail "20 large datagrams sent, $r received" || return 1
	d=$(( $(n udp) - a ))
	[ $d = 40 ] || fail "40 UDP packets came in, 'udp' grew by $d" || return 1
	d=$(( $(n nonlinear) - b ))
	[ $d -ge 20 ] || fail "20 large packets have paged data, 'nonlinear' grew by $d"
}

hits() { awk -v p=$1 -v d=$2 '$1 == "rule" && $2 == p && $3 == d { print $5 }' $P; }

# expect TITLE DPORT SENT EXPECTED [options]
expect() {
	t=$1; p=$2; c=$3; want=$4; shift 4
	r=$(got $p send $p $c "$@")
	[ "$r" = $want ] || fail "$t: sent $c to port $p, expected $want to arrive, got $r"
}

step3() {
	echo "drop udp 9000" > $P || fail "writing a rule fails" || return 1
	a=$(n dropped)
	expect "small packets" 9000 5 0 || return 1
	expect "another port" 7001 5 5 || return 1
	# ports take turns: a stale byte left in memory cannot help twice
	for i in 1 2 3; do
		expect "headers in paged data" 7003 4 4 -s 6000 || return 1
		expect "headers in paged data" 9000 4 0 -s 6000 || return 1
	done
	expect "packets with IP options" 9000 5 0 -o || return 1
	expect "packets with IP options" 7001 5 5 -o || return 1
	d=$(( $(n dropped) - a ))
	[ $d = 22 ] || fail "22 packets had to be dropped, 'dropped' grew by $d" || return 1
	[ "$(hits udp 9000)" = 22 ] || fail "rule line: expected 'rule udp 9000 hits 22', got '$(grep ^rule $P)'" || return 1

	# a later fragment has no UDP header: its payload must not be read as one
	a=$(n dropped)
	send 9000 5 -f
	sleep 0.3
	d=$(( $(n dropped) - a ))
	[ $d = 0 ] || fail "$d non-first fragments dropped: there is no port in them" || return 1

	# the kernel's own record of why the packet died
	T=/sys/kernel/tracing
	echo > $T/trace
	echo 1 > $T/events/skb/kfree_skb/enable
	send 9000 2
	sleep 0.3
	echo 0 > $T/events/skb/kfree_skb/enable
	c=$(grep -c 'reason: NETFILTER_DROP' $T/trace)
	[ $c = 2 ] || fail "expected 2 frees with reason NETFILTER_DROP, the trace has $c (return NF_DROP, do not free the skb yourself)" || return 1

	echo "drop icmp" > $P
	ns busybox ping -c 1 -W 1 -q 10.1.0.1 >/dev/null && { fail "ping still works with 'drop icmp'"; return 1; }
	echo "drop tcp 8000" > $P
	busybox nc -l -p 8000 </dev/null >/dev/null & l1=$!
	busybox nc -l -p 8001 </dev/null >/dev/null & l2=$!
	sleep 0.3
	ns timeout 2 busybox nc 10.1.0.1 8000 </dev/null && { fail "TCP to port 8000 still connects"; return 1; }
	ns timeout 5 busybox nc 10.1.0.1 8001 </dev/null || { fail "TCP to port 8001 must not be dropped"; return 1; }
	kill $l1 $l2 2>/dev/null
	echo flush > $P
	! grep -q ^rule $P || fail "rules left after flush" || return 1
	expect "after flush" 9000 5 5 || return 1
	! echo "drop udp 70000" > $P 2>/dev/null || fail "port 70000 accepted" || return 1
	! echo "nonsense" > $P 2>/dev/null || fail "nonsense accepted"
}

step4() {
	# ip netns exec itself, not ns(): $! must be the loop, so that kill stops it
	ip netns exec ns1 sh -c "while :; do ./user/pkt send v1 $mac 10.1.0.2 10.1.0.1 9000 2000 -s 200; done" >/dev/null 2>&1 & flood=$!
	i=0
	while [ $i -lt 100 ]; do
		echo "drop udp 9000" > $P && echo "drop udp 9001" > $P && cat $P >/dev/null &&
		echo flush > $P || fail "changing rules under traffic failed" || break
		i=$((i + 1))
	done
	echo "drop udp 9000" > $P
	rmmod skbfw || fail "rmmod under traffic failed"
	sleep 0.5
	{ kill $flood; wait $flood; } 2>/dev/null
	[ ! -e $P ] || fail "$P is still there after rmmod" || return 1
	ns busybox ping -c 1 -W 5 -q 10.1.0.1 >/dev/null || fail "ping fails after rmmod"
}

setup || { echo "✗ cannot set up the network"; exit 1; }
mac=$(cat /sys/class/net/v0/address)
insmod skbfw.ko || { echo "✗ insmod skbfw.ko failed"; exit 1; }

check 1 "挂上钩子，数到进来的包" step1
check 2 "安全地认出协议（包括分页数据）" step2
check 3 "运行时改规则，匹配的包丢掉" step3
check 4 "有流量时改规则、卸载" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|unregister_netdevice: waiting'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
