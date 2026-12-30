# Runs inside the VM. $1 = case 1..5, $2 = crash (the original driver) or fixed.
n=$1
mode=$2
dmesg -n 1
case $n in
1) cmd="status 7" ;;
2) cmd="rename 7" ;;
3) cmd="session" ;;
4) cmd="flush" ;;
5) cmd="calib 2" ;;
esac
bad='Internal error|Unable to handle|WARNING:|BUG'

if [ "$mode" = crash ]; then
	insmod evidence/faulty.ko || exit 3
	sh -c "echo $cmd > /proc/faulty" 2>/dev/null
	if [ "$n" = 5 ]; then
		cat /proc/faulty > /dev/null &
		sleep 2
		awk '/^State/ {print $2}' /proc/$!/status > state5
	fi
	dmesg > report$n.log
	exit 0
fi

fail() {
	echo "    $1"
	dmesg > fixed$n.log
	grep -E -m3 "$bad|faulty:" fixed$n.log | sed 's/^/    /'
	exit 1
}
send() { sh -c "echo $1 > /proc/faulty" 2>/dev/null; }
objects() { awk '$1 == "kmalloc-64" {print $2}' /proc/slabinfo; }
clean() { ! dmesg | grep -qE "$bad"; }
said() { dmesg | grep -q "faulty: $1"; }

insmod faulty.ko || fail "insmod failed"
case $n in
1)	send "status 7" && fail "status 7: there is no channel 7, the write should fail"
	clean || fail "status 7 still crashes"
	send "status 1" || fail "status 1 should work"
	said "channel 1 limit 200" || fail "status 1: expected 'channel 1 limit 200'" ;;
2)	send "rename 7" && fail "rename 7: there is no label 7, the write should fail"
	clean || fail "rename 7 still crashes"
	send "rename 2" || fail "rename 2 should work"
	grep -q "label in2 " /proc/faulty || fail "rename 2: channel 0 should be called in2" ;;
3)	for i in 1 2 3; do send session || fail "session failed"; done
	clean || fail "session still crashes"
	said "audit: 3 sessions closed" || fail "expected 'audit: 3 sessions closed'" ;;
4)	send flush || fail "flush failed"
	clean || fail "flush still crashes"
	said "flushed 150 bytes" || fail "expected 'flushed 150 bytes'"
	send flush || fail "the second flush failed"
	clean || fail "the second flush crashes"
	# 1000 more rounds of 5 items: a fix that no longer frees them shows here
	before=$(objects)
	i=0
	while [ $i -lt 1000 ]; do echo flush > /proc/faulty; i=$((i + 1)); done
	more=$(($(objects) - before))
	[ $more -lt 2500 ] || fail "1000 flushes left $more more objects in kmalloc-64: are the items still freed?" ;;
5)	send "calib 2" && fail "calib 2: mode 2 has no table, the write should fail"
	clean || fail "calib 2 still crashes"
	cat /proc/faulty > out5 &
	sleep 2
	[ -e /proc/$! ] && grep -q '^State:.*D' /proc/$!/status &&
		fail "cat /proc/faulty is stuck: who still holds the lock?"
	send "calib 1" || fail "calib 1 should work"
	grep -q "scale 20" /proc/faulty || fail "calib 1: expected scale 20" ;;
esac
rmmod faulty || fail "rmmod failed"
clean || fail "the kernel complained during rmmod"
exit 0
