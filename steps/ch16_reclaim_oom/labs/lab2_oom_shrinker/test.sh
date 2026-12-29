# Runs inside the VM. $1 = the last step to test (default: 7).
last=${1:-7}
bad=0
CGROOT=/sys/fs/cgroup
D=/sys/kernel/debug/objcache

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

ans() { sed -n "s/^$1=//p" answers.txt | tr -d ' \r'; }
stat_of() { awk -v k="$1" '$1 == k { print $2 }' $D/stats; }
# the directory of our shrinker under /sys/kernel/debug/shrinker
sdir() { ls -d /sys/kernel/debug/shrinker/objcache-* 2>/dev/null; }

step1() {
	wrong=
	n=0
	for kv in invoker:report victim:worker scope:global free_kb:4424 min_kb:6044 \
		  database_rss_mib:100 swap_kb:0 adj_unit_pages:60 worker_points:37781 report_points:22735; do
		n=$((n + 1))
		[ "$(ans ${kv%:*})" = "${kv#*:}" ] || wrong="$wrong ${kv%:*}"
	done
	[ -z "$wrong" ] || fail "wrong or empty in answers.txt:$wrong" || return 1
}

# start NAME MB CGROUP: a process called NAME that holds MB of memory; sets pid
start() {
	cp user/eat /tmp/$1
	: > /tmp/$1.out
	sh -c 'echo $$ > $0/cgroup.procs; exec "$@"' $3 /tmp/$1 $2 wait > /tmp/$1.out &
	pid=$!
	n=0
	while ! grep -q ready /tmp/$1.out; do
		n=$((n + 1))
		[ $n -lt 300 ] && kill -0 $pid 2>/dev/null || return 1
		sleep 0.1
	done
}
newcg() {
	mkdir -p $CGROOT/$1 && echo $2 > $CGROOT/$1/memory.max && echo 0 > $CGROOT/$1/memory.swap.max
}
events() { awk -v k="$2" '$1 == k { print $2 }' $CGROOT/$1/memory.events; }

step2() {
	newcg victim 64M
	start keeper 30 $CGROOT/victim || fail "keeper did not start" || return 1
	keeper=$pid
	start leak 16 $CGROOT/victim || fail "leak did not start" || return 1
	leak=$pid
	sh ./protect.sh $keeper $leak || fail "protect.sh failed" || return 1
	# one more process in the same cgroup, to push it over the limit; it
	# asks to be spared, so the choice is between keeper and leak
	cp user/eat /tmp/more
	dmesg -c > /dev/null
	sh -c 'echo -1000 > /proc/$$/oom_score_adj; echo $$ > $0/cgroup.procs; exec /tmp/more 24' $CGROOT/victim
	# Judge the first choice only: the OOM killer may strike again while the
	# memory of the first victim is still on its way back.
	first=$(dmesg | sed -n 's/.*Killed process [0-9]* (\([^)]*\)).*/\1/p' | head -n 1)
	kill -9 $keeper $leak 2>/dev/null; wait
	[ -n "$first" ] || fail "nothing was killed" || return 1
	[ "$first" = leak ] || fail "the OOM killer chose $first, not leak" || return 1
}

step3() {
	newcg job 48M
	sh ./group.sh $CGROOT/job || fail "group.sh failed" || return 1
	start part1 8 $CGROOT/job || fail "part1 did not start" || return 1
	p1=$pid
	start part2 8 $CGROOT/job || fail "part2 did not start" || return 1
	p2=$pid
	cp user/eat /tmp/part3
	sh -c 'echo $$ > $0/cgroup.procs; exec /tmp/part3 64' $CGROOT/job
	sleep 0.5
	left=0
	for p in $p1 $p2; do
		grep -q '^State:.*[RSD] ' /proc/$p/status 2>/dev/null && left=$((left + 1))
	done
	kill -9 $p1 $p2 2>/dev/null; wait
	[ $left = 0 ] || fail "$left of the other 2 processes of the job survived the OOM kill" || return 1
	[ "$(events job oom_group_kill)" -ge 1 ] || fail "memory.events: oom_group_kill is 0" || return 1
}

