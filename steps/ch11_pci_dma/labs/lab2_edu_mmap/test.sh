# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
pci=/sys/bus/pci/devices/0000:00:05.0
sys=/sys/class/misc/edumap0/device
t=./user/maptest

fail() { echo "    $*"; return 1; }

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

memory_type() {	# memory_type <regs|buf> <allowed indexes in MAIR_EL1>
	v=$(sed -n "s/^$1 //p" $sys/maps)
	case " $2 " in
	*" $v "*) ;;
	*) fail "$1: expected memory type index $2, the mapping has ${v:-none}" ;;
	esac
}

step1() {
	[ -c /dev/edumap0 ] || fail "/dev/edumap0 is missing" || return 1
	timeout 30 $t regs || return 1
	memory_type regs "3 4"	# Device-nGnRnE or Device-nGnRE
}

step2() {
	timeout 60 $t buf || return 1
	memory_type buf 0	# MT_NORMAL: cached, this machine is coherent
}

step3() {
	line=$(grep -w edumap /proc/interrupts)
	[ -n "$line" ] || fail "no handler: /proc/interrupts has no line for edumap" || return 1
	echo "$line" | grep -q MSI || fail "not an MSI: $line" || return 1
	timeout 60 $t irq
}

step4() { timeout 60 $t async; }

step5() {
	timeout 60 $t teardown || return 1
	! grep -qw edumap /proc/interrupts || fail "a handler is still registered after unbind" || return 1
	echo 0000:00:05.0 > /sys/bus/pci/drivers/edumap/bind || fail "binding again failed" || return 1
	timeout 60 $t buf || fail "the buffer test fails after binding again" || return 1
	timeout 60 $t irq || fail "the interrupt test fails after binding again" || return 1
	rmmod edumap || fail "rmmod failed"
}

insmod edumap.ko || { echo "✗ insmod edumap.ko failed"; exit 1; }

check 1 "只读映射寄存器页" step1
[ "$last" -ge 2 ] && [ $bad = 0 ] &&
	echo "  （第 2 步开始。如果虚拟机停在这里，说明超界的范围发给了卡）"
check 2 "映射 DMA 缓冲区，数据经卡往返" step2
check 3 "MSI：睡到完成中断到来" step3
check 4 "提交后不等：poll 和 read" step4
check 5 "映射着、传输着的时候 unbind" step5

if dmesg | grep -Eq 'DMA-API: (edumap|pci)|BUG:|WARNING:|Oops|Call trace|nobody cared'; then
	echo "✗ the kernel log has a warning or an oops:"
	dmesg | grep -E -m5 'DMA-API: (edumap|pci)|BUG:|WARNING:|Oops|nobody cared'
	bad=1
fi
exit $bad
