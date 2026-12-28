# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

n=$((last < 4 ? last : 4))
insmod locktest.ko steps="$n" || { echo "✗ insmod locktest.ko failed"; exit 1; }
log=$(dmesg | sed -n 's/^.*locktest: //p')

check() {
	step=$1; title=$2; need=$3
	[ "$last" -ge "$step" ] || return 0
	if [ "$(echo "$log" | grep -c "^RESULT $step PASS")" -ge "$need" ] &&
	   ! echo "$log" | grep -q "^RESULT $step FAIL"; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	echo "$log" | sed -n "s/^RESULT $step [A-Z]* /    /p"
}

check 1 "test-and-set 锁保得住计数器" 1
check 2 "ticket 锁按到达顺序放行" 2
check 3 "MCS 锁保得住计数器" 1
check 4 "trylock 拿不到就立刻返回" 1
if [ "$last" -ge 5 ]; then
	echo "$log" | sed -n 's/^TABLE /    /p'
	if [ $bad = 0 ]; then
		echo "✓ 第 5 步：对照表（时间只供参考，不评分）"
	else
		echo "✗ 第 5 步：前面几步全部通过后，对照表才算数"
	fi
fi

rmmod locktest || { echo "✗ rmmod locktest failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
