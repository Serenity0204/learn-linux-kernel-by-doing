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

insmod lkdpin.ko || { echo "✗ insmod lkdpin.ko failed"; exit 1; }

check 1 "算对页数，pin 了就 unpin" timeout 60 ./user/pintest count
check 2 "经 vmap 写进用户缓冲区" timeout 60 ./user/pintest write
check 3 "出错时干净地退回" timeout 60 ./user/pintest errors
step4() {
	timeout 60 ./user/pintest keep && timeout 60 ./user/pintest dirty
}
check 4 "长期持有：注册、写入、注销" step4
check 5 "记账：VmLck 和 RLIMIT_MEMLOCK" timeout 60 ./user/pintest limit

rmmod lkdpin || { echo "✗ rmmod failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
