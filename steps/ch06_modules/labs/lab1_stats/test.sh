# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
user=/sys/module/lkduser
stat=/sys/module/lkdstat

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

unload() { rmmod lkduser 2>/dev/null; rmmod lkdstat 2>/dev/null; }

# from step 3 on lkduser cannot be loaded without lkdstat
load() {
	unload
	insmod lkdstat.ko || fail "insmod lkdstat.ko failed" || return 1
	insmod lkduser.ko "$@" || fail "insmod lkduser.ko $* failed: $(dmesg | tail -1)" || return 1
}

# show <module> <parameter> <expected>
show() {
	f=/sys/module/$1/parameters/$2
	[ -f $f ] || fail "no $f: is the parameter declared (and readable)?" || return 1
	v=$(cat $f)
	[ "$v" = "$3" ] || fail "$1 parameter $2: expected '$3', got '$v'"
}

step1() {
	load || return 1
	show lkduser name clock || return 1
	show lkduser values 1,2,3 || return 1
	show lkduser scale 1 || return 1
	load name=dice values=4,5 scale=10 || return 1
	show lkduser name dice || return 1
	show lkduser values 4,5 || return 1
	show lkduser scale 10
}

step2() {
	unload
	insmod lkdstat.ko || return 1
	for v in 0 101; do
		if insmod lkduser.ko scale=$v 2>/dev/null; then
			fail "insmod lkduser.ko scale=$v succeeded, it should fail"; return 1
		fi
	done
	load scale=100 || return 1
	for v in 0 500 -3 abc; do
		if (echo $v > $user/parameters/scale) 2>/dev/null; then
			fail "writing $v to scale succeeded, it should fail"; return 1
		fi
	done
	show lkduser scale 100 || return 1
	(echo 7 > $user/parameters/scale) 2>/dev/null || fail "writing 7 to scale failed (mode 0644?)" || return 1
	show lkduser scale 7
}

step3() {
	unload
	strings lkduser.ko | grep -q '^import_ns=LKD_STATS$' || fail "lkduser.ko does not import the namespace LKD_STATS" || return 1
	strings lkduser.ko | grep -q '^depends=lkdstat$' || fail "lkduser.ko does not depend on lkdstat" || return 1
	if insmod lkduser.ko 2>/dev/null; then
		fail "lkduser.ko loaded without lkdstat.ko"; return 1
	fi
	insmod lkdstat.ko || return 1
	show lkdstat report "0 sources" || return 1
	insmod lkduser.ko name=dice || fail "insmod lkduser.ko failed: $(dmesg | tail -1)" || return 1
	show lkdstat report "dice count=0 sum=0" || return 1
	[ -e $stat/holders/lkduser ] || fail "lkdstat/holders does not list lkduser" || return 1
	rmmod lkdstat 2>/dev/null && { fail "lkdstat was removed while lkduser uses it"; return 1; }
	rmmod lkduser || return 1
	show lkdstat report "0 sources" || fail "did the exit function unregister the source?" || return 1
	rmmod lkdstat
}

step4() {
	load name=dice values=4,5 scale=10 || return 1
	for i in 1 2 3; do
		echo dice > $stat/parameters/sample || fail "writing 'dice' to sample failed" || return 1
	done
	show lkdstat report "dice count=3 sum=130" || return 1
	if (echo nothing > $stat/parameters/sample) 2>/dev/null; then
		fail "sampling a source that does not exist succeeded"; return 1
	fi
}

# The source blocks inside sample(), so we know a call is running in lkduser.
step5() {
	load name=dice values=4 || return 1
	echo Y > $user/parameters/hold
	echo dice > $stat/parameters/sample &
	pid=$!
	n=0
	# wait until the writer sleeps inside user_sample()
	while [ "$(awk '{print $3}' /proc/$pid/stat)" != D ]; do
		n=$((n + 1)); [ $n -lt 100 ] || { fail "the writer never blocked in sample()"; return 1; }
		sleep 0.1
	done
	ref=$(cat $user/refcnt)
	if [ "$ref" != 1 ]; then
		echo 1 > $user/parameters/release; wait
		fail "while sample() runs, the reference count of lkduser is $ref, expected 1."
		fail "rmmod would free code that a process is executing"; return 1
	fi
	rmmod lkduser 2>/dev/null && { fail "rmmod lkduser succeeded while sample() was running"; return 1; }
	echo 1 > $user/parameters/release
	wait $pid || fail "the write to sample failed" || return 1
	show lkdstat report "dice count=1 sum=4" || return 1
	ref=$(cat $user/refcnt)
	[ "$ref" = 0 ] || fail "after sample() returned the reference count is $ref: module_put() missing?" || return 1
	rmmod lkduser || fail "rmmod lkduser failed afterwards"
}

step6() {
	unload
	dir=/lib/modules/$(uname -r)
	sh load.sh load || fail "sh load.sh load failed" || return 1
	[ -d $user ] && [ -d $stat ] || fail "lkduser and lkdstat are not both loaded" || return 1
	grep -q 'lkduser\.ko:.*lkdstat\.ko' $dir/modules.dep 2>/dev/null || fail "$dir/modules.dep does not say that lkduser needs lkdstat (depmod)" || return 1
	sh load.sh unload || fail "sh load.sh unload failed" || return 1
	[ ! -d $user ] && [ ! -d $stat ] || fail "after unload a module is still loaded"
}

check 1 "lkduser 的三个参数" step1
check 2 "scale 只接受 1..100" step2
check 3 "两个源文件、导出符号与名字空间" step3
check 4 "lkdstat 回头调用 lkduser" step4
check 5 "调用进行中，模块卸不掉" step5
check 6 "depmod 与 modprobe" step6

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
