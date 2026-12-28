# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
dev=/dev/fifo0
sys=/sys/class/misc/fifo0

pass() { echo "✓ 第 $1 步：$2"; }
fail() { echo "✗ 第 $1 步：$2"; bad=1; }

# check <step> <title> <command...>: the command prints what went wrong
check() {
	step=$1; title=$2; shift 2
	if out=$("$@" 2>&1); then
		pass "$step" "$title"
		[ -z "$out" ] || echo "$out"
	else
		fail "$step" "$title"
		echo "$out"
	fi
}

step1() {
	[ -c $dev ] || { echo "    expected the character device $dev, it does not exist"; return 1; }
	major=$((0x$(stat -c %t $dev)))
	[ $major = 10 ] || { echo "    expected major 10 (misc), got $major"; return 1; }

	dmesg -c > /dev/null
	exec 3<>$dev 4<>$dev
	exec 3>&- 4>&-
	log=$(dmesg)
	echo "$log" | grep -q 'opened, users=2' ||
		{ echo '    after two opens: expected a log line "opened, users=2"'; return 1; }
	echo "$log" | grep -q 'closed, users=0' ||
		{ echo '    after closing both: expected a log line "closed, users=0"'; return 1; }

	rmmod fifo_drv || { echo "    rmmod failed"; return 1; }
	[ ! -e $dev ] || { echo "    after rmmod, $dev still exists"; return 1; }
	insmod fifo_drv.ko || { echo "    loading the module again failed"; return 1; }
	[ -c $dev ] || { echo "    after loading again, $dev does not exist"; return 1; }
}

step6() {
	[ -r $sys/len ] && [ -r $sys/capacity ] ||
		{ echo "    expected $sys/len and $sys/capacity"; return 1; }
	for f in len capacity; do
		mode=$(stat -c %a $sys/$f)
		[ "$mode" = 444 ] || { echo "    $f: expected mode 444, got $mode"; return 1; }
	done
	v=$(cat $sys/capacity)
	[ "$v" = 64 ] || { echo "    capacity: expected 64, got $v"; return 1; }
	cat $dev > /dev/null
	v=$(cat $sys/len)
	[ "$v" = 0 ] || { echo "    len of an empty FIFO: expected 0, got $v"; return 1; }
	printf hello > $dev
	v=$(cat $sys/len)
	[ "$v" = 5 ] || { echo "    len after writing 5 bytes: expected 5, got $v"; return 1; }
	v=$(cat $dev)
	[ "$v" = hello ] || { echo "    cat $dev: expected hello, got '$v'"; return 1; }
	v=$(cat $sys/len)
	[ "$v" = 0 ] || { echo "    len after reading: expected 0, got $v"; return 1; }
}

insmod fifo_drv.ko || { echo "✗ insmod fifo_drv.ko failed"; exit 1; }

check 1 "设备节点、open/release、卸载再加载" step1
# without the node nothing else can be tested (and a shell redirection would create a file)
[ -c $dev ] || { echo "  （没有 $dev，后面的步骤无法测试）"; exit 1; }
[ $last -ge 2 ] && check 2 "read/write、短读短写、EOF、EFAULT、ENOSPC" ./user/fifotest basic
[ $last -ge 3 ] && check 3 "先进先出、绕回缓冲区开头、读过就消失" ./user/fifotest fifo
[ $last -ge 4 ] && check 4 "多个读者和写者同时操作" ./user/fifotest stress
[ $last -ge 5 ] && check 5 "ioctl：取长度、清空、ENOTTY" ./user/fifotest ioctl
[ $last -ge 6 ] && check 6 "sysfs：len 与 capacity" step6

rmmod fifo_drv || { echo "✗ rmmod fifo_drv failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
