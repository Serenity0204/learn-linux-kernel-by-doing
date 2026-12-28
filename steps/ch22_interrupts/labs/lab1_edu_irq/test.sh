# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
drv=/sys/bus/pci/drivers/edufact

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

card() { echo /sys/class/misc/edu$1/device; }	# sysfs directory of the card
irqs() { cat $(card $1)/irqs; }

step1() {
	for i in 0 1; do
		[ -c /dev/edu$i ] || fail "/dev/edu$i is missing" || return 1
		v=$(cat $(card $i)/ident)
		[ "$v" = 0x010000ed ] || fail "edu$i ident: expected 0x010000ed, got $v" || return 1
		v=$(cat $(card $i)/liveness)
		[ "$v" = 1 ] || fail "edu$i liveness: expected 1, got $v" || return 1
	done
}

step2() {
	grep -qw edu0 /proc/interrupts || fail "no handler: /proc/interrupts has no line for edu0" || return 1
	a=$(irqs 0); b=$(irqs 1)
	for n in 1 2 3; do
		echo 0x100 > $(card 0)/raise
		sleep 0.2
		if dmesg | grep -q 'interrupt storm'; then
			fail "interrupt storm: the handler does not acknowledge the card"; return 1
		fi
		v=$(( $(irqs 0) - a ))
		[ $v = $n ] || fail "after $n interrupts on edu0: expected $n calls, got $v" || return 1
	done
	v=$(( $(irqs 1) - b ))
	[ $v = 0 ] || fail "edu1 counted $v interrupts that belong to edu0"
}

step3() {
	a=$(irqs 0)
	timeout 40 ./user/edutest wait || return 1
	v=$(( $(irqs 0) - a ))
	[ $v = 3 ] || fail "3 computations on edu0: expected 3 interrupts, got $v"
}

step4() {
	for i in 0 1; do
		line=$(grep -w edu$i /proc/interrupts)
		echo "$line" | grep -q MSI || fail "edu$i does not use an MSI: $line" || return 1
	done
}

step5() { timeout 60 ./user/edutest parallel; }

step6() {
	timeout 60 ./user/edutest unbind || return 1
	dmesg | grep -q 'interrupt storm' && { fail "interrupt storm after rebinding"; return 1; }
	rmmod edufact || fail "rmmod failed" || return 1
	! grep -qw -e edu0 -e edu1 /proc/interrupts || fail "a handler is still registered after rmmod"
}

insmod edufact.ko || { echo "✗ insmod edufact.ko failed"; exit 1; }

check 1 "认出两张卡：ident 与 liveness" step1
check 2 "处理中断：应答，只认自己的卡" step2
check 3 "read 睡到完成中断到来" step3
check 4 "改用 MSI" step4
check 5 "两张卡、同一张卡上的多个使用者" step5
check 6 "有人在睡时 unbind" step6

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|nobody cared'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
