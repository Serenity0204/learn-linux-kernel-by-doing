# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
tool=./user/mytptool
T=/sys/kernel/tracing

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
# start FILE COMMAND...: run it in the background, wait until it says "ready"
start() {
	f=$1; shift
	"$@" > $f 2>&1 & pid=$!
	until grep -q ready $f 2>/dev/null; do
		kill -0 $pid 2>/dev/null || { cat $f; return 1; }
		sleep 0.05
	done
}

setup() {
	ip link set lo up && ip netns add ns1 &&
	ip link add v0 mtu 9000 type veth peer name v1 mtu 9000 netns ns1 &&
	ip addr add 10.3.0.1/24 dev v0 && ip link set v0 up &&
	ns ip addr add 10.3.0.2/24 dev v1 && ns ip link set v1 up && ns ip link set lo up
}

step1() {
	$tool ports || return 1
	# the same port in two network namespaces is two ports
	start /tmp/hold $tool hold || return 1
	ns timeout 2 $tool hold > /tmp/hold2 2>&1
	code=$?
	kill $pid
	[ $code = 124 ] || [ $code = 143 ] || { cat /tmp/hold2; fail "ns1 cannot bind a port that only init has bound"; }
}

step2() {
	start /tmp/raw ns $tool raw 7000 || return 1
	$tool send 10.3.0.2 7000 hello 4242 || return 1
	wait $pid || { cat /tmp/raw; return 1; }
	r=$(tail -1 /tmp/raw)
	[ "$r" = "sport=4242 text=hello" ] || fail "expected 'sport=4242 text=hello', got '$r'"
}

step3() {
	$tool api || return 1
	start /tmp/srv ns $tool server 7001 || return 1
	timeout 60 $tool client 10.3.0.2 7001 200 || { kill $pid; return 1; }
	wait $pid || { cat /tmp/srv; return 1; }

	start /tmp/cnt ns $tool count 7002 || return 1
	$tool bad 10.3.0.2 7002 || return 1
	wait $pid
	r=$(grep -c ^got /tmp/cnt)
	grep -qx 'got 4 good' /tmp/cnt && [ $r = 1 ] || { cat /tmp/cnt; fail "exactly one datagram ('good', 4 bytes) may arrive"; return 1; }

	# only the Ethernet header of these frames is in the linear part of the skb
	mac=$(ns cat /sys/class/net/v1/address)
	start /tmp/cnt ns $tool count 7003 || return 1
	for i in 1 2 3; do $tool frame v0 $mac 10.3.0.1 10.3.0.2 7003; done
	wait $pid
	[ "$(tail -1 /tmp/cnt)" = 3 ] && grep -qx 'got 6000 paged' /tmp/cnt || { cat /tmp/cnt; fail "3 datagrams with paged data must arrive, 6000 bytes each"; return 1; }

	# a port bound in ns1 is not bound here: the datagram has no receiver
	start /tmp/cnt ns $tool count 7004 || return 1
	echo > $T/trace; echo 1 > $T/events/skb/kfree_skb/enable
	$tool send 127.0.0.1 7004 nobody
	sleep 0.3
	echo 0 > $T/events/skb/kfree_skb/enable
	wait $pid
	[ "$(tail -1 /tmp/cnt)" = 0 ] || fail "a datagram crossed from one namespace into another" || return 1
	grep -q 'protocol=2048.*reason: NO_SOCKET' $T/trace || fail "no kfree_skb with reason NO_SOCKET for a datagram without receiver"
}

step4() {
	$tool peers || return 1
	start /tmp/hold $tool hold || return 1
	rmmod mytp 2>/dev/null && { fail "rmmod succeeded while a socket is open"; return 1; }
	kill $pid; wait $pid 2>/dev/null

	# sockets come and go while datagrams pour in
	start /tmp/srv ns $tool server 7001 || return 1
	# ip netns exec itself, not ns(): $! must be the loop, so that kill stops it
	flood='while :; do ./user/mytptool send 10.3.0.1 7005 flood; done'
	ip netns exec ns1 sh -c "$flood" >/dev/null 2>&1 & f1=$!
	ip netns exec ns1 sh -c "$flood" >/dev/null 2>&1 & f2=$!
	i=0; ok=0
	while [ $i -lt 30 ]; do
		timeout 1 $tool count 7005 >/dev/null 2>&1
		[ $? = 124 ] || { ok=1; break; }
		i=$((i + 5))
		$tool ports || { ok=1; break; }
	done
	{ kill $f1 $f2 $pid; wait $f1 $f2 $pid; } 2>/dev/null
	[ $ok = 0 ] || fail "bind or receive fails under load" || return 1

	ip netns exec ns1 sh -c "$flood" >/dev/null 2>&1 & f1=$!
	sleep 0.3
	i=0
	until rmmod mytp 2>/dev/null; do
		i=$((i + 1))
		[ $i -lt 100 ] || break
		sleep 0.1
	done
	{ kill $f1; wait $f1; } 2>/dev/null
	! grep -qw ^mytp /proc/modules || fail "rmmod fails: a socket or a reference was leaked"
}

setup || { echo "✗ cannot set up the network"; exit 1; }
insmod mytp.ko || { echo "✗ insmod mytp.ko failed"; exit 1; }

check 1 "socket 和 bind：端口不能重复，按网络命名空间分开" step1
check 2 "发送：线上的头部和校验和正确" step2
check 3 "接收：交给对的 socket，唤醒读者，拒绝坏包" step3
check 4 "connect 只收对端；有流量时关闭、卸载" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|unregister_netdevice: waiting'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
