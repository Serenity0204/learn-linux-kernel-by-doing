# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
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
major_of() { awk '$2 == "board" { print $1 }' /proc/devices; }
count_is() {
	got=$(cat /dev/boardctl)
	[ "$got" = "count $1" ] || fail "cat /dev/boardctl：应为 \"count $1\"，实际 \"$got\""
}
load() { insmod board_drv.ko || fail "insmod board_drv.ko 失败"; }
unload() { rmmod board_drv || fail "rmmod board_drv 失败"; }

step1() {
	major=$(major_of)
	[ -n "$major" ] || { fail "/proc/devices 里没有名为 board 的字符设备"; return; }
	for i in 0 1 2 3 4; do mknod /tmp/b$i c "$major" $i; done
	for i in 0 1 2 3; do
		./user/boardtest open /tmp/b$i || return 1
	done
	! ./user/boardtest open /tmp/b4 > /dev/null || { fail "次设备号 4 也能打开：cdev_add() 应该只登记 4 个"; return; }
	rm /tmp/b[0-4]
	unload || return
	[ -z "$(major_of)" ] || { fail "rmmod 之后 /proc/devices 里还有 board（忘了 unregister_chrdev_region）"; return; }
	load
}

step2() {
	major=$(major_of)
	for i in 0 1 2 3; do
		[ -c /dev/board$i ] || { fail "没有 /dev/board$i"; return; }
		got=$(cat /sys/class/board/board$i/dev)
		[ "$got" = "$major:$i" ] || { fail "board$i 的设备号应为 $major:$i，实际 $got"; return; }
	done
	[ ! -e /dev/board4 ] || { fail "多出了 /dev/board4"; return; }
	unload || return
	[ ! -e /dev/board0 ] && [ ! -e /sys/class/board ] || { fail "rmmod 之后设备节点或 /sys/class/board 还在"; return; }
	load
}

step3() {
	[ -c /dev/boardctl ] || { fail "没有 /dev/boardctl"; return; }
	[ "$((0x$(stat -c %t /dev/boardctl)))" = 10 ] || { fail "boardctl 应该是 misc 设备（主设备号 10）"; return; }
	count_is 0 || return
	echo hello > /dev/board0 && echo world > /dev/board2 || { fail "写 /dev/boardN 失败"; return; }
	count_is 2 || return
	echo clear > /dev/boardctl || { fail "echo clear > /dev/boardctl 失败"; return; }
	count_is 0 || return
	! (echo bogus > /dev/boardctl) 2> /dev/null || { fail "不认识的命令应该返回 EINVAL"; return; }
	./user/boardtest long || return
	echo clear > /dev/boardctl
	for i in 0 1 2 3; do
		(n=0; while [ $n -lt 250 ]; do echo w$i > /dev/board$i; n=$((n + 1)); done) &
	done
	wait
	count_is 1000 || { fail "4 个进程同时各写 250 条"; return; }
	! (echo more > /dev/board0) 2> /dev/null || { fail "第 1001 条应该失败（ENOSPC）"; return; }
	echo clear > /dev/boardctl
}

step4() {
	[ -e /proc/board ] || { fail "没有 /proc/board"; return; }
	[ -z "$(cat /proc/board)" ] || { fail "没有消息时 /proc/board 应该是空的"; return; }
	echo "apple pie" > /dev/board3
	echo banana > /dev/board1
	got=$(cat /proc/board | sed 's/^[0-9]* //')
	[ "$got" = "board3 apple pie
board1 banana" ] || { fail "/proc/board 内容不对："; cat /proc/board; return 1; }
	echo clear > /dev/boardctl
	n=0; while [ $n -lt 600 ]; do echo "line $n" > /dev/board0; n=$((n + 1)); done
	got=$(cat /proc/board | awk '{ print $4 }' | md5sum)
	want=$(seq 0 599 | md5sum)
	[ "$got" = "$want" ] || { fail "600 条消息（超过一页）读出来缺了、重了或乱了，实际 $(wc -l < /proc/board) 行"; return; }
	./user/boardtest proc
}

step5() {
	f=/sys/kernel/debug/board/records
	[ -e $f ] || { fail "没有 $f"; return; }
	echo clear > /dev/boardctl
	[ "$(cat $f)" = "id minor len text" ] || { fail "空链表时应只有表头一行 \"id minor len text\""; return; }
	echo banana > /dev/board1
	got=$(sed -n '2s/^[0-9]* //p' $f)
	[ "$got" = "1 6 banana" ] || { fail "第二行应为 \"<id> 1 6 banana\"："; cat $f; return 1; }
	./user/boardtest debugfs && ./user/boardtest stress || return
	unload || return
	[ ! -e /proc/board ] && [ ! -e /sys/kernel/debug/board ] && [ ! -e /dev/boardctl ] ||
		{ fail "rmmod 之后 /proc、debugfs 或 /dev 里还有东西"; return; }
	load && echo again > /dev/board0 && unload
}

mount -t debugfs none /sys/kernel/debug 2> /dev/null
load || { echo "✗ insmod 失败"; exit 1; }
check 1 "cdev：申请号码，登记 4 个次设备号" step1
check 2 "class 和 device：节点自动出现" step2
check 3 "消息链表、锁和 misc 控制设备" step3
check 4 "/proc/board：seq_file 迭代器" step4
check 5 "debugfs：带表头的迭代器，并发读写" step5

# a module with a stuck process inside cannot be removed, do not wait for it
[ $bad = 0 ] && [ -d /sys/module/board_drv ] && { rmmod board_drv || bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ 内核日志里有警告或 oops，用 dmesg 查看"
	bad=1
fi
exit $bad
