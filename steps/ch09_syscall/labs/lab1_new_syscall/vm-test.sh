# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$(timeout 20 ./user/echotest "$step" 2>&1) && extra "$step"; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

extra() {
	[ "$1" = 1 ] || return 0
	[ -d /sys/kernel/tracing/events/syscalls/sys_enter_lkd_echo ] && return 0
	out="    no tracepoint syscalls:sys_enter_lkd_echo: was it defined with SYSCALL_DEFINE2(lkd_echo, ...)?"
	return 1
}

check 1 "系统调用 470 接上了"
check 2 "结构体的大小和 flags"
check 3 "复制进来、复制出去"
check 4 "扩展结构体，老程序照常工作"
# A memory error that did not change any result shows up here (debug kernel).
if dmesg | grep -E 'BUG:|WARNING:|Oops'; then
	echo "✗ 内核日志里有报错（完整内容用 dmesg 看）"
	bad=1
fi
exit $bad
