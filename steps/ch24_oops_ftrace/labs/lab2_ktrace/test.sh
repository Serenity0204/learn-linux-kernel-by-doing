# Runs inside the VM. $1 = the last step to test.
last=${1:-6}
dmesg -n 1
T=/sys/kernel/tracing
bad='Internal error|Unable to handle|WARNING:|BUG[: ]|KASAN'

fail() {
	echo "✗ 第 $step 步：$title"
	echo "    $1"
	[ -z "$2" ] || echo "$2" | head -8 | sed 's/^/      /'
	dmesg | grep -E -m3 "$bad" | sed 's/^/    /'
	exit 1
}
pass() {
	dmesg | grep -qE "$bad" && fail "the kernel log has errors"
	echo "✓ 第 $step 步：$title"
	[ "$last" -gt "$step" ] || exit 0
}
line() { grep "^pid $1 " /proc/ktrace; }
expect() {
	[ "$(line $1)" = "pid $1 $2" ] ||
		fail "expected: pid $1 $2" "got: $(line $1)"
}

insmod victim.ko || exit 1

step=1 title="登记进程"
insmod ktrace.ko || fail "insmod ktrace.ko failed"
echo "add 1000" > /proc/ktrace || fail "add 1000 failed"
echo "add 1001" > /proc/ktrace || fail "add 1001 failed"
expect 1000 "allocs 0 bytes 0 frees 0 live 0 live_bytes 0"
(echo "add 1000" > /proc/ktrace) 2>/dev/null && fail "adding 1000 twice should fail"
(echo "del 999" > /proc/ktrace) 2>/dev/null && fail "del of an unknown PID should fail"
(echo "hello" > /proc/ktrace) 2>/dev/null && fail "garbage should be rejected"
echo "stop 1000" > /proc/ktrace || fail "stop 1000 failed"
echo "del 1000" > /proc/ktrace || fail "del 1000 failed"
[ -z "$(line 1000)" ] || fail "1000 is still listed after del"
echo "del 1001" > /proc/ktrace
pass

step=2 title="kretprobe：次数和字节数"
pid=$(user/run one 5) || fail "user/run failed"
want="allocs 30 bytes 4560"
case "$(line $pid)" in
"pid $pid $want "*) ;;
*) fail "5 rounds should give: pid $pid $want ..." "got: $(line $pid)" ;;
esac
pass

step=3 title="kfree：谁还活着"
expect $pid "allocs 30 bytes 4560 frees 20 live 10 live_bytes 1780"
# another process frees the leaked objects
echo release > /proc/victim
expect $pid "allocs 30 bytes 4560 frees 30 live 0 live_bytes 0"
pass

step=4 title="列出没有释放的对象"
pid2=$(user/run one 3)
out=$(cat /proc/ktrace_leaks 2>/dev/null) || fail "cannot read /proc/ktrace_leaks"
n=$(echo "$out" | grep -c "^pid $pid2 size 100 from one_round")
m=$(echo "$out" | grep -c "^pid $pid2 size 256 from one_round")
[ "$n" = 3 ] && [ "$m" = 3 ] && [ "$(echo "$out" | wc -l)" = 6 ] ||
	fail "expected 3 lines of size 100 and 3 of size 256, all from one_round" "$out"
# more lines than one read() returns
pid3=$(user/run one 200)
[ "$(cat /proc/ktrace_leaks | wc -l)" = 406 ] ||
	fail "expected 406 lines, got $(cat /proc/ktrace_leaks | wc -l)"
echo "del $pid3" > /proc/ktrace
[ "$(cat /proc/ktrace_leaks | wc -l)" = 6 ] || fail "del must forget the objects of that PID"
echo release > /proc/victim
[ -z "$(cat /proc/ktrace_leaks)" ] || fail "the list should be empty after release"
pass

step=5 title="自己的 tracepoint"
E=$T/events/ktrace/ktrace_alloc
[ -d $E ] || fail "there is no event ktrace:ktrace_alloc"
echo "size == 100" > $E/filter || fail "the event has no field 'size'"
echo > $T/trace
echo 1 > $T/tracing_on
echo 1 > $E/enable
pid4=$(user/run one 2)
echo 0 > $E/enable
n=$(grep -c "ktrace_alloc: pid=$pid4 ptr=.* size=100 caller=one_round" $T/trace)
total=$(grep -c "ktrace_alloc:" $T/trace)
[ "$n" = 8 ] && [ "$total" = 8 ] ||
	fail "expected 8 events with size=100, got $n of $total" "$(grep ktrace_alloc $T/trace)"
echo 0 > $E/filter
echo release > /proc/victim
pass

step=6 title="漏掉的要报告，压力下能卸载"
rmmod ktrace || fail "rmmod failed"
insmod ktrace.ko maxactive=1 || fail "insmod maxactive=1 failed"
user/run stress 2000 > p1 &
user/run stress 2000 > p2 &
wait
missed=$(sed -n 's/^missed \([0-9]*\)$/\1/p' /proc/ktrace)
[ -n "$missed" ] || fail "/proc/ktrace has no 'missed N' line" "$(cat /proc/ktrace)"
for p in $(cat p1 p2); do
	got=$(line $p | awk '{print $4}')
	[ "$got" -le 12000 ] && [ $((got + missed)) -ge 12000 ] ||
		fail "pid $p: counted $got of 12000, but missed says only $missed"
done
for i in 1 2 3; do
	user/run stress 0 > /dev/null 2>&1 &
	s1=$!
	user/run stress 0 > /dev/null 2>&1 &
	s2=$!
	sleep 1
	rmmod ktrace || fail "rmmod under load failed"
	sleep 1
	kill $s1 $s2
	wait $s1 $s2 2>/dev/null
	echo release > /proc/victim
	insmod ktrace.ko || fail "cannot load it again"
done
pid=$(user/run one 5)
expect $pid "allocs 30 bytes 4560 frees 20 live 10 live_bytes 1780"
rmmod ktrace || fail "rmmod failed"
pass
