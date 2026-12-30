# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
D=/sys/kernel/debug/fraglab
eater=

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

cmd() { echo $1 > $D/cmd; }
free_pages() { awk '$1 == "nr_free_pages" { print $2 }' /proc/vmstat; }
# order-4 chunks in the free lists, from /proc/buddyinfo
chunks() { awk '{ w = 1; for (i = 9; i <= NF; i++) { n += $i * w; w *= 2 } } END { print n + 0 }' /proc/buddyinfo; }
# how much of the free memory is in blocks of 16 pages or more, in percent
share() { echo $(( $(chunks) * 16 * 100 / $(free_pages) )); }
mib() { echo $(( $(free_pages) / 256 )); }

# "node zone min low high" of every populated zone, from /proc/zoneinfo
zoneinfo_marks() {
	awk '/^Node/ { node = $2 + 0; zone = $4 }
	     $1 == "min" { min = $2 } $1 == "low" { low = $2 } $1 == "high" { high = $2 }
	     $1 == "managed" && $2 > 0 { print node, zone, min, low, high }' /proc/zoneinfo
}

step1() {
	got=$(awk '{ print $2, $4, $6, $8, $10 }' $D/report)
	want=$(zoneinfo_marks)
	[ "$got" = "$want" ] || fail "watermarks: expected (node zone min low high) \"$want\", got \"$got\"" || return 1
	for i in 1 2 3 4 5; do	# the free lists move: allow a few tries
		a=$(chunks)
		b=$(awk '{ n += $12 } END { print n + 0 }' $D/report)
		[ "$a" = "$b" ] && break
		sleep 0.2
	done
	[ "$a" = "$b" ] || fail "order-4 chunks: /proc/buddyinfo gives $a, your report says $b" || return 1
	sed 's/^/    /' $D/report
}

step2() {
	before=$(share)
	cmd fragment
	f=$(mib); s=$(share)
	echo "    free memory in blocks of 16 pages or more: $before% before, $s% after"
	echo "    free: $f MiB"
	[ "$f" -ge 30 ] || fail "expected at least 30 MiB free, got $f MiB" || return 1
	[ "$s" -le 25 ] || fail "not fragmented: $s% of the free memory is still in large blocks" || return 1
	grep . /proc/buddyinfo | sed 's/^/    /'
	grep . /sys/kernel/debug/extfrag/extfrag_index | sed 's/^/    /'
}

step3() {
	cmd buffer
	r=$(cat $D/result)
	[ "$r" = vmalloc ] || fail "4 MiB while fragmented: expected \"vmalloc\", got \"$r\"" || return 1
	! dmesg | grep -q 'page allocation failure' || fail "the kernel printed an allocation failure" || return 1
	echo "    4 MiB while fragmented: $r"
	cmd release
	cmd buffer
	r=$(cat $D/result)
	[ "$r" = pages ] || fail "4 MiB after releasing: expected \"pages\", got \"$r\"" || return 1
	echo "    4 MiB after releasing:  $r"
}

compact() {
	echo 1 > /proc/sys/vm/compact_memory
	sleep 0.5
}

step4() {
	# movable: memory of a process
	size=$(( $(mib) - 24 ))
	user/eat $size > /tmp/eat &
	eater=$!
	# up to two minutes: under KASAN eat needs more than 20 s
	for i in $(seq 600); do
		grep -q ready /tmp/eat && break
		sleep 0.2
	done
	grep -q ready /tmp/eat || fail "eat did not get ready" || return 1
	a=$(share); compact; b=$(share)
	echo "    user pages:   $a% in large blocks, after compaction $b%   ($(mib) MiB free)"
	kill $eater; wait $eater 2>/dev/null; eater=
	[ "$a" -le 60 ] || fail "eat did not fragment memory ($a%): did it give pages back?" || return 1
	[ "$b" -ge 75 ] || fail "compaction should repair memory made of user pages, got $b%" || return 1
	# unmovable: pages the module owns
	cmd fragment
	a=$(share); compact; b=$(share)
	echo "    kernel pages: $a% in large blocks, after compaction $b%   ($(mib) MiB free)"
	cmd release
	[ "$a" -le 25 ] || fail "the module did not fragment memory ($a%)" || return 1
	[ "$b" -le 35 ] || fail "compaction moved unmovable pages?! $b%"
}

step5() {
	cmd atomic
	if dmesg | grep -q 'sleeping function called from invalid context'; then
		dmesg | grep -E -m3 'sleeping function|in_atomic|atomic_fn' | sed 's/^.*\] /    /'
		return 1
	fi
	r=$(cat $D/result)
	[ "$r" = "atomic ok" ] || fail "expected \"atomic ok\", got \"$r\""
}

mount | grep -q debugfs || mount -t debugfs none /sys/kernel/debug
dmesg -n 1
# no background compaction while we measure
echo 0 > /proc/sys/vm/compaction_proactiveness
insmod fraglab.ko || { echo "✗ insmod fraglab.ko failed"; exit 1; }

check 1 "读出水位和高阶空闲块" step1
check 2 "制造碎片：空闲很多，大块没有" step2
check 3 "要大块时不硬要：失败就退回 vmalloc" step3
check 4 "规整：用户页搬得动，内核页搬不动" step4
check 5 "原子上下文里分配" step5

[ -n "$eater" ] && kill $eater
rmmod fraglab || { echo "✗ rmmod fraglab failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	dmesg | grep -E -m3 -A3 "BUG:|WARNING:|Oops|Call trace"
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
