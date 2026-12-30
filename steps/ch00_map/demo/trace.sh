#!/bin/sh
# Runs inside the VM, from the folder that run.sh prepared (mounted on /mnt).
# Writes trace-miss.txt and trace-hit.txt.
T=/sys/kernel/tracing
mount -t tracefs tracefs $T 2>/dev/null
insmod mynvme.ko || exit 1
mkdir -p /tmp/disk
mount -t ext4 -o noatime /dev/mynvme0n1 /tmp/disk || exit 1
echo "mounted: $(grep /tmp/disk /proc/mounts)"

# somebody else who wants CPU 1, so that the sleeping reader is replaced
taskset 2 sh -c 'while :; do :; done' &
busy=$!

echo 0 > $T/tracing_on
echo 2 > $T/tracing_cpumask		# CPU 1 only
# only these functions appear in the graph; the order is not important
: > $T/set_ftrace_filter
for f in __arm64_sys_read vfs_read ext4_file_read_iter filemap_read \
	page_cache_sync_ra filemap_alloc_folio_noprof filemap_add_folio \
	ext4_readahead ext4_mpage_readpages ext4_map_blocks \
	blk_mq_submit_bio __blk_flush_plug mynvme_queue_rq dma_map_sg_attrs \
	io_schedule \
	mynvme_irq mynvme_complete_rq dma_unmap_sg_attrs blk_mq_end_request \
	folio_end_read try_to_wake_up; do
	echo "$f" >> $T/set_ftrace_filter || echo "cannot trace $f"
done
# the timer interrupts 250 times a second; they are not part of this story
echo 'name != "arch_timer"' > $T/events/irq/irq_handler_entry/filter
echo function_graph > $T/current_tracer
echo funcgraph-proc > $T/trace_options
for e in syscalls/sys_enter_read syscalls/sys_exit_read \
	sched/sched_switch sched/sched_waking irq/irq_handler_entry \
	block/block_rq_issue block/block_rq_complete \
	mynvme/mynvme_setup mynvme/mynvme_complete; do
	echo 1 > $T/events/$e/enable || echo "no event $e"
done

./readit /tmp/disk/hello.txt
cat $T/trace > trace-miss.txt
echo > $T/trace
./readit /tmp/disk/hello.txt cached
cat $T/trace > trace-hit.txt

kill $busy
umount /tmp/disk
rmmod mynvme
