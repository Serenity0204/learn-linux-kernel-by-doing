# Runs inside the VM with an ext4 disk on /dev/vda (see the chapter).
# Watches one file go through the page cache and the block layer.
mkdir -p /tmp/d
mount -t ext4 /dev/vda /tmp/d || exit 1
T=/sys/kernel/tracing

show() {	# show <title> <lines>: print the trace collected so far, then clear it
	echo "--- $1"
	grep -v '^#' $T/trace | head -$2
	echo > $T/trace
}

echo "scheduler: $(cat /sys/block/vda/queue/scheduler), hardware queues: $(ls /sys/block/vda/mq | wc -l)"
for e in bio_queue bio_backmerge getrq plug unplug rq_insert rq_issue rq_complete; do
	echo 1 > $T/events/block/block_$e/enable
done
sync
echo > $T/trace

grep -E '^(Dirty|Writeback):' /proc/meminfo
dd if=/dev/zero of=/tmp/d/f bs=4k count=64 2> /dev/null
echo "after writing 256 KiB:"
grep -E '^(Dirty|Writeback):' /proc/meminfo
echo > $T/trace

sync
show "sync" 60

echo 3 > /proc/sys/vm/drop_caches
echo > $T/trace
cat /tmp/d/f > /dev/null
show "read with a cold cache" 12

dd if=/dev/zero of=/tmp/d/f bs=4k count=1 conv=notrunc,fsync 2> /dev/null
show "write 4 KiB and fsync" 40

echo 0 > $T/events/block/enable
cat /tmp/d/f > /dev/null
echo 4 > $T/max_graph_depth
echo vfs_read > $T/set_graph_function
echo function_graph > $T/current_tracer
echo > $T/trace
dd if=/tmp/d/f of=/dev/null bs=4k count=1 2> /dev/null
echo "--- read() from the page cache"
grep -v '^#' $T/trace | grep -m1 -A30 'vfs_read'
echo nop > $T/current_tracer
umount /tmp/d
