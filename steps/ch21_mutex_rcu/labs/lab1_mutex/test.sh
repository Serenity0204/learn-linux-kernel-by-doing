# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

insmod mutextest.ko steps="$last" || { echo "✗ insmod mutextest.ko failed"; exit 1; }
log=$(dmesg | sed -n 's/^.*mutextest: //p')

check() {
	step=$1; title=$2; need=$3
	[ "$last" -ge "$step" ] || return 0
	if [ "$(echo "$log" | grep -c "^RESULT $step PASS")" -ge "$need" ] &&
	   ! echo "$log" | grep -q "^RESULT $step FAIL"; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
		# the notes that came just before a failing test of this step
		echo "$log" | awk -v s="$step" '
			/^NOTE /  { sub(/^NOTE /, ""); notes = notes "    " $0 "\n"; next }
			/^RESULT / { if ($2 == s && $3 == "FAIL") printf "%s", notes; notes = "" }'
	fi
}

check 1 "锁空着时，trylock 和 lock 走快路径" 1
check 2 "拿不到锁的任务睡下去，解锁能叫醒它" 3
check 3 "只有持锁者能解锁" 1
check 4 "等待可以被 SIGKILL 打断，唤醒不会被吞掉" 2
check 5 "读者并行，写者独占且不会饿死" 2
echo "$log" | sed -n 's/^TABLE /    /p'

rmmod mutextest || { echo "✗ rmmod mutextest failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
