# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
drv=/sys/bus/pci/drivers/lkdser
p0=$drv/0000:00:02.0	# /dev/lkdser0
p1=$drv/0000:00:03.0	# /dev/lkdser1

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

step1() {
	for i in 0 1; do
		[ -c /dev/lkdser$i ] || fail "/dev/lkdser$i is missing" || return 1
	done
	for p in $p0 $p1; do
		v=$(cat $p/regs) || fail "cannot read regs" || return 1
		case $v in
		"lcr=03 dll=01 mcr=0b "*) ;;
		*) fail "expected lcr=03 dll=01 mcr=0b, got $v"; return 1 ;;
		esac
	done
	grep -qw -e '0000:00:02.0' /proc/ioports || fail "BAR0 is not reserved: see /proc/ioports"
}

# something sent by port 0 has arrived at port 1: still in the chip, or counted
arrived() { [ $(( $(cat $p1/lsr) & 1 )) = 1 ] || [ "$(cat $p1/rx_count)" -gt "$before" ]; }

step2() {
	before=$(cat $p1/rx_count)
	printf hello > /dev/lkdser0 || fail "write to /dev/lkdser0 failed" || return 1
	n=0
	while ! arrived; do
		n=$((n + 1)); [ $n -lt 50 ] || { fail "nothing arrived at the other port"; return 1; }
		sleep 0.1
	done
}

step3() {
	sleep 0.5
	a=$(cat $p1/rx_count); b=$(cat $p0/rx_count)
	printf 0123456789012345678901234567890123456789 > /dev/lkdser0 || return 1
	n=0
	while [ $(( $(cat $p1/rx_count) - a )) != 40 ]; do
		n=$((n + 1))
		[ $n -lt 50 ] || { fail "sent 40 bytes, port 1 received $(( $(cat $p1/rx_count) - a ))"; return 1; }
		sleep 0.1
	done
	v=$(( $(cat $p0/rx_count) - b ))
	[ $v = 0 ] || fail "port 0 received $v bytes although nobody sent to it"
}

step4() { timeout 60 ./user/sertest block; }

step5() {
	a=$(cat $p0/tx_irqs)
	timeout 90 ./user/sertest big || return 1
	v=$(( $(cat $p0/tx_irqs) - a ))
	[ $v -gt 0 ] || fail "no transmit interrupt: write() still polls" || return 1
	v=$(cat $p1/overruns)
	[ "$v" = 0 ] || fail "port 1 lost $v bytes"
}

step6() {
	timeout 60 ./user/sertest unbind || return 1
	echo 0000:00:03.0 > $drv/bind || fail "bind after unbind failed" || return 1
	[ -c /dev/lkdser1 ] || fail "/dev/lkdser1 did not come back" || return 1
	timeout 60 ./user/sertest block || return 1
	rmmod lkdser || fail "rmmod failed" || return 1
	! grep -q lkdser /proc/interrupts || fail "a handler is still registered after rmmod"
}

insmod lkdser.ko || { echo "✗ insmod lkdser.ko failed"; exit 1; }

check 1 "认出两个串口并设好 115200 8N1" step1
check 2 "轮询发送：字节到达另一端" step2
check 3 "接收中断与环形缓冲" step3
check 4 "阻塞读、O_NONBLOCK 与信号" step4
check 5 "发送中断：32 KiB 一字不差" step5
check 6 "有人在睡时 unbind" step6

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|nobody cared'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
