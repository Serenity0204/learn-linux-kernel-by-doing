# Runs inside the VM, once per boot. $1 = the step to test.
step=$1
case $step in
1) title="kmemleak：出错路径漏掉的对象" ;;
2) title="kmemleak：卸载时漏掉的对象" ;;
3) title="kmemleak：藏起来的指针（误报）" ;;
4) title="lockdep：两个账户互相转账" ;;
5) title="lockdep：和硬中断共享的锁" ;;
6) title="原子上下文里睡眠" ;;
esac
kml=/sys/kernel/debug/kmemleak
dmesg -n 1	# reports are read from the log, keep them off the screen
pattern='possible recursive locking|circular locking dependency|inconsistent lock state|Invalid wait context|sleeping function called|scheduling while atomic|BUG:|WARNING:|Oops'

fail() {
	echo "✗ 第 $step 步：$title"
	for line in "$@"; do [ -z "$line" ] || echo "    $line"; done
	dmesg > "step$step.log"
	exit 1
}

report() { dmesg | grep -E "$pattern" | head -n 1 | sed 's/^\[[^]]*\] *//'; }
note() { dmesg | sed -n 's/.*leaklock: NOTE /note: /p' | head -n 1; }

# load the module once; give up if insmod does not come back
load() {
	insmod leaklock.ko part="$step" mode="$1" &
	pid=$!
	n=0
	while kill -0 $pid 2>/dev/null && [ $n -lt 80 ]; do
		sleep 0.1
		n=$((n + 1))
	done
	kill -0 $pid 2>/dev/null &&
		fail "insmod never returned: two threads wait for each other" "$(report)"
	wait $pid || fail "insmod failed"
	[ -z "$(report)" ] || fail "$(report)"
	dmesg | grep -q "leaklock: part $step PASS" ||
		fail "no report, but the part no longer does its job" "$(note)"
}

# new leaks of the processes that loaded or removed the module, into kmemleak.log
scan() {
	# an object must be 5 seconds old before kmemleak reports it
	sleep 6
	echo scan > $kml
	echo scan > $kml
	cat $kml > kmemleak.log
}

no_leaks() {
	scan
	found=$(grep -cE 'comm "(insmod|rmmod)"' kmemleak.log)
	[ "$found" = 0 ] ||
		fail "kmemleak: $found unreferenced objects ($1), see kmemleak.log" \
			"$(grep -m1 -E '^unreferenced' kmemleak.log)" \
			"$({ grep -m1 leaklock kmemleak.log || grep -m1 'comm "' kmemleak.log; } | sed 's/^ *//')"
}

case $step in
[123])
	[ -e $kml ] || fail "no kmemleak (is this the debug kernel?)"
	# forget everything that was there before
	echo scan > $kml
	echo clear > $kml
	load 0
	no_leaks "module loaded"
	rmmod leaklock || fail "rmmod failed"
	[ -z "$(report)" ] || fail "$(report)"
	no_leaks "after rmmod"
	;;
*)
	grep -q 'debug_locks: *1' /proc/lockdep_stats ||
		fail "lockdep is not running (is this the debug kernel?)"
	load 0
	rmmod leaklock || fail "rmmod failed"
	[ -z "$(report)" ] || fail "$(report)"
	if [ "$step" != 5 ]; then
		# once more, now with a second thread in the way
		dmesg -c > /dev/null
		load 1
		rmmod leaklock || fail "rmmod failed"
		[ -z "$(report)" ] || fail "$(report)"
	fi
	grep -q 'debug_locks: *1' /proc/lockdep_stats ||
		fail "lockdep reported something"
	;;
esac
dmesg > "step$step.log"
echo "✓ 第 $step 步：$title"
