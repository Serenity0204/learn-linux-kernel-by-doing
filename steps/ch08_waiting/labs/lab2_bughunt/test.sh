# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	if out=$(./user/bugtest "$step" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

insmod buggy.ko || { echo "✗ insmod buggy.ko failed"; exit 1; }

check 1 "/dev/bug1：消息到了，读者照睡"
check 2 "/dev/bug2：有人在读，就写不进去"
check 3 "/dev/bug3：一条消息叫回两个读者"
check 4 "/dev/bug4：按了 Ctrl-C，程序以为读完了"
check 5 "/dev/bug5：信箱空了，poll 不知道"

rmmod buggy || { echo "✗ rmmod buggy failed (somebody is still stuck inside?)"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
