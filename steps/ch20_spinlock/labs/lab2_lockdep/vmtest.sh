# Runs inside the VM, once per boot. $1 = the scenario to test.
step=$1
case $step in
1) title="递归加锁" ;;
2) title="AB-BA：两把锁的顺序" ;;
3) title="和定时器共享的锁" ;;
4) title="拿着自旋锁睡觉" ;;
esac
pattern='possible recursive locking|circular locking dependency|inconsistent lock state|sleeping function called|BUG:|WARNING:|Oops'

fail() {
	echo "✗ 第 $step 步：$title"
	for line in "$@"; do echo "    $line"; done
	dmesg > "scenario$step.log"
	exit 1
}

grep -q 'debug_locks: *1' /proc/lockdep_stats ||
	fail "lockdep is not running (is this the debug kernel?)"

# In the background: a real deadlock never comes back.
insmod deadlocks.ko scenario="$step" &
pid=$!
n=0
while kill -0 $pid 2>/dev/null && [ $n -lt 50 ]; do
	sleep 0.1
	n=$((n + 1))
done

report=$(dmesg | grep -E "$pattern" | head -n 1 | sed 's/^\[[^]]*\] //')
if kill -0 $pid 2>/dev/null; then
	fail "insmod never returned: a CPU is stuck" "$report"
fi
wait $pid || fail "insmod failed"
rmmod deadlocks || fail "rmmod failed"
report=$(dmesg | grep -E "$pattern" | head -n 1 | sed 's/^\[[^]]*\] //')
[ -z "$report" ] || fail "$report"
grep -q 'debug_locks: *1' /proc/lockdep_stats || fail "lockdep reported something"
dmesg | grep -q "deadlocks: RESULT $step PASS" ||
	fail "no report, but the function no longer does its job"
dmesg > "scenario$step.log"
echo "✓ 第 $step 步：$title"
