# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
R=/sys/kernel/debug/compare/report
M=/sys/kernel/debug/minislab

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if "$@" > /tmp/out 2>&1; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	cat /tmp/out
}

# line <first words>: that line of the report
line() { grep "^$1 " /tmp/report; }

step1() {
	v=$(line "reversed" | cut -d' ' -f2-)
	[ "$v" = "phys_ok 1 runs 8" ] ||
		fail "8 pages mapped in reverse order: expected \"phys_ok 1 runs 8\", got \"$v\"" || return 1
	echo "    8 pages mapped in reverse order: 8 runs, every address right"
}

step2() {
	for how in kmalloc:"128 8192 32768 131072 max_KiB 4096" \
		   vmalloc:"4096 8192 20480 102400 max_KiB 32768" \
		   alloc_pages:"4096 8192 32768 131072 max_KiB 4096"; do
		name=${how%%:*}; want=${how#*:}
		got=$(line "real $name" | cut -d' ' -f3-)
		[ "$got" = "$want" ] || fail "$name, sizes for 100 5000 20000 100000 and largest: expected \"$want\", got \"$got\"" || return 1
	done
	for how in kmalloc alloc_pages; do
		v=$(line "runs $how" | awk '{ print $3 }')
		[ "$v" = 1 ] || fail "$how of 64 KiB: expected 1 physical run, got $v" || return 1
	done
	v=$(line "ns 4096" | awk '{ print ($6 > $4 && $4 > 0) }')
	[ "$v" = 1 ] || fail "4 KiB: vmalloc should cost more than kmalloc: $(line "ns 4096")" || return 1
	sed 's/^/    /' /tmp/report
}

# run_step <step>: the harness in the module does the work
run_step() {
	echo $1 > $M/run || fail "the harness crashed, see dmesg" || return 1
	r=$(cat $M/result)
	case $r in
	ok*) [ "$r" = ok ] || echo "    ${r#ok }" ;;
	*) fail "$r" ;;
	esac
}

dmesg -n 1
insmod compare.ko || { echo "✗ insmod compare.ko failed"; exit 1; }
insmod minislab.ko || { echo "✗ insmod minislab.ko failed"; exit 1; }
cat $R > /tmp/report

check 1 "任何内核地址背后的物理地址" step1
check 2 "三种分配：实际占多少、最大多少、花多久" step2
check 3 "一页里的对象：空闲链表放在对象内部" run_step 3
check 4 "多个 slab：partial 链表，空页还回去" run_step 4
check 5 "多个线程同时用：加锁" run_step 5
check 6 "每 CPU 快速路径：大多数时候不碰锁" run_step 6

{ rmmod minislab && rmmod compare; } || { echo "✗ rmmod failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	dmesg | grep -E -m3 -A3 "BUG:|WARNING:|Oops|Call trace"
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