step4() {
	old_min=$(cat /proc/sys/vm/min_free_kbytes)
	old_wsf=$(cat /proc/sys/vm/watermark_scale_factor)
	ok=0
	for pair in "4096 10" "16384 10" "4096 200"; do
		set -- $pair
		mine=$(sh ./water.sh $1 $2)
		echo $1 > /proc/sys/vm/min_free_kbytes
		echo $2 > /proc/sys/vm/watermark_scale_factor
		real=$(awk '/pages free/ { z = 1 } z && ($1 == "min" || $1 == "low" || $1 == "high") { printf "%s%s", s, $2; s = " "; if ($1 == "high") exit }' /proc/zoneinfo)
		echo "    min_free_kbytes=$1 watermark_scale_factor=$2: kernel $real"
		[ "$mine" = "$real" ] || { fail "water.sh says: $mine"; ok=1; }
	done
	echo $old_min > /proc/sys/vm/min_free_kbytes
	echo $old_wsf > /proc/sys/vm/watermark_scale_factor
	return $ok
}

step5() {
	insmod objcache.ko || fail "insmod failed" || return 1
	[ -n "$(sdir)" ] || fail "no directory objcache-* in /sys/kernel/debug/shrinker: not registered" || return 1
	echo 1000 > $D/fill
	echo 10 > $D/pin
	n=$(awk '{ print $2 }' $(sdir)/count)
	[ "$n" = 990 ] || fail "1000 objects, 10 pinned: count_objects should report 990, got '$n'" || return 1
}

step6() {
	# ask the shrinker itself for 100 objects: "cgroup node how_many"
	echo "0 0 110" > $(sdir)/scan
	[ "$(stat_of freed)" = 100 ] ||
		fail "scan of 110 objects, the oldest 10 pinned: expected 100 freed, got $(stat_of freed)" || return 1
	[ "$(stat_of objects)" = 900 ] || fail "900 objects should be left, $(stat_of objects) are" || return 1
	[ "$(stat_of oldest)" = 110 ] ||
		fail "the oldest objects go first: oldest unpinned id should be 110, got $(stat_of oldest)" || return 1
	echo 2 > /proc/sys/vm/drop_caches
	[ "$(stat_of objects)" = 10 ] ||
		fail "after drop_caches=2 only the 10 pinned objects should be left, got $(stat_of objects)" || return 1
}

step7() {
	echo 20000 > $D/fill
	calls=$(stat_of scan_calls); freed=$(stat_of freed)
	before=$(awk '$1 == "SReclaimable:" { print $2 }' /proc/meminfo)
	# a process that wants more than the machine has, and volunteers to die:
	# the kernel reclaims everything it can before it kills it
	echo 1 > /proc/sys/vm/overcommit_memory
	cp user/eat /tmp/greedy
	sh -c 'echo 1000 > /proc/$$/oom_score_adj; exec /tmp/greedy 4096'
	rc=$?
	after=$(awk '$1 == "SReclaimable:" { print $2 }' /proc/meminfo)
	[ $rc = 137 ] || fail "greedy was not OOM-killed (exit $rc)" || return 1
	echo "    scan_calls +$(($(stat_of scan_calls) - calls)), freed +$(($(stat_of freed) - freed)), SReclaimable $before -> $after kB"
	[ "$(stat_of scan_calls)" -gt $calls ] || fail "reclaim never called scan_objects" || return 1
	# most of them, not necessarily all: the OOM killer does not wait for that
	[ $(($(stat_of freed) - freed)) -ge 1000 ] ||
		fail "20000 objects were there to take, reclaim got only $(($(stat_of freed) - freed))" || return 1
	[ "$(stat_of pinned)" = 10 ] && [ "$(stat_of objects)" -ge 10 ] ||
		fail "the pinned objects must survive" || return 1
	rmmod objcache || fail "rmmod failed" || return 1
	[ -z "$(sdir)" ] || fail "the shrinker is still registered after rmmod" || return 1
	! grep -qw objcache /proc/slabinfo || fail "the slab cache survived rmmod" || return 1
}

mount -t cgroup2 none $CGROOT 2>/dev/null
echo +memory > $CGROOT/cgroup.subtree_control

check 1 "读懂 OOM 日志" step1
check 2 "决定谁被杀：oom_score_adj" step2
check 3 "要死一起死：memory.oom.group" step3
check 4 "手算水位，和内核对上" step4
check 5 "注册 shrinker，报告能放多少" step5
check 6 "按 LRU 顺序释放，跳过在用的" step6
check 7 "真的内存不够时被调用，卸载干净" step7

# the OOM kills of this test are wanted; anything else in the log is not
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|UBSAN:|suspicious RCU usage|unreferenced object'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
