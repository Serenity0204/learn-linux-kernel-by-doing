# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
A=0000:00:05.0
B=0000:00:09.0
sys=/sys/bus/pci/devices
T=/sys/kernel/tracing

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if "$@" > /tmp/out 2>&1; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	cat /tmp/out
}

# the line of our interrupt in /proc/interrupts, if it has a handler
line() { grep "$1" /proc/interrupts; }

raise() {	# raise <card> <bits>
	echo $2 > $sys/$1/raise
	sleep 0.2
}

quiet_line() {
	for d in $A $B; do
		v=$(cat $sys/$d/pending)
		[ "$v" = 0x0 ] || fail "card $d still interrupts: pending = $v (not acknowledged)" || return 1
	done
	! dmesg | grep -q 'nobody cared' || fail "the kernel says: nobody cared"
}

step1() {
	line 'edushare.*edushare' > /dev/null || fail "expected two handlers on one line of /proc/interrupts" || return 1
	raise $A 1; raise $B 1
	quiet_line || return 1
	echo $A > /sys/bus/pci/drivers/edushare/unbind
	line edushare > /dev/null || fail "unbinding one card removed both handlers (dev_id?)" || return 1
	raise $B 1
	v=$(cat $sys/$B/pending)
	[ "$v" = 0x0 ] || fail "after unbinding $A, card $B is not served" || return 1
	echo $A > /sys/bus/pci/drivers/edushare/bind
	line 'edushare.*edushare' > /dev/null || fail "no second handler after rebinding"
}

step2() {
	rmmod edushare && insmod edushare.ko || return 1
	raise $A 1; raise $A 1; raise $A 1; raise $B 1
	a=$(cat $sys/$A/stats); b=$(cat $sys/$B/stats)
	[ "$a" = "4 3" ] || fail "card A, \"asked mine\": expected \"4 3\", got \"$a\"" || return 1
	[ "$b" = "4 1" ] || fail "card B, \"asked mine\": expected \"4 1\", got \"$b\""
}

step3() {
	rmmod edushare || return 1
	insmod broken.ko || return 1
	raise $A 1
	sleep 1
	if dmesg | grep -q 'nobody cared'; then
		dmesg | grep -E 'nobody cared|Disabling IRQ' | sed 's/^/    /'
		rmmod broken
		return 1
	fi
	v=$(cat $sys/$A/mine)
	rmmod broken
	[ "$v" = 1 ] || fail "broken.ko: one interrupt raised, handled $v times" || return 1
	insmod edushare.ko
}

step4() {
	echo 0 > $T/trace
	echo 1 > $T/events/irq/irq_handler_entry/enable
	echo 1 > $T/events/irq/irq_handler_exit/enable
	read m0 < $sys/$B/stats
	echo 0x100 > $sys/$A/raise
	echo 1 > $sys/$B/raise		# while the thread of card A works
	read done_now who < $sys/$A/work
	read asked mine_now < $sys/$B/stats
	[ "$done_now" = 0 ] || fail "the write to raise returned after the slow work: it is not in a thread" || return 1
	[ "$mine_now" = "${m0#* }" ] || fail "card B was served while the thread of A worked: IRQF_ONESHOT?" || return 1
	for i in $(seq 50); do
		read done_now who < $sys/$A/work
		[ "$done_now" = 1 ] && break
		sleep 0.1
	done
	echo 0 > $T/events/irq/enable
	[ "$done_now" = 1 ] || fail "the slow work never finished (done = $done_now)" || return 1
	case $who in
	irq/*) ;;
	*) fail "the slow work ran in \"$who\", not in an interrupt thread"; return 1 ;;
	esac
	sleep 0.2
	read asked mine_now < $sys/$B/stats
	[ "$mine_now" = $(( ${m0#* } + 1 )) ] || fail "card B lost its interrupt" || return 1
	# the longest time spent in a hard handler, from the trace
	us=$(awk '/irq_handler_entry.*edushare/ { split($0, a, /: irq_/); n = split(a[1], f, " "); t = f[n] + 0; open = 1 }
		/irq_handler_exit/ && open { split($0, a, /: irq_/); n = split(a[1], f, " ")
			d = (f[n] - t) * 1000000; if (d > max) max = d; open = 0 }
		END { printf "%d", max }' $T/trace)
	[ "$us" -lt 100000 ] || fail "a hard handler took $us us" || return 1
	echo "    slow work done by $who; longest hard handler: $us us"
}

step5() {
	cat $sys/$A/events > /dev/null
	raise $A 1; raise $A 2; raise $A 4
	v=$(cat $sys/$A/events)
	[ "$v" = "3 7" ] || fail "events: expected \"3 7\", got \"$v\"" || return 1
	v=$(cat $sys/$A/events)
	[ "$v" = "0 0" ] || fail "events, read again: expected \"0 0\", got \"$v\"" || return 1
	if dmesg | grep -Eq "inconsistent lock state|Invalid wait context"; then
		fail "lockdep complains about the lock (see dmesg)"; return 1
	fi
	! dmesg | grep -q 'WARNING:' || fail "the kernel warned: is the lock held where it must be?"
}

dmesg -n 1	# the debug kernel is chatty
insmod edushare.ko || { echo "✗ insmod edushare.ko failed"; exit 1; }

check 1 "共享一条线：两个处理函数，各认各的卡" step1
check 2 "计数：谁被问过，谁应了" step2
check 3 "修好 broken.ko" step3
check 4 "慢活放进线程，硬中断部分立刻返回" step4
check 5 "进程和处理函数共用的数据" step5

[ $bad = 0 ] && { rmmod edushare || { echo "✗ rmmod edushare failed"; bad=1; }; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|nobody cared'; then
	dmesg | grep -E -m3 -A3 "BUG:|WARNING:|Oops|Call trace|nobody cared"
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
