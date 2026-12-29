# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}
bad=0
d=/sys/kernel/debug/pcpulab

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

# field <name> <line>: the value of name=... in one output line of cpushare
field() { echo "$2" | sed -n "s/.* $1=\([^ ]*\).*/\1/p"; }

# share <nice a> <nice b> <min> <max>: the share of the first child, in percent
share() {
	out=$(./user/cpushare 3 $1 $2) || { fail "cpushare failed: $out"; return 1; }
	echo "$out" | sed 's/^/    /'
	got=$(field share "$(echo "$out" | head -1)")
	got=${got%.*}
	[ "$got" -ge $3 ] && [ "$got" -le $4 ] ||
		fail "nice $1 against nice $2: expected the first share between $3% and $4%, got $got%"
}

step1() {
	out=$(./user/cpushare 1 0 0) || { fail "cpushare failed: $out"; return 1; }
	echo "$out" | while read -r line; do
		a=$(field allowed "$line")
		[ "$a" = 1 ] || { fail "expected allowed=1, got allowed=$a"; exit 1; }
	done
}

step2() {
	share 0 0 40 60 > /dev/null || { share 0 0 40 60; return 1; }
	share 0 5 67 83 || return 1
	share -5 0 67 83
}

count() { sed -n "s/^$1 //p" $d/result; }

step3() {
	echo 1 > $d/run || { fail "writing run failed"; return 1; }
	sed 's/^/    /' $d/result
	for c in cpu0 cpu1; do
		[ "$(count $c)" = 5000 ] ||
			fail "one thread on $c: expected 5000 there, got $(count $c)" || return 1
	done
	[ "$(count total)" = "$(count expected)" ] ||
		fail "total $(count total), expected $(count expected)"
}

step4() {
	for i in 1 2 3; do
		echo 2 > $d/run || { fail "writing run failed"; return 1; }
		[ "$(count total)" = "$(count expected)" ] || {
			fail "two threads per CPU: increments were lost"
			sed 's/^/    /' $d/result
			return 1
		}
	done
	sed 's/^/    /' $d/result
	echo 3 > $d/run && [ "$(count total)" = "$(count expected)" ] ||
		fail "three threads per CPU: total $(count total), expected $(count expected)"
}

check 1 "两个子进程都只能在 CPU 1 上运行" step1
check 2 "CPU 份额符合 nice 的权重" step2
if [ $bad = 0 ] && [ "$last" -ge 3 ]; then
	insmod pcpulab.ko || { echo "✗ insmod pcpulab.ko failed"; exit 1; }
fi
check 3 "per-CPU 计数器：每个 CPU 记自己的账" step3
check 4 "同一个 CPU 上两个线程也不丢计数" step4
if [ $bad = 0 ] && [ "$last" -ge 3 ]; then
	rmmod pcpulab || { echo "✗ rmmod failed"; bad=1; }
fi

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
