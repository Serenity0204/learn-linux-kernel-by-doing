# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0
P=/proc/tmlab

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

stat() { sed -n "s/^$1 //p" $P; }

# wait_for <name> <at least> <seconds>
wait_for() {
	n=0
	while [ $(stat $1) -lt $2 ]; do
		n=$((n + 1))
		[ $n -le $(($3 * 20)) ] || return 1
		sleep 0.05
	done
}

# one shot: prints the lateness in us
shot() {	# shot <kind> <ms>
	last_fired=$(stat fired)
	echo "$1 $2" > $P
	wait_for fired $((last_fired + 1)) 5 || { fail "\"$1 $2\": the timer never called tm_fired()" >&2; return 1; }
	stat late_us
}

# 21 shots of 10 ms: sets min and median, in us
measure() {
	rm -f /tmp/late
	i=0
	while [ $i -lt 21 ]; do
		shot $1 10 >> /tmp/late || return 1
		i=$((i + 1))
	done
	min=$(sort -n /tmp/late | sed -n 1p)
	median=$(sort -n /tmp/late | sed -n 11p)
}

step1() {
	before=$(stat fired)
	measure timer || return 1
	sleep 0.1
	n=$(($(stat fired) - before))
	[ $n = 21 ] || fail "21 one-shot timers: expected 21 calls of tm_fired(), got $n" || return 1
	[ $(stat ctx) = softirq ] || fail "a timer_list callback runs in softirq, yours ran in $(stat ctx)" || return 1
	[ $median -ge 1000 ] || fail "median lateness $median us: too exact for a timer_list, did you use one?" || return 1
	echo "    10 ms 的 timer_list：迟到中位数 $median us，最小 $min us"
}

step2() {
	measure hr || return 1
	[ $(stat ctx) = hardirq ] || fail "expected the hrtimer callback in hardirq (HRTIMER_MODE_REL), got $(stat ctx)" || return 1
	[ $min -ge 0 ] || fail "a timer fired ${min} us early" || return 1
	# the best of 21 shots, not the median: a busy host delays most shots by milliseconds
	[ $min -lt 2000 ] || fail "even the best of 21 shots was $min us late: not a high resolution timer" || return 1
	echo "    10 ms 的 hrtimer   ：迟到中位数 $median us，最小 $min us"
	a=$(shot timer 1000) || return 1
	b=$(shot hr 1000) || return 1
	echo "    1 s 一次：timer_list 迟到 $a us，hrtimer 迟到 $b us"
}

periodic() {	# periodic <kind> <ms> <unit>
	echo "$1 $2 100" > $P
	wait_for ticks 100 10 || fail "expected 100 periods, got $(stat ticks)" || return 1
	sleep 0.1
	[ $(stat ticks) = 100 ] || fail "the timer goes on after tm_tick() returned false" || return 1
	[ $(stat drift) = 0 ] || fail "$4: $(stat drift) $3" || return 1
}

step3() {
	periodic ptimer 20 jiffies "after 100 periods the expiry has drifted by" || return 1
	[ $(stat ctx) = softirq ] || fail "expected a timer_list (softirq), got $(stat ctx)"
}

step4() {
	periodic phr 5 ns "the expiry is off the 5 ms grid by" || return 1
	[ $(stat ctx) = hardirq ] || fail "expected an hrtimer (hardirq), got $(stat ctx)"
}

# rmmod with all timers armed and the poll work asleep
unload_busy() {
	insmod tmlab.ko || { fail "insmod failed"; return 1; }
	echo "ptimer 10 100000" > $P
	echo "phr 3 100000" > $P
	echo "poll 5" > $P
	wait_for busy 1 3 || { fail "\"poll 5\": tm_poll_once() is never called"; return 1; }
	echo "    （现在 rmmod。内核若崩溃，原因是卸载时还有定时器或 work 没停干净）" > /dev/kmsg
	rmmod tmlab || { fail "rmmod failed"; return 1; }
	sleep 0.3
	if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
		fail "the kernel complained after rmmod:"
		dmesg | grep -E -m3 'BUG:|WARNING:|Oops|Unable to handle'
		return 1
	fi
}

step5() {
	echo "poll 5" > $P
	wait_for polls 5 5 || fail "expected the poll to repeat: 5 rounds, got $(stat polls)" || return 1
	rmmod tmlab || { fail "rmmod failed"; return 1; }
	for i in 1 2 3; do
		unload_busy || return 1
	done
}

insmod tmlab.ko || { echo "✗ insmod tmlab.ko failed"; exit 1; }

check 1 "一次性 timer_list" step1
check 2 "一次性 hrtimer，和时间轮比" step2
check 3 "周期 timer_list 不漂移" step3
check 4 "周期 hrtimer 不漂移" step4
check 5 "定时器和 work 互相重启，卸载干净" step5

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Unable to handle|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
