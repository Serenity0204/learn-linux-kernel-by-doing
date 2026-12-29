# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0

# Your own fifo: no kfifo in myfifo.c.
if grep -nE 'linux/kfifo\.h|KFIFO|(^|[^a-z_])(__)?kfifo_[a-z_]+ *\(' myfifo.c; then
	echo "✗ myfifo.c uses the kernel's kfifo"
	exit 1
fi

insmod ring.ko last="$last" || { echo "✗ insmod ring.ko failed"; exit 1; }

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0
	if dmesg | grep -q "myfifo: step $step ok"; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		dmesg | grep -o 'myfifo: FAIL.*' | head -3 | sed 's/^myfifo: FAIL/   /'
		bad=1
	fi
}

check 1 "下标运算：长度、剩余空间、回绕"
check 2 "分两段复制进出"
check 3 "获取与释放的顺序，两个线程传 2 MiB"
check 4 "和内核 kfifo 做 20000 次随机对照"

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
