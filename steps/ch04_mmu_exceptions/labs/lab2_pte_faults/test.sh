# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$(timeout 60 ./user/faultlab "$step" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

insmod ptread.ko || { echo "✗ insmod 失败"; exit 1; }
check 1 "读出 PTE 的每一位"
check 2 "预测 mprotect、写、fork 之后的 PTE"
check 3 "解开 ESR"
check 4 "在信号处理函数里拿到 ESR 和 FAR"
check 5 "按要求造出六种异常"
rmmod ptread || bad=1
exit $bad
