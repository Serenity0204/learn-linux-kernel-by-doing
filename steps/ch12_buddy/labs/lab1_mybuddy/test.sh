# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
D=/sys/kernel/debug/buddylab

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	dmesg -c > /dev/null
	if "$@" > /tmp/out 2>&1; then
		echo "✓ 第 $step 步：$title"
		cat /tmp/out
	else
		echo "✗ 第 $step 步：$title"
		cat /tmp/out
		dmesg | grep -E -m5 'buddylab:|BUG|WARNING:|corruption|Unable to handle' | sed 's/^.*\] /    /'
		bad=1
	fi
}

run() {	# run <check number of the harness>
	echo $1 > $D/test 2>/dev/null
}

stress() {
	run 5 || return 1
	dmesg | grep 'buddylab: .*threads' | sed 's/^.*buddylab: /    /'
}

cmd() {
	echo "$*" > $D/cmd 2>/dev/null
}

expect() {	# expect "<operation>" "<state after it, lines joined by ;>"
	cmd $1 || { echo "    \"$1\" failed"; return 1; }
	got=$(cat $D/state | tr '\n' ';')
	[ "$got" = "$2" ] && { printf '    %-10s %s\n' "$1" "$got"; return 0; }
	echo "    after \"$1\""
	echo "    expected: $2"
	echo "    got:      $got"
	return 1
}

hand() {
	expect "reset 4"  "counts: 0 0 0 0 1;order 4: 0;" &&
	expect "alloc 0"  "counts: 1 1 1 1 0;order 0: 1;order 1: 2;order 2: 4;order 3: 8;" &&
	expect "alloc 1"  "counts: 1 0 1 1 0;order 0: 1;order 2: 4;order 3: 8;" &&
	expect "alloc 0"  "counts: 0 0 1 1 0;order 2: 4;order 3: 8;" &&
	expect "free 2 1" "counts: 0 1 1 1 0;order 1: 2;order 2: 4;order 3: 8;" &&
	expect "free 0 0" "counts: 1 1 1 1 0;order 0: 0;order 1: 2;order 2: 4;order 3: 8;" &&
	expect "free 1 0" "counts: 0 0 0 0 1;order 4: 0;"
}

mount | grep -q debugfs || mount -t debugfs none /sys/kernel/debug
dmesg -n 1
insmod buddylab.ko || { echo "✗ insmod buddylab.ko failed"; exit 1; }

check 1 "初始状态：整个区域是一个空闲块" run 1
check 2 "分配：从大块上劈下来" run 2
check 3 "释放：和伙伴合并，直到合回一整块" run 3
check 4 "错误：耗尽、重复释放、阶数和对齐不对" run 4
check 5 "并发：4 个线程随机分配和释放" stress
check 6 "buddyinfo 式的状态，和手算对照" hand

rmmod buddylab || { echo "✗ rmmod buddylab failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	dmesg | grep -E -m3 -A3 "BUG:|WARNING:|Oops|Call trace"
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
