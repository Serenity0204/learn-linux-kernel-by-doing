# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
D=/sys/kernel/debug/roster

fail() { echo "    $*"; return 1; }

# A crashed command still holds the mutex: reading anything would hang.
oopsed() { dmesg | grep -Eq 'Oops|Unable to handle|BUG:'; }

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

cmd() { echo "$*" > $D/cmd; }

# expect <file> <what it must print, lines joined with ",">
expect() {
	got=$(cat $D/$1 | tr '\n' ',' | sed 's/,$//')
	[ "$got" = "$2" ] || fail "cat $1: expected '$2', got '$got'"
}

verify() {
	got=$(cat $D/check$1)
	case $got in
	"ok "*) ;;
	*) fail "check$1: $got" ;;
	esac
}

load() { insmod roster.ko || fail "insmod failed"; }

unload() {
	rmmod roster || fail "rmmod failed" || return 1
	left=$(dmesg | grep 'roster: unloaded' | tail -1)
	case $left in
	*"unloaded, 0 records"*) ;;
	*) fail "after rmmod: ${left#*] }" ;;
	esac
}

four() {
	for r in "bob 70" "alice 90" "carol 55" "dave 70"; do
		cmd add $r || fail "add $r failed" || return 1
	done
}

step1() {
	load || return 1
	four || return 1
	expect list "bob 70,alice 90,carol 55,dave 70" || return 1
	verify 1 || return 1
	unload
}

step2() {
	load || return 1
	four || return 1
	for i in bob:70 dave:70 alice:90; do
		echo ${i%:*} > $D/find
		expect find "${i%:*} ${i#*:}" || return 1
	done
	echo eve > $D/find
	expect find "eve not found" || return 1
	! cmd add bob 1 2>/dev/null || fail "a second 'add bob' must fail" || return 1
	cmd del alice || fail "del alice failed" || return 1
	! cmd del alice 2>/dev/null || fail "deleting alice twice must fail" || return 1
	expect list "bob 70,carol 55,dave 70" || return 1
	verify 2 || return 1
	i=0
	while [ $i -lt 300 ]; do cmd add p$i $i || fail "add p$i failed" || return 1; i=$((i + 1)); done
	verify 2 || return 1
	unload
}

step3() {
	load || return 1
	four || return 1
	expect rank "carol 55,bob 70,dave 70,alice 90" || return 1
	cmd del bob || fail "del bob failed" || return 1
	expect rank "carol 55,dave 70,alice 90" || return 1
	# ascending scores make an unbalanced tree unless it is rebalanced
	i=100
	while [ $i -lt 1100 ]; do cmd add p$i $i || fail "add p$i failed" || return 1; i=$((i + 1)); done
	verify 3 || return 1
	i=100
	while [ $i -lt 1100 ]; do cmd del p$i || fail "del p$i failed" || return 1; i=$((i + 3)); done
	verify 3 || return 1
	unload
}

step4() {
	load || return 1
	four || return 1
	(cmd purge 70) 2>/dev/null; ret=$?	# a crash kills only this subshell
	! oopsed || fail "the kernel crashed in purge: what did the loop read after person_free()?" || return 1
	[ $ret = 0 ] || fail "purge 70 failed" || return 1
	expect list "bob 70,alice 90,dave 70" || return 1
	expect rank "bob 70,dave 70,alice 90" || return 1
	echo carol > $D/find
	expect find "carol not found" || return 1
	verify 3 || return 1
	 (cmd purge 1000) || fail "purge 1000 failed" || return 1
	expect list "" || return 1
	verify 3 || return 1
	unload
}

check 1 "链表：按插入顺序列出，卸载时全部释放" step1
check 2 "哈希表：按名字查找和删除" step2
check 3 "红黑树：按分数排名" step3
check 4 "边遍历边删除" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
