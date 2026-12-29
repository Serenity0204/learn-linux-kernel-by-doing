# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
d=/sys/kernel/debug/invlab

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

# field <name> <line>: the value of name=... in one output line
field() { echo " $2" | sed -n "s/.* $1=\([^ ]*\).*/\1/p"; }

step1() {
	out=$(timeout 60 ./user/wakelat other 0) || { fail "wakelat failed: $out"; return 1; }
	echo "    $out"
	p50=$(field p50_us "$out"); max=$(field max_us "$out")
	[ "$p50" -gt 0 ] && [ "$p50" -lt 50000 ] ||
		fail "idle CPU: expected a p50 between 0 and 50000 us, got $p50 (did you measure?)"
}

step2() {
	o=$(timeout 60 ./user/wakelat other 4) || { fail "wakelat other failed: $o"; return 1; }
	f=$(timeout 60 ./user/wakelat fifo 4) || { fail "wakelat fifo failed: $f"; return 1; }
	echo "    $o"; echo "    $f"
	[ "$(field policy "$f")" = 1 ] ||
		fail "fifo mode runs with policy=$(field policy "$f"), expected 1 (SCHED_FIFO)" || return 1
	a=$(field avg_wait_us "$o"); b=$(field avg_wait_us "$f")
	[ $((b * 3)) -lt "$a" ] ||
		fail "average wait on the run queue: SCHED_FIFO ($b us) should be under a third of SCHED_OTHER ($a us)"
}

# has <line> <earlier> <later>: both events are there, in this order
has() {
	case "$1 " in
	*" $2 "*"$3 "*) return 0 ;;
	*) return 1 ;;
	esac
}

step3() {
	out=$(timeout 60 ./user/inversion plain) || { fail "inversion failed: $out"; return 1; }
	echo "    $out"
	has "$out" H_wants M_done && has "$out" M_done H_lock ||
		fail "expected an inversion: H_wants ... M_done ... H_lock"
}

step4() {
	for i in 1 2 3; do
		out=$(timeout 60 ./user/inversion pi) || { fail "inversion failed: $out"; return 1; }
		has "$out" H_wants L_unlock && has "$out" H_lock M_done ||
			{ fail "expected H to get the lock before M is done: $out"; return 1; }
	done
	echo "    $out"
}

step5() {
	insmod invlab.ko || { fail "insmod invlab.ko failed"; return 1; }
	for i in 1 2 3; do
		echo 1 > $d/run || { fail "writing run failed"; return 1; }
		out=$(cat $d/result)
		has "$out" H_wants L_unlock && has "$out" H_lock M_done ||
			{ fail "expected H to get the lock before M is done, $out"; return 1; }
	done
	echo "    $out"
	rmmod invlab || fail "rmmod failed"
}

check 1 "周期性睡眠，量出醒来晚了多少" step1
check 2 "有 4 个忙进程时，SCHED_FIFO 排队时间短得多" step2
check 3 "复现优先级反转" step3
check 4 "优先级继承：H 不再等 M" step4
check 5 "内核里：rt_mutex" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
