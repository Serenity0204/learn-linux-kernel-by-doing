# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
bus=/sys/bus/lkd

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

# wait up to 10 s for a command to succeed (a debug kernel releases late)
until_ok() {
	n=0
	while ! "$@"; do
		n=$((n + 1)); [ $n -lt 100 ] || return 1
		sleep 0.1
	done
}
released_is() { [ "$(cat $bus/released)" = "$1" ]; }
driver_of() { basename "$(readlink $bus/devices/$1/driver 2>/dev/null)" 2>/dev/null; }
add() { echo "$1 $2" > $bus/add_device || fail "add_device '$1 $2' failed"; }
del() { echo "$1" > $bus/del_device || fail "del_device $1 failed"; }

step1() {
	[ -d $bus ] || fail "$bus is missing: is the bus registered?" || return 1
	add dev0 echo || return 1
	[ -d $bus/devices/dev0 ] || fail "$bus/devices/dev0 is missing" || return 1
	if (echo "dev0 echo" > $bus/add_device) 2>/dev/null; then
		fail "a second dev0 was accepted"; return 1
	fi
	if (echo ghost > $bus/del_device) 2>/dev/null; then
		fail "deleting a device that does not exist succeeded"; return 1
	fi
	del dev0 || return 1
	[ ! -e $bus/devices/dev0 ] || fail "dev0 is still there after del_device" || return 1
	until_ok released_is 1 ||
		fail "released: expected 1, got $(cat $bus/released)"
}

step2() {
	add dev0 echo || return 1		# device first, driver later
	insmod lkdecho.ko || fail "insmod lkdecho.ko failed" || return 1
	[ "$(driver_of dev0)" = lkdecho ] || fail "dev0 is not bound to lkdecho" || return 1
	add dev1 echo || return 1		# driver first, device later
	add dev2 other || return 1
	[ "$(driver_of dev1)" = lkdecho ] || fail "dev1 is not bound to lkdecho" || return 1
	[ -z "$(driver_of dev2)" ] || fail "dev2 (type other) is bound to $(driver_of dev2)" || return 1
	rmmod lkdecho || fail "rmmod lkdecho failed" || return 1
	dmesg | grep -q 'dev0: lkdecho: remove' || fail "remove was not called for dev0" || return 1
	insmod lkdecho.ko || return 1
	[ "$(driver_of dev0)" = lkdecho ] || fail "dev0 is not bound again after insmod"
}

step3() {
	[ "$(cat $bus/devices/dev2/type)" = other ] || fail "dev2/type: expected other" || return 1
	grep -qx 'MODALIAS=lkd:echo' $bus/devices/dev0/uevent ||
		fail "dev0/uevent lacks MODALIAS=lkd:echo: $(cat $bus/devices/dev0/uevent)" || return 1
	tr '\0' '\n' < lkdecho.ko | grep -qx 'alias=lkd:echo' || fail "lkdecho.ko has no alias lkd:echo"
}

step4() {
	insmod lkdgeneric.ko || fail "insmod lkdgeneric.ko failed" || return 1
	[ -z "$(driver_of dev2)" ] || fail "lkdgeneric took dev2 without being asked" || return 1
	[ -f $bus/devices/dev2/driver_override ] || fail "dev2 has no driver_override file" || return 1
	echo lkdgeneric > $bus/devices/dev2/driver_override || return 1
	echo dev2 > $bus/drivers_probe || fail "drivers_probe of dev2 failed" || return 1
	[ "$(driver_of dev2)" = lkdgeneric ] || fail "dev2 is not bound to lkdgeneric" || return 1
	# take dev0 away from its own driver
	echo dev0 > $bus/drivers/lkdecho/unbind || return 1
	echo lkdgeneric > $bus/devices/dev0/driver_override || return 1
	echo dev0 > $bus/drivers_probe || fail "drivers_probe of dev0 failed" || return 1
	[ "$(driver_of dev0)" = lkdgeneric ] ||
		fail "dev0: driver_override says lkdgeneric, bound to '$(driver_of dev0)'"
}

step5() {
	insmod lkdholder.ko name=dev1 || fail "insmod lkdholder.ko failed" || return 1
	before=$(cat $bus/released)
	del dev1 || return 1
	[ ! -e $bus/devices/dev1 ] || fail "dev1 is still on the bus" || return 1
	released_is $before || fail "dev1 was released while somebody held a reference" || return 1
	rmmod lkdholder || return 1
	until_ok released_is $((before + 1)) || fail "dev1 was not released after the last put" || return 1
	rmmod lkdgeneric lkdecho || fail "rmmod of the drivers failed" || return 1
	rmmod lkdbus || fail "rmmod lkdbus failed" || return 1
	for d in dev0 dev2; do
		dmesg | grep -q "lkdbus: release $d" ||
			fail "rmmod lkdbus left $d behind: no release in dmesg" || return 1
	done
	[ ! -e $bus ] || fail "$bus still exists after rmmod"
}

insmod lkdbus.ko || { echo "✗ insmod lkdbus.ko failed"; exit 1; }

check 1 "注册总线，用 sysfs 增删设备" step1
check 2 "match、probe、remove：设备与驱动相认" step2
check 3 "属性 type 与 uevent 的 MODALIAS" step3
check 4 "driver_override：指定驱动" step4
check 5 "引用计数与卸载总线" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
