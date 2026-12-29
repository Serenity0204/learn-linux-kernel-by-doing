# Runs inside the VM (called by host-test.sh). $1 = the last step to test here.
last=$1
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

# load a module; on failure show what insmod and the kernel said
load() {
	dmesg -c > /dev/null
	err=$(insmod "$1" 2>&1) && return 0
	fail "$err"
	k=$(dmesg | tail -2)
	fail "kernel log: ${k:-(nothing)}"
}

refused() {
	dmesg -c > /dev/null
	if insmod "$1" 2> /dev/null; then
		fail "$1 was loaded, it should be refused"; return 1
	fi
}

step1() { load hello/hello.ko || return 1; rmmod hello; }

step2() {
	load lkdmath/lkdmath.ko || return 1
	load report/report.ko || return 1
	got=$(dmesg | sed -n 's/.*report: sum = //p')
	rmmod report lkdmath
	[ "$got" = 10 ] || fail "report.ko loaded, but says sum = $got, expected 10." ||
		fail "The CRC check passed; is the code right?"
}

step3() {
	[ -f signed.ko ] || fail "sh sign.sh failed: $(cat sign.log)" || return 1
	echo Y > /sys/module/module/parameters/sig_enforce
	refused hello/hello.ko || return 1
	load signed.ko || fail "is signed.ko signed with the key of this kernel?" || return 1
	t=$(cat /sys/module/hello/taint)
	rmmod hello
	case $t in *E*) fail "the signed module still has the taint E"; return 1 ;; esac
	refused foreign.ko || return 1
	refused tampered.ko
}

# decode <number> <expected>
decode() {
	got=$(sh taint.sh "$1")
	[ "$got" = "$2" ] || fail "sh taint.sh $1: expected $2, got $got"
}

step4() {
	decode 0 clean || return 1
	decode 4096 O || return 1
	decode 12289 POE || return 1
	decode 4736 DWO || return 1
	decode 524289 PJ || return 1
	# the running kernel: modules of this lab have tainted it
	decode "$(cat /proc/sys/kernel/tainted)" OE
}

check 1 "用正确的内核树编译，hello.ko 能加载" step1
check 2 "report.ko 能加载，并且算对" step2
check 3 "签过名的模块通过强制校验" step3
check 4 "读懂 taint" step4

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
