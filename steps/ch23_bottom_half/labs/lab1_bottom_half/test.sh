# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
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

stat() { sed -n "s/^$1 //p" /proc/bhlab; }

# load in a mode, fire 200 interrupts, wait (at most 20 s) until all are processed
burst() {
	echo > $T/trace
	insmod bhlab.ko mode=$1 || { fail "insmod mode=$1 failed"; return 1; }
	echo 200 > /proc/bhlab
	n=0
	while [ $(stat processed) -lt 200 ]; do
		n=$((n + 1))
		if [ $n -gt 200 ]; then
			fail "200 interrupts: expected 200 items processed, got $(stat processed)"
			rmmod bhlab
			return 1
		fi
		sleep 0.1
	done
	sleep 0.1
}

expect() {	# expect <name> <value>
	v=$(stat $1)
	[ "$v" = "$2" ] || fail "$1: expected $2, got $v"
}

traced() {	# traced <function>: how often the trace shows it
	grep -cE "function[ =]$1( |$)" $T/trace
}

step1() {
	burst 1 || return 1
	expect in_softirq 200 || { rmmod bhlab; return 1; }
	expect other_cpu 0 || { rmmod bhlab; return 1; }
	n=$(traced bh_tasklet_fn)
	rmmod bhlab || return 1
	[ $n -gt 0 ] || fail "the trace shows no run of bh_tasklet_fn: is it a tasklet?" || return 1
	echo "    200 次中断，bh_tasklet_fn 跑了 $n 次"
}

step2() {
	burst 2 || return 1
	expect in_task 200 || { rmmod bhlab; return 1; }
	n=$(traced bh_work_fn)
	[ $(stat max_running) = 1 ] || { fail "bh_store() was not called"; rmmod bhlab; return 1; }
	rmmod bhlab || return 1
	[ $n -gt 0 ] || fail "the trace shows no run of bh_work_fn" || return 1
	echo "    200 次中断，bh_work_fn 只跑了 $n 次"
}

step3() {
	burst 3 || return 1
	expect in_softirq 200 || { rmmod bhlab; return 1; }
	n=$(traced bh_bhwork_fn)
	rmmod bhlab || return 1
	[ $n -gt 0 ] || fail "the trace shows no work item bh_bhwork_fn: is it a BH work?" || return 1
}

step4() {
	burst 4 || return 1
	expect in_task 200 || { rmmod bhlab; return 1; }
	v=$(stat max_running)
	n=$(traced bh_channel_fn)
	rmmod bhlab || return 1
	[ $v = 1 ] || fail "items stored at the same time: expected at most 1, got $v" || return 1
	[ $n -ge 4 ] || fail "expected the 4 channel works in the trace, saw $n runs" || return 1
}

# unload in the middle of a burst, then give stale timers and works time to hit
unload_busy() {
	insmod bhlab.ko mode=$1 || { fail "insmod mode=$1 failed"; return 1; }
	echo 800 > /proc/bhlab
	sleep 0.05
	echo "    （mode=$1：中断还在来，现在 rmmod。内核若崩溃，原因是卸载时还有东西没取消）" > /dev/kmsg
	rmmod bhlab || { fail "rmmod failed"; return 1; }
	sleep 0.3
	if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
		fail "mode=$1: the kernel complained after rmmod:"
		dmesg | grep -E -m3 'BUG:|WARNING:|Oops|Unable to handle'
		return 1
	fi
}

step5() {
	insmod bhlab.ko mode=1 || return 1
	sleep 0.5
	v=$(stat beats)
	rmmod bhlab || return 1
	[ $v -ge 5 ] || fail "after 0.5 s: expected at least 5 heartbeats, got $v" || return 1
	for m in 1 2 3 4 4; do
		unload_busy $m || return 1
	done
}

echo 1 > $T/events/irq/tasklet_entry/enable
echo 1 > $T/events/workqueue/workqueue_execute_start/enable

check 1 "tasklet：软中断里处理" step1
check 2 "workqueue：进程上下文，可以睡" step2
check 3 "BH workqueue：work 的写法，软中断的上下文" step3
check 4 "有序 workqueue：同一时间只有一个" step4
check 5 "心跳与卸载：取消干净" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
