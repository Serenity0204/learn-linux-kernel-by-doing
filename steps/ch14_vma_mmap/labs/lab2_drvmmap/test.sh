# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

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

insmod lkdring.ko || { echo "✗ insmod lkdring.ko failed"; exit 1; }

check 1 "把页映射给用户，支持偏移" timeout 60 ./user/ringtest map
check 2 "拒绝越界、私有、可执行和扩大" timeout 60 ./user/ringtest perm
check 3 "用 open/close 数清映射" timeout 60 ./user/ringtest count
check 4 "内核当生产者，不信任 tail" timeout 60 ./user/ringtest fill
check 5 "用户态消费 20 万条记录" timeout 240 ./user/ringtest consume

rmmod lkdring || { echo "✗ rmmod failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
