# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

# run <command>: its "name=value" lines go to /tmp/out
run() { "$@" > /tmp/out || fail "$* failed"; }
val() { sed -n "s/^$1=//p" /tmp/out; }

# expect <name> <value>
expect() {
	v=$(val $1)
	[ "$v" = "$2" ] || fail "$1: expected $2, got '$v'"
}
# between <name> <low> <high>
between() {
	v=$(val $1)
	[ -n "$v" ] && [ "$v" -ge $2 ] && [ "$v" -le $3 ] ||
		fail "$1: expected $2..$3, got '$v'"
}

step1() {
	run ./user/faults anon || return 1
	between read_min 256 260 && between write_min 256 260 &&
		between again_min 0 2 && expect read_maj 0
}

step2() {
	run ./user/faults zero || return 1
	expect untouched_pfn 0 || return 1
	expect read_distinct 1 || return 1
	[ "$(val zero_pfn)" != 0 ] || fail "zero_pfn is 0: pfn_of() finds no page" || return 1
	expect other_mapping_pfn "$(val zero_pfn)" || return 1
	expect write_distinct 64 || return 1
	expect still_zero_pfn "$(val zero_pfn)"
}

step3() {
	run ./user/faults major /mnt/major.bin || return 1
	rm -f /mnt/major.bin
	between cold_maj 1 64 && expect warm_maj 0 && between warm_min 4 6 || return 1
	echo 4096 > /sys/kernel/debug/fault_around_bytes
	run ./user/faults file /tmp/f
	r=$?
	echo 65536 > /sys/kernel/debug/fault_around_bytes
	[ $r = 0 ] || return 1
	between read_min 64 68 || return 1
	run ./user/faults file /tmp/f || return 1
	between read_min 4 6 && expect private_read_same 1 &&
		expect private_write_same 0 && expect file_after_private A &&
		expect shared_write_same 1 && expect file_after_shared S &&
		expect private_still P
}

step4() {
	run ./user/faults fork || return 1
	before=$(val before_pfn)
	[ -n "$before" ] && [ "$before" != 0 ] || fail "no before_pfn" || return 1
	expect child_start_pfn $before || return 1
	new=$(val parent_wrote_pfn)
	[ -n "$new" ] && [ "$new" != "$before" ] ||
		fail "parent_wrote_pfn: expected a new page, got '$new'" || return 1
	expect child_later_pfn $before && expect child_later_data a &&
		expect child_wrote_pfn $before && expect child_wrote_data c &&
		between parent_write_min 1 3 && between child_write_min 1 3
}

step5() {
	run timeout 60 sh trace.sh ./user/faults work /tmp/w || return 1
	between do_anonymous_page 24 27 && between do_wp_page 16 18 &&
		between do_fault 4 7
}

check 1 "匿名内存：读、写、再写各缺页几次" step1
check 2 "pagemap：读出来的是同一张零页" step2
check 3 "文件映射：major、fault-around、私有与共享" step3
check 4 "fork 之后第一次写：页号变了谁的" step4
check 5 "用 kprobe 事件看是哪个函数处理的" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
