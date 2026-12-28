# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0

check() {
	step=$1; name=$2; title=$3
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$(./user/pipetest "$name" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

insmod pipe_drv.ko || { echo "✗ insmod pipe_drv.ko failed"; exit 1; }
[ -c /dev/pipe0 ] && [ -c /dev/pipe1 ] || { echo "✗ /dev/pipe0 or /dev/pipe1 is missing"; exit 1; }

check 1 nonblock "O_NONBLOCK：空和满都返回 EAGAIN"
check 2 read "阻塞的 read：睡下、被唤醒、两个读者"
check 3 write "阻塞的 write：4 个写者 4 个读者"
check 4 signal "信号打断睡眠：EINTR、重启、SIGKILL"
check 5 poll "poll 与 epoll"
check 6 async "异步通知：SIGIO"

rmmod pipe_drv || { echo "✗ rmmod pipe_drv failed (somebody is still stuck inside?)"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
