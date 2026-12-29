# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
helpers=
trap 'kill $helpers 2>/dev/null' EXIT

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if "$@" > /tmp/why 2>&1; then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	cat /tmp/why
}

# until_true <command>: try for up to 5 seconds
until_true() {
	i=0
	until eval "$1" 2>/dev/null; do
		i=$((i + 1))
		[ $i -le 50 ] || return 1
		sleep 0.1
	done
}

pid_of() { for d in /proc/[0-9]*; do [ "$(cat $d/comm 2>/dev/null)" = "$1" ] && echo ${d#/proc/}; done; }
state() { sed -n 's/^State:[[:space:]]*\(.\).*/\1/p' /proc/$1/status; }
# line <file> <pid>: the line of that process
line() { awk -v p="$2" '$1 == p' /proc/$1; }

step1() {
	for pair in lkd_s:S lkd_d:D lkd_i:I; do
		name=${pair%:*}; want=${pair#*:}
		p=$(pid_of $name)
		[ -n "$p" ] || fail "no thread named $name" || return 1
		until_true "[ \$(state $p) = $want ]" || fail "$name: expected state $want, got $(state $p)" || return 1
		v=$(sed -n 's/^PPid:[[:space:]]*//p' /proc/$p/status)
		[ "$v" = 2 ] || fail "$name: parent is $v, expected 2 (kthreadd)" || return 1
	done
	timeout 20 rmmod ps_drv || fail "rmmod failed or hung" || return 1
	for name in lkd_s lkd_d lkd_i; do
		[ -z "$(pid_of $name)" ] || fail "$name is still there after rmmod" || return 1
	done
	insmod ps_drv.ko || fail "insmod a second time failed"
}

# has <pid> <ppid> <state> <threads> <name>
has() {
	set -- $1 $2 $3 $4 "$5" $(line lkd_ps $1)
	[ $# -ge 11 ] || fail "lkd_ps has no line for pid $1 ($5)" || return 1
	[ "$7 $8 $9 ${11}" = "$2 $3 $4 $5" ] ||
		fail "pid $1: expected ppid=$2 state=$3 threads=$4 name=$5, got ppid=$7 state=$8 threads=$9 name=${11}"
}

step2() {
	/bin/sleep 1000 & s=$!; helpers="$helpers $s"	# a full path: the shell must exec it
	rm -f /tmp/z
	./user/pstest zombie /tmp/z & helpers="$helpers $!"
	until_true "[ -s /tmp/z ] && [ \$(state \$(cat /tmp/z)) = Z ] && [ \$(cat /proc/$s/comm) = sleep ] && [ \$(state $s) = S ]" ||
		fail "test programs did not start" || return 1
	head -1 /proc/lkd_ps | grep -q 'PID  PPID' || fail "no header line" || return 1
	has $s $$ S 1 sleep || return 1
	has $(cat /tmp/z) $! Z 1 pstest || return 1
	has 2 0 S 1 '[kthreadd]' || return 1
	[ -n "$(line lkd_ps 1)" ] || fail "init (pid 1) is missing" || return 1
	before=$(ls /proc | grep '^[0-9]*$')
	cat /proc/lkd_ps > /tmp/ps
	for p in $before; do
		[ ! -d /proc/$p ] || awk -v p=$p '$1 == p {f = 1} END {exit !f}' /tmp/ps ||
			fail "process $p ($(cat /proc/$p/comm)) is missing" || return 1
	done
}

step3() {
	rm -f /tmp/l
	./user/pstest leader /tmp/l & helpers="$helpers $!"
	l=$!
	until_true "[ -s /tmp/l ] && [ \$(state $l) = Z ]" || fail "pstest leader did not start" || return 1
	has $l $$ Z 3 pstest || return 1
	set -- $(line lkd_ps $l)
	[ $5 -ge 8000 ] || fail "pid $l has 8 MiB in memory and two live threads: RSS $5 KiB, expected at least 8000" || return 1
	set -- $(line lkd_ps 2)
	[ $5 = 0 ] || fail "a kernel thread has RSS $5, expected 0" || return 1
	set -- $(line lkd_ps $s)
	[ $5 -gt 0 ] || fail "sleep has RSS 0"
}

# cmd_is <pid> <command line>
cmd_is() {
	v=$(line lkd_cmd $1 | sed 's/^ *[0-9]* //')
	[ "$v" = "$2" ] || fail "lkd_cmd, pid $1: expected '$2', got '$v'"
}

step4() {
	cmd_is $s "/bin/sleep 1000" || return 1
	cmd_is 2 "[kthreadd]" || return 1
	cmd_is $l "[pstest]" || return 1
	./user/pstest churn & c=$!
	# read at least once, then for as long as churn runs
	while :; do
		timeout 20 cat /proc/lkd_ps /proc/lkd_cmd > /dev/null ||
			fail "reading failed while processes come and go" || return 1
		kill -0 $c 2>/dev/null || break
	done
	wait $c
}

insmod ps_drv.ko || { echo "✗ insmod ps_drv.ko failed"; exit 1; }

check 1 "三个内核线程和它们的状态" step1
check 2 "/proc/lkd_ps：在 RCU 下遍历进程" step2
check 3 "内存一列：task_lock 和退出了的主线程" step3
check 4 "/proc/lkd_cmd：要睡眠时改用引用计数" step4

rmmod ps_drv 2>/dev/null
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|suspicious RCU'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
