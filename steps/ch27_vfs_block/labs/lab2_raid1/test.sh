# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
B=./user/blk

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

set_fail() { echo $2 > /sys/block/lkdrd$1/fail; }
load_mirror() { insmod lkdm.ko || { fail "insmod lkdm.ko failed"; return 1; }; }
unload_mirror() { rmmod lkdm 2> /dev/null; }

step1() {
	for i in 0 1; do
		[ -b /dev/lkdrd$i ] || fail "/dev/lkdrd$i is missing" || return 1
		v=$(cat /sys/block/lkdrd$i/size)
		[ "$v" = 32768 ] || fail "lkdrd$i: expected 32768 sectors (16 MiB), got $v" || return 1
	done
}

step2() {
	# one page, several pages, an odd offset, the very end of the disk
	for args in "0 4 1" "1000 256 2" "7 3 3" "16380 4 4"; do
		set -- $args
		$B write /dev/lkdrd0 $1 $2 $3 || return 1
		$B check /dev/lkdrd0 $1 $2 $3 || { fail "written at $1 KiB, $2 KiB long: read back differs"; return 1; }
	done
	# neighbours must not be overwritten
	$B check /dev/lkdrd0 1000 256 2 || fail "a later write destroyed earlier data" || return 1
	set_fail 0 1
	if $B check /dev/lkdrd0 0 4 1 2> /dev/null; then
		set_fail 0 0; fail "fail=1: the read should have returned an error"; return 1
	fi
	set_fail 0 0
}

step3() {
	load_mirror || return 1
	[ -b /dev/lkdm0 ] || fail "/dev/lkdm0 is missing" || return 1
	$B write /dev/lkdm0 64 512 5 || return 1
	$B check /dev/lkdrd0 64 512 5 || fail "leg 0 does not have the data" || return 1
	$B check /dev/lkdrd1 64 512 5 || fail "leg 1 does not have the data" || return 1
	# one leg fails: the write still succeeds, on the other
	set_fail 0 1
	$B write /dev/lkdm0 2048 64 6 || fail "one leg is dead: the write should still succeed" || return 1
	set_fail 0 0
	$B check /dev/lkdrd1 2048 64 6 || fail "leg 1 does not have the data" || return 1
	unload_mirror || fail "rmmod lkdm failed" || return 1
}

step4() {
	load_mirror || return 1
	$B write /dev/lkdm0 0 1024 7 || return 1
	set_fail 0 1
	$B check /dev/lkdm0 0 1024 7 || fail "leg 0 is dead: the read should come from leg 1" || return 1
	set_fail 0 0
	# leg 0 is not used again: it missed this write and must not serve it
	$B write /dev/lkdm0 0 64 8 || return 1
	$B check /dev/lkdm0 0 64 8 || fail "stale data: a failed leg must stay out of the mirror" || return 1
	set_fail 1 1
	if $B check /dev/lkdm0 0 4 8 2> /dev/null; then
		fail "both legs are gone: the read should return an error"; return 1
	fi
	if $B write /dev/lkdm0 0 4 9 2> /dev/null; then
		fail "both legs are gone: the write should return an error"; return 1
	fi
	set_fail 1 0
	unload_mirror || fail "rmmod lkdm failed" || return 1
	rmmod lkdrd || fail "rmmod lkdrd failed" || return 1
}

insmod lkdrd.ko || { echo "✗ insmod lkdrd.ko failed"; exit 1; }

check 1 "两块 RAM disk 出现，大小正确" step1
check 2 "queue_rq：读写数据" step2
check 3 "镜像：写到两条腿" step3
check 4 "镜像：读，坏一条腿时换另一条" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
