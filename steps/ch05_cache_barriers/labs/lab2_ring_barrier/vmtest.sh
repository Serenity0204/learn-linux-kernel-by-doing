# Runs inside the VM: KCSAN on, the ring for a few rounds, the kernel log to kcsan.log.
mount -t debugfs none /sys/kernel/debug 2>/dev/null
echo on > /sys/kernel/debug/kcsan || exit 1
# look at one access in 200 (default: 4000), so that a few seconds are enough
echo 200 > /sys/module/kcsan/parameters/skip_watch
dmesg -c > /dev/null
: > kcsan.log
# KCSAN reports a pair of functions at most once in 3 seconds, and both races of
# this ring are between ring_push() and ring_pop(). So: rounds of 3 seconds, until
# both kinds of report are there, or 3 rounds have shown none, or 10 rounds.
for round in 1 2 3 4 5 6 7 8 9 10; do
	insmod lkdring.ko ms=3100 || exit 1
	rmmod lkdring
	dmesg -c >> kcsan.log
	grep -q 'write (reordered)' kcsan.log && grep -q 'read (reordered)' kcsan.log && break
	[ $round -ge 3 ] && ! grep -q 'BUG: KCSAN' kcsan.log && break
done
true	# the loop must not decide the exit status
