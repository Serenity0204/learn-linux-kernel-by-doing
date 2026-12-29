# Runs in the VM, in the build folder. $1 = the last step to test (default: 4).
# Each step loads the module once: insmod runs the test of that step.
last=${1:-4}
bad=0
kcsan=/sys/kernel/debug/kcsan
mount -t debugfs none /sys/kernel/debug 2>/dev/null
[ -e $kcsan ] && echo on > $kcsan

explain() {
	case "$1" in
	tx_window*) echo "只有 1 个空位，两个 CPU 同时发包都成功了（或空位数变错）" ;;
	tx_desc*) echo "没拿到空位的一方也往网卡写了描述符：先确保拿到空位，再碰硬件" ;;
	tx_complete*) echo "tx_complete() 之后空位数应该回到 1" ;;
	tx_stress*) echo "反复对发 2 万轮，有一轮不是「恰好一个成功」：检查和占用之间还有缝" ;;
	rx_cpu*) echo "另一个 CPU 在 rx_account() 中途记了一个包，这个包丢了" ;;
	rx_irq*) echo "中断在 rx_account() 中途记了一个包，这个包丢了" ;;
	rx_lock_irq_on*) echo "拿着锁时中断是开着的，而中断处理函数也调用 rx_account()：它会在锁上一直转" ;;
	rx_together*) echo "两个线程同时各记一个包，丢了一个" ;;
	rx_stress*) echo "两个线程加一个中断一起记，数目对不上" ;;
	tx_delay*|rx_delay*) echo "撑大缝的几项检查都过了，但代码里还留着很长的延时：删掉它再跑一次（全速对跑这次没做）" ;;
	ev_no_lock*) echo "hw_ack_event() 必须在持锁时调用" ;;
	ev_irq_on*) echo "你拿着锁时，本 CPU 的硬中断仍能进来；要是进来的是 ev_irq()，就死锁了" ;;
	ev_other_cpu*) echo "你持锁时，另一个 CPU 上的 ev_irq() 照样改了队列：关本 CPU 的中断挡不住别的 CPU" ;;
	ev_irqs_enabled*) echo "调用者本来关着中断，ev_read() 返回时却把它打开了" ;;
	ev_order*) echo "读出的事件不对" ;;
	cap_uaf*) echo "中断处理函数正在用缓冲区，capture_stop() 就把它释放了" ;;
	cap_null*) echo "缓冲区指针已经清掉了，定时器又触发了一次，往空指针里写" ;;
	cap_still_running*) echo "capture_stop() 返回以后，定时器还在触发" ;;
	cap_leak*) echo "缓冲区没有释放" ;;
	cap_start*|cap_no_irq*) echo "capture_start() 之后等不到中断" ;;
	*) echo "测试框架出错" ;;
	esac
}

step() {
	n=$1
	title=$2
	dmesg -c > /dev/null
	if ! insmod mininic.ko step=$n; then
		echo "✗ 第 $n 步：$title"
		echo "    insmod 失败"
		bad=1
		return
	fi
	dmesg -c > "step$n.log"
	rmmod mininic
	dmesg -c >> "step$n.log"
	result=$(sed -n "s/.*mininic: step $n: FAIL //p" "step$n.log" | head -n 1)
	# reports of lockdep, KASAN and KCSAN, if this kernel has them
	report=$(grep -E 'BUG: |WARNING: ' "step$n.log" | sed 's/^\[[^]]*\] //' | head -n 3)
	if [ -z "$result" ] && [ -z "$report" ] && grep -q "mininic: step $n: PASS" "step$n.log"; then
		echo "✓ 第 $n 步：$title"
		return
	fi
	echo "✗ 第 $n 步：$title"
	if [ -n "$result" ]; then
		echo "    $(explain "$result")"
		echo "    （$result）"
	fi
	[ -n "$report" ] && echo "$report" | sed 's/^/    内核报告：/'
	bad=1
}

[ "$last" -ge 1 ] && step 1 "发送环的空位"
[ "$last" -ge 2 ] && step 2 "接收统计"
[ "$last" -ge 3 ] && step 3 "事件队列"
[ "$last" -ge 4 ] && step 4 "停止抓包"
[ -e $kcsan ] && echo off > $kcsan
exit $bad
