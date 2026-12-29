# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	out=$(./user/lazytest $step 2>&1)
	code=$?
	# step 4 also needs the page lock; lazy_unmap_page() says so in the log
	if [ $step = 4 ] && dmesg | grep -q 'lazybuf: unmap without the page lock'; then
		echo "✗ 第 $step 步：$title"
		echo "    撤 PTE 时没有拿页锁（lock_page）"
		bad=1
	elif [ $code = 0 ]; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		# 142: stopped by alarm(), usually a fault that repeats for ever
		[ $code = 142 ] && echo "    timeout: does the same fault repeat for ever?"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

insmod lazybuf.ko || { echo "✗ insmod lazybuf.ko failed"; exit 1; }

check 1 "碰到哪页，才分哪页"
check 2 "越界、超额：SIGBUS 与 EFAULT"
check 3 "page_mkwrite：记下被写过的页"
check 4 "收走脏页后重新写保护"

if ! rmmod lazybuf; then
	echo "✗ rmmod lazybuf failed"
	bad=1
fi
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|Bad page'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
