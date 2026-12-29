# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
dev=/sys/bus/platform/devices/a000000.lkd-panel
drv=/sys/bus/platform/drivers/lkdpanel
temp=/sys/bus/i2c/devices/0-0048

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

bound() { [ -e $drv/a000000.lkd-panel ]; }
# the line of GPIO 0 of the PL061 in debugfs
led_line() { grep ' gpio-.*|led ' /sys/kernel/debug/gpio; }

step1() {
	[ -d $dev ] || fail "no platform device $dev: is the node in board.dtsi?" || return 1
	bound || fail "lkdpanel did not bind to the node: compatible and of_match_table?" || return 1
	tr '\0' '\n' < lkdpanel.ko | grep -q '^alias=of:.*Clkd,panel$' ||
		fail "lkdpanel.ko has no alias for lkd,panel (MODULE_DEVICE_TABLE)"
}

step2() {
	v=$(cat $dev/magic) || fail "cannot read magic" || return 1
	[ "$v" = 0x74726976 ] || fail "magic: expected 0x74726976, got $v" || return 1
	grep -q 'lkd-panel' /proc/iomem || fail "the registers are not reserved: see /proc/iomem"
}

step3() {
	v=$(cat $dev/label)
	[ "$v" = front ] || fail "label: expected front, got '$v'" || return 1
	v=$(cat $dev/period_ms)
	[ "$v" = 250 ] || fail "period_ms: expected 250, got $v"
}

step4() {
	l=$(led_line)
	echo "$l" | grep -q 'out hi *ACTIVE LOW' ||
		fail "the LED line should be an output, off (high, active low): '$l'" || return 1
	echo 1 > $dev/led || fail "writing led failed" || return 1
	l=$(led_line)
	echo "$l" | grep -q 'out lo' || fail "LED on: the line should be low: '$l'" || return 1
	echo 0 > $dev/led || return 1
	l=$(led_line)
	echo "$l" | grep -q 'out hi' || fail "LED off: the line should be high: '$l'"
}

step5() {
	[ -d $temp ] || fail "no I2C device $temp: is the sensor node in board.dtsi?" || return 1
	[ -e $temp/driver ] || fail "lkdtemp is not bound to the sensor" || return 1
	v=$(cat $temp/temp_mc) || fail "cannot read temp_mc" || return 1
	[ "$v" = 23500 ] || fail "temp_mc: expected 23500, got $v"
}

step6() {
	# load the panel before the sensor's driver
	rmmod lkdpanel lkdtemp || fail "rmmod failed" || return 1
	insmod lkdpanel.ko || return 1
	! bound || fail "the panel bound although the sensor has no driver" || return 1
	grep -q a000000.lkd-panel /sys/kernel/debug/devices_deferred ||
		fail "the panel is not in devices_deferred" || return 1
	insmod lkdtemp.ko || return 1
	n=0
	while ! bound; do
		n=$((n + 1)); [ $n -lt 50 ] || { fail "the panel was not probed again"; return 1; }
		sleep 0.1
	done
	v=$(cat $dev/sensor_mc) || fail "cannot read sensor_mc" || return 1
	[ "$v" = 23500 ] || fail "sensor_mc: expected 23500, got $v" || return 1
	rmmod lkdtemp || fail "rmmod lkdtemp failed" || return 1
	! bound || fail "the sensor's driver is gone and the panel is still bound" || return 1
	# the panel was unbound, not deferred: it has to be bound again by hand
	insmod lkdtemp.ko || return 1
	echo a000000.lkd-panel > $drv/bind || fail "binding the panel again failed" || return 1
	bound || fail "the panel did not come back"
}

for m in fakei2c lkdtemp lkdpanel; do
	insmod $m.ko || { echo "✗ insmod $m.ko failed"; exit 1; }
done

check 1 "设备树节点与 compatible：probe 被调用" step1
check 2 "资源：映射寄存器" step2
check 3 "从设备树读属性" step3
check 4 "用 gpiod 控制 LED" step4
check 5 "I2C 传感器的驱动" step5
check 6 "probe 延后：等传感器就绪" step6

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
