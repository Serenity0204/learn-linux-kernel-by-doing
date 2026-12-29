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

# start a target in the background and wait until it has written its file
start() {
	rm -f /tmp/info
	./user/target /tmp/info "$@" &
	tpid=$!
	n=0
	while [ ! -f /tmp/info ]; do
		n=$((n + 1)); [ $n -lt 600 ] || { fail "target did not start"; return 1; }
		sleep 0.1
	done
	read pid ro_addr priv_addr gap_addr shared_addr < /tmp/info
}
stop() { kill $tpid 2>/dev/null; wait $tpid 2>/dev/null; return 0; }

# the columns are padded differently: compare them with single blanks
squeeze() { sed 's/  */ /g; s/ $//'; }

# compare one set of columns of our list with /proc/PID/maps
compare() {  # compare <cut fields> <what>
	squeeze < /proc/$pid/maps | cut -d' ' -f"$1" > /tmp/want
	./user/vmas $pid | squeeze | cut -d' ' -f"$1" > /tmp/got
	cmp -s /tmp/want /tmp/got && return 0
	fail "$2 differ from /proc/$pid/maps ('-' is maps, '+' is yours):"
	diff /tmp/want /tmp/got | tail -n +3 | grep '^[-+]' | head -8
	return 1
}

step1() {
	out=$(./user/vmas $$) || fail "asking about the shell (pid $$) should work, got: $out" || return 1
	out=$(./user/vmas 99999) && { fail "pid 99999 does not exist, but there is no error"; return 1; }
	echo "$out" | grep -q 'No such process' || fail "pid 99999: expected 'No such process', got: $out" || return 1
	out=$(./user/vmas 2) && { fail "pid 2 is a kernel thread without mm, but there is no error"; return 1; }
	echo "$out" | grep -q 'Invalid argument' || fail "kernel thread: expected 'Invalid argument', got: $out"
}

step2() {
	start || return 1
	compare 1 "the address ranges"; ret=$?
	stop
	[ $ret = 0 ] || return 1
	# the same walk while the target keeps changing its address space
	start churn || return 1
	i=0
	while [ $i -lt 100 ]; do
		./user/vmas $pid > /dev/null || { fail "error while the target runs mmap/munmap"; stop; return 1; }
		i=$((i + 1))
	done
	stop
}

step3() {
	start || return 1
	compare 1-3 "addresses, permissions and offsets"; ret=$?
	stop
	return $ret
}

step4() {
	start || return 1
	compare 1- "the lines"; ret=$?
	stop
	return $ret
}

step5() {
	start || return 1
	ret=0
	for addr in $ro_addr $priv_addr $shared_addr; do
		got=$(./user/vmas $pid $addr | squeeze)
		# the line of maps whose range holds addr
		want=
		while read -r range rest; do
			[ $((0x$addr >= 0x${range%-*} && 0x$addr < 0x${range#*-})) = 1 ] &&
				want=$(echo "$range $rest" | squeeze)
		done < /proc/$pid/maps
		[ "$got" = "$want" ] || { fail "address $addr: expected '$want', got '$got'"; ret=1; break; }
	done
	if [ $ret = 0 ]; then
		got=$(./user/vmas $pid $gap_addr) && ret=1
		echo "$got" | grep -q 'No such file' || ret=1
		[ $ret = 0 ] || fail "address $gap_addr is in a hole: expected 'No such file or directory', got: $got"
	fi
	stop
	return $ret
}

insmod vmalist.ko || { echo "✗ insmod vmalist.ko failed"; exit 1; }

check 1 "按 pid 找到 mm" step1
check 2 "在 mmap_lock 下遍历所有 VMA" step2
check 3 "权限和文件偏移" step3
check 4 "设备号、inode 和名字" step4
check 5 "查一个地址属于哪个 VMA" step5

rmmod vmalist || { echo "✗ rmmod failed"; bad=1; }
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|suspicious RCU'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	bad=1
fi
exit $bad
