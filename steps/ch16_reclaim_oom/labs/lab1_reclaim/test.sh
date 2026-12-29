# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
CGROOT=/sys/fs/cgroup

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

# newcg NAME LIMIT: an empty memory cgroup
newcg() {
	mkdir -p $CGROOT/$1 && echo $2 > $CGROOT/$1/memory.max && export CG=$CGROOT/$1
}
# run a command as a member of $CG
incg() { sh -c 'echo $$ > $CG/cgroup.procs; exec "$@"' sh "$@"; }
# word N of the line that starts with $1
val() { echo "$res" | awk -v k="$1" -v n="$2" '$1 == k { print $n; exit }'; }
memstat() { awk -v k="$1" '$1 == k { print $2 }' $CG/memory.stat; }

step1() {
	sh ./swapon.sh || fail "swapon.sh failed" || return 1
	grep -q '^/dev/zram0 ' /proc/swaps || fail "/dev/zram0 is not in /proc/swaps" || return 1
	kb=$(awk '$1 == "/dev/zram0" { print $3 }' /proc/swaps)
	[ "$kb" -gt 130000 ] || fail "swap should be 128 MiB, /proc/swaps says $kb KiB"
}

step2() {
	newcg swaptest 32M
	res=$(incg ./user/memlab swap) || fail "memlab swap failed: $res" || return 1
	a=$(val swapped_after_fill 2)
	[ "$(val wrong 2)" = 0 ] || fail "the data changed after swapping" || return 1
	[ "$a" -ge 7000 ] && [ "$a" -le 16384 ] ||
		fail "64 MiB in a 32 MiB cgroup: at least 7000 pages must be in swap, you counted $a" || return 1
	out_=$(memstat pswpout); in_=$(memstat pswpin)
	[ "$out_" -ge "$a" ] && [ "$in_" -gt 0 ] ||
		fail "memory.stat: pswpout $out_, pswpin $in_" || return 1
	echo "    swapped $a of $(val pages 2) pages; pswpout $out_, pswpin $in_, pgsteal_direct $(memstat pgsteal_direct)"
}

step3() {
	echo 3 > /proc/sys/vm/drop_caches
	newcg picktest 128M
	res=$(incg ./user/memlab pick) || fail "memlab pick failed: $res" || return 1
	echo "$res" | sed 's/^/    /'
	[ "$(val before 3)" = 1024 ] && [ "$(val before 5)" = 3072 ] ||
		fail "before reclaim all 1024 hot and 3072 cold file pages must be resident" || return 1
	[ "$(val file_only 5)" -le 1600 ] ||
		fail "file pages only: about 2000 cold pages should be gone, $(val file_only 5) of 3072 remain" || return 1
	[ "$(val file_only 7)" = 0 ] ||
		fail "file pages only: nothing may go to swap, but $(val file_only 7) pages did" || return 1
	[ "$(val file_only 3)" -ge 900 ] ||
		fail "the hot pages should survive, $(val file_only 3) of 1024 remain" || return 1
	[ "$(val anon_only 7)" -ge 1500 ] ||
		fail "anonymous pages only: about 2048 pages should be in swap, not $(val anon_only 7)" || return 1
	[ "$(val anon_only 5)" -ge $(($(val file_only 5) - 100)) ] ||
		fail "anonymous pages only: the file pages should stay" || return 1
}

step4() {
	for limit in 48M 12M; do
		echo 3 > /proc/sys/vm/drop_caches
		newcg refault$limit $limit
		res=$(incg ./user/memlab refault) || fail "memlab refault failed: $res" || return 1
		echo "    limit $limit:"
		echo "$res" | sed 's/^/      /'
		three=$(echo "$res" | awk '$2 == 3 { print $4 }')
		[ -n "$three" ] || fail "no line \"pass 3 refault N\"" || return 1
		if [ $limit = 48M ]; then
			[ "$three" -lt 100 ] ||
				fail "20 MiB fit into 48 MiB, pass 3 should not refault, got $three" || return 1
		else
			[ "$three" -ge 3000 ] ||
				fail "20 MiB do not fit into 12 MiB: pass 3 must refault thousands of pages, got $three" || return 1
		fi
	done
	grep -q '^some .*total=[1-9]' $CG/memory.pressure || fail "no memory stall time recorded" || return 1
	echo "    memory.pressure: $(head -1 $CG/memory.pressure)"
}

step5() {
	echo 1 > /proc/sys/vm/overcommit_memory
	# 64 MiB of clean file pages in the page cache, then more anonymous memory
	# than is free: the file pages have to go.
	echo 3 > /proc/sys/vm/drop_caches
	exec 3< /dev/vda	# keep it open: the cache goes away on the last close
	cat <&3 > /dev/null
	cached=$(awk '$1 == "Buffers:" || $1 == "Cached:" { n += $2 } END { print n }' /proc/meminfo)
	mb=$(awk '$1 == "MemFree:" { print int($2 / 1024) + 24 }' /proc/meminfo)
	res=$(sh ./trace.sh ./user/memlab hog $mb) || fail "trace.sh failed: $res" || return 1
	exec 3<&-
	echo "    file cache before: $cached kB, then hog $mb MB"
	echo "$res" | sed 's/^/    /'
	for k in kswapd_wake direct_begin pgsteal_kswapd pgsteal_direct; do
		v=$(val $k 2)
		[ -n "$v" ] || fail "trace.sh did not print a line \"$k N\"" || return 1
	done
	[ "$(val kswapd_wake 2)" -gt 0 ] && [ "$(val pgsteal_kswapd 2)" -gt 0 ] ||
		fail "global pressure wakes kswapd, but your numbers say it did nothing" || return 1
}

mount -t cgroup2 none $CGROOT 2>/dev/null
echo +memory > $CGROOT/cgroup.subtree_control
echo n > /sys/kernel/mm/lru_gen/enabled

check 1 "用 zram 做一块 swap" step1
check 2 "超出限额：换出，再换入，数据不变" step2
check 3 "先回收谁：冷文件页，热页留下，匿名页另说" step3
check 4 "工作集放不下：refault 和 PSI" step4
check 5 "全局压力：kswapd 与直接回收" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
