# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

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

line() { echo "$2" | grep -qx "$1" || fail "expected the line \"$1\""; }

step1() {
	o=$(timeout 10 ./user/rawsys) || { echo "$o"; fail "rawsys failed"; return 1; }
	for want in "hello from svc" "write returned 15" "getpid matches: 1" \
		    "raw close(-1): -9" "wrapped close(-1): -1 errno 9" \
		    "raw syscall 1000: -38"; do
		line "$want" "$o" || { echo "$o"; return 1; }
	done
}

step2() {
	o=$(timeout 20 ./user/mystrace ./user/victim 2>&1)
	# 56 openat, 64 write, 57 close, 173 getppid, 94 exit_group
	for want in "nr=56 ret=-2" "victim" "nr=64 ret=7" "nr=57 ret=-9" \
		    "nr=173 ret=[1-9][0-9]*" "exit status 3"; do
		echo "$o" | grep -q "$want\$" ||
			{ fail "no line ending in \"$want\" in:"; echo "$o" | tail -12; return 1; }
	done
	n=$(echo "$o" | grep -c '^nr=64 ')
	[ "$n" = 1 ] || fail "victim calls write once: expected 1 line with nr=64, got $n"
}

step3() {
	addr=$(awk '$3 == "sys_call_table" {print $1}' /proc/kallsyms)
	dmesg -c >/dev/null
	insmod sctab.ko table=0x$addr || { fail "insmod sctab.ko failed"; return 1; }
	o=$(dmesg | grep sctab:)
	rmmod sctab
	echo "$o" | grep -q "is __arm64_sys_openat" || fail "entry 56 is not openat: $o" || return 1
	echo "$o" | grep -q "writable: table=0 variable=1 constant=0" ||
		fail "expected \"writable: table=0 variable=1 constant=0\", got: ${o##*sctab: }"
}

step4() {
	insmod openwatch.ko || { fail "insmod openwatch.ko failed"; return 1; }
	f=/sys/kernel/debug/openwatch
	# this shell is the watched process: its redirections call openat()
	read -r me rest < /proc/self/stat	# $$ would be the parent shell
	echo "$me" > /sys/module/openwatch/parameters/pid
	: < /etc/passwd
	: < /init
	: < /etc/passwd
	o=$(cat $f)
	# another process: not counted
	echo 1 > /sys/module/openwatch/parameters/pid
	sh -c ': < /init'
	n=$(echo "$o" | awk '/^opens/ {print $2}')
	[ "${n:-0}" -ge 3 ] || fail "3 opens by the watched shell: expected opens >= 3, got: $o" || return 1
	echo "$o" | grep -qx "last /etc/passwd" || fail "expected \"last /etc/passwd\", got: $o" || return 1
	a=$(awk '/^opens/ {print $2}' $f)
	sh -c ': < /init'
	b=$(awk '/^opens/ {print $2}' $f)
	[ "$a" = "$b" ] || fail "a process that is not watched was counted: $a -> $b" || return 1
	rmmod openwatch || { fail "rmmod failed"; return 1; }
	: < /etc/passwd		# must not oops: the probe is gone
}

step5() {
	rm -rf /tmp/sb; mkdir /tmp/sb
	o=$(./user/sandbox mkdir /tmp/sb/d 2>&1)
	[ ! -d /tmp/sb/d ] || fail "the sandboxed mkdir still made the directory" || return 1
	echo "$o" | grep -q "Operation not permitted" || fail "mkdir: expected \"Operation not permitted\", got: $o" || return 1
	o=$(./user/sandbox sh -c 'echo x > /tmp/sb/f && cat /tmp/sb/f' 2>&1)
	[ "$o" = x ] || fail "other system calls must still work, got: $o" || return 1
	o=$(./user/sandbox sh -c 'mkdir /tmp/sb/e' 2>&1)
	[ ! -d /tmp/sb/e ] || fail "a child of the sandbox escaped the filter" || return 1
	o=$(./user/sandbox grep -E '^(Seccomp|NoNewPrivs):' /proc/self/status | awk '{print $1 $2}' | tr '\n' ' ')
	[ "$o" = "NoNewPrivs:1 Seccomp:2 " ] || fail "expected NoNewPrivs 1 and Seccomp 2, got: $o"
}

check 1 "不经过 C 库发系统调用" step1
check 2 "自己的小 strace" step2
check 3 "系统调用表是只读的" step3
check 4 "用 tracepoint 旁观 openat" step4
check 5 "用 seccomp 禁止 mkdir" step5
exit $bad
