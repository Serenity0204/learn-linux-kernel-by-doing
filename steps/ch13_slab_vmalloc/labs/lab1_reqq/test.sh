# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
C=/sys/kernel/slab/lkd_req
S=/sys/class/misc/reqq/stats
P=/sys/module/reqq/parameters/fail_alloc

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

stat() { awk -v k="$1" '$1 == k { print $2 }' $S; }

step1() {
	[ -d $C ] || fail "there is no cache named lkd_req in /sys/kernel/slab" || return 1
	want=$(stat object_size); got=$(cat $C/object_size)
	[ "$got" = "$want" ] || fail "lkd_req object_size: expected $want, got $got" || return 1
	[ -e $C/usersize ] ||
		fail "no $C/usersize: the kernel is older than this lab, run env/build-kernel.sh again" || return 1
	got=$(cat $C/usersize)
	[ "$got" = 128 ] ||
		fail "usercopy region (usersize): expected 128 bytes, data[] and nothing else, got $got" || return 1
	# 128 bytes fill data[] to the last one: a region at the wrong offset is an oops
	user/reqtest big ||
		fail "a 128-byte message did not go through: is useroffset where data[] starts?" || return 1
	user/reqtest roundtrip 200 || return 1
	user/reqtest put 50 || return 1
	n=$(awk '$1 == "lkd_req" { print $3 }' /proc/slabinfo)
	[ "${n:-0}" -ge 50 ] || fail "50 messages queued, but the lkd_req cache has only ${n:-0} objects" || return 1
	user/reqtest get 50 0 || return 1
	awk '$1 == "lkd_req" { print "    slabinfo: objsize " $4 ", " $5 " objects per slab of " $6 " page(s)" }' /proc/slabinfo
}

step2() {
	v=$(cat $C/ctor)
	[ -n "$v" ] || fail "$C/ctor is empty: the cache has no constructor" || return 1
	echo "    ctor: $v"
	v=$(cat $C/hwcache_align)
	[ "$v" = 1 ] || fail "hwcache_align: expected 1, got $v" || return 1
	# step 1 was counted too: reload to start at zero
	rmmod reqq && insmod reqq.ko || fail "cannot reload the module" || return 1
	user/reqtest roundtrip 1000 || return 1
	v=$(stat dirty)
	[ "$v" = 0 ] || fail "$v of 1000 objects were not in the constructed state: what does req_free() leave behind?" || return 1
	c=$(stat ctor_calls); a=$(stat allocs)
	[ "$c" -gt 0 ] || fail "the constructor was never counted in ctor_calls" || return 1
	# KASAN keeps freed objects aside, so there every allocation gets a new one
	if ! grep -q ' kasan_save_stack$' /proc/kallsyms; then
		[ "$c" -lt "$a" ] || fail "$a allocations, $c constructor calls: expected far fewer" || return 1
	fi
	echo "    $a allocations, $c constructor calls"
}

step3() {
	user/reqtest put 5 || return 1
	rmmod reqq || fail "rmmod failed" || return 1
	if dmesg | grep -q 'Slab cache still has objects'; then
		fail "kmem_cache_destroy: objects are still allocated (free the queue first)"; return 1
	fi
	[ ! -e $C ] || fail "lkd_req is still there after rmmod: the cache was not destroyed" || return 1
	insmod reqq.ko || fail "insmod after rmmod failed" || return 1
}

step4() {
	v=$(awk '$1 == "pool" { print $2 " of " $3 }' $S)
	[ "$v" = "4 of 4" ] || fail "pool: expected 4 of 4 elements after loading, got $v" || return 1
	echo 1 > $P
	v=$(user/reqtest fill)
	[ "$v" = "4 Resource temporarily unavailable" ] ||
		fail "non-blocking writes with fail_alloc=1: expected 4 to succeed, then EAGAIN; got \"$v\" (count, error)" || return 1
	echo "    cache allocations fail: 4 writes still work, the 5th gets EAGAIN"
	user/reqtest block || return 1
	echo "    a blocking 5th write waited for a read()"
	user/reqtest get 4 1 || return 1
	echo 0 > $P
	v=$(awk '$1 == "pool" { print $2 " of " $3 }' $S)
	[ "$v" = "4 of 4" ] || fail "pool: expected 4 of 4 elements when all is read, got $v" || return 1
}

dmesg -n 1
insmod reqq.ko || { echo "✗ insmod reqq.ko failed"; exit 1; }

check 1 "自己的 cache：消息进出，只有 data 能拷给用户" step1
check 2 "构造函数：只在新 slab 上运行，归还时保持原状" step2
check 3 "卸载时一个对象都不落下" step3
check 4 "mempool：分配失败时照样能收消息" step4

# reqtest may still sleep in the driver: do not let rmmod block the report
[ $bad = 0 ] && [ -d /sys/module/reqq ] && { rmmod reqq || { echo "✗ rmmod reqq failed"; bad=1; }; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	dmesg | grep -E -m3 -A3 "BUG:|WARNING:|Oops|Call trace"
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
