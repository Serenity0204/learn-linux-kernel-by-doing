# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0

# check <step> <title> <function>: the function prints what went wrong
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

fail() { echo "    $*"; return 1; }
load() { insmod worker_drv.ko || fail "insmod worker_drv.ko 失败"; }
unload() { rmmod worker_drv || fail "rmmod worker_drv 失败"; }
# the pid of the thread; kernel threads have their name in /proc/PID/comm
worker_pid() {
	for f in /proc/[0-9]*/comm; do
		if [ "$(cat "$f" 2> /dev/null)" = lkd_worker ]; then
			p=${f%/comm}; echo "${p#/proc/}"
		fi
	done
}

step1() {
	pid=$(worker_pid)
	[ -n "$pid" ] || { fail "没有名叫 lkd_worker 的内核线程"; return; }
	sleep 1
	state=$(sed 's/.*) //' /proc/$pid/stat | cut -c1)
	[ "$state" != R ] || { fail "线程的状态是 R：没有事做时它应该睡着，不是空转"; return; }
	i=0
	while [ $i -lt 20 ]; do
		unload || return
		[ -z "$(worker_pid)" ] || { fail "rmmod 之后线程还在"; return; }
		load || return
		i=$((i + 1))
	done
}

step2() { ./user/worktest submit; }
step3() { ./user/worktest timeout; }

step4() {
	./user/worktest stop || return
	./user/worktest stress || return
	# unload with requests that nobody waits for, and with a stopped worker
	./user/worktest abandon || return
	start=$(date +%s)
	unload || return
	[ $(($(date +%s) - start)) -lt 20 ] || { fail "rmmod 等了整个任务做完：线程要能被 kthread_stop() 叫醒"; return; }
	[ -z "$(worker_pid)" ] || { fail "rmmod 之后线程还在"; return; }
	load
}

load || { echo "✗ insmod 失败"; exit 1; }
check 1 "内核线程：启动、睡眠、kthread_stop" step1
check 2 "每个请求一个 completion" step2
check 3 "超时、信号和请求的生命周期" step3
check 4 "停止和重新启动线程，卸载时还有请求" step4

# somebody may still sleep inside the module after a failed step: then rmmod would hang
[ $bad = 0 ] && [ -d /sys/module/worker_drv ] && { rmmod worker_drv || bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ 内核日志里有警告或 oops，用 dmesg 查看"
	bad=1
fi
exit $bad
