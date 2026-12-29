# Runs inside the VM, from the build folder. $1 = the last step to test.
last=${1:-7}
bad=0
dev=/sys/bus/pci/devices/0000:00:05.0
dbg=/sys/kernel/debug/mynvme/0000:00:05.0
: > kernel.log
rm -f stuck

fail() { echo "    $*"; return 1; }

# keep every message, but let each check look only at its own
new_log() { dmesg -c >> kernel.log; }

unload() {
	[ ! -d /sys/module/mynvme ] || rmmod mynvme ||
		fail "rmmod mynvme 失败"
}

# load [parameters]; insmod succeeds even when probe fails
load() {
	unload || return 1
	new_log
	insmod mynvme.ko "$@" || fail "insmod mynvme.ko $* 失败"
}

bound() { [ "$(basename "$(readlink $dev/driver)")" = mynvme ]; }

load_bound() {
	load "$@" && bound && return 0
	fail "insmod 之后设备没有绑定到 mynvme（应有链接 $dev/driver）。日志："
	dmesg | grep mynvme | tail -5 | sed 's/^/      /'
	return 1
}

load_refused() {
	load "$@" || return 1
	! bound || fail "$*：probe 应该失败，设备却绑定上了 mynvme" || return 1
	dmesg | grep -q 'mynvme 0000' ||
		fail "$*：probe 失败了，但驱动没有用 dev_err 说明原因"
}

# reg <offset>: what the hardware says, whether a driver is bound or not
reg() {
	if [ -e $dev/driver ]; then
		./user/reg "$1"
	else
		echo 1 > $dev/enable
		./user/reg "$1"
		echo 0 > $dev/enable
	fi
}

is() {	# is <what> <expected> <actual>
	[ "$2" = "$3" ] || fail "$1：应为 $2，实际 $3"
}

step1() {
	load_bound || return 1
	[ -r $dbg/info ] || fail "缺少 $dbg/info" || return 1
	lo=$(reg 0x0); hi=$(reg 0x4)
	is "info 里的 cap（对照直接读 BAR0 偏移 0x0）" "0x${hi#0x}${lo#0x}" \
		"$(awk '$1 == "cap" { print $2 }' $dbg/info)" || return 1
	is "info 里的 vs（对照直接读 BAR0 偏移 0x8）" "$(reg 0x8)" \
		"$(awk '$1 == "vs" { print $2 }' $dbg/info)" || return 1
	unload || return 1
	load_bound || fail "rmmod 之后第二次加载失败" || return 1
	load_refused inject=gone || return 1
	unload
}

now() { cut -d' ' -f1 /proc/uptime | tr -d .; }	# in units of 10 ms

disabled() {	# disabled <when>
	cc=$(reg 0x14); csts=$(reg 0x1c)
	[ $((cc & 1)) = 0 ] || fail "$1：CC.EN 应为 0，实际 CC=$cc" || return 1
	[ $((csts & 1)) = 0 ] || fail "$1：CSTS.RDY 应为 0，实际 CSTS=$csts"
}

step2() {
	unload || return 1
	# what a previous owner can leave behind
	echo 1 > $dev/enable
	./user/fw > fw.log
	echo 0 > $dev/enable
	is "准备工作：user/fw 之后的 CSTS" 0x00000002 "$(reg 0x1c)" || return 1

	load_bound || { fail "控制器事先被弄成了 CSTS=0x2：probe 先停用它了吗？"; return 1; }
	is "CC（偏移 0x14）" 0x00460001 "$(reg 0x14)" || return 1
	is "CSTS（偏移 0x1c；0x2 表示没有先停用就写了 EN=1）" \
		0x00000001 "$(reg 0x1c)" || return 1
	is "AQA（偏移 0x24）" 0x001f001f "$(reg 0x24)" || return 1
	for r in "ASQ 0x28 0x2c" "ACQ 0x30 0x34"; do
		set -- $r
		lo=$(reg $2); hi=$(reg $3)
		[ $((lo | hi)) != 0 ] || fail "$1 是 0，没有写队列地址" || return 1
		[ $((lo & 0xfff)) = 0 ] || fail "$1 应按 4 KiB 对齐，实际低 32 位 $lo" || return 1
	done
	unload || return 1
	disabled "rmmod 之后" || return 1

	load_refused inject=badasq || return 1
	disabled "badasq：probe 失败之后" || return 1
	unload || return 1

	t0=$(now)
	load_refused inject=noready || return 1
	t=$(( $(now) - t0 ))
	[ $t -ge 700 ] && [ $t -lt 3000 ] ||
		fail "noready：应按 CAP.TO 等约 8 秒再放弃，实际 $((t / 100)) 秒" || return 1
	unload
}

cmd() {	# cmd "opcode cdw10 [count]" <expected outcome>
	echo "$1" > $dbg/admin_cmd || fail "写 admin_cmd（$1）失败" || return 1
	is "命令 $1 的结果" "$2" "$(cat $dbg/admin_cmd)"
}

step3() {
	load_bound || return 1
	cmd "0x0a 7" "status=0x0 result=0x30003 ok=1" || return 1
	# 32 entries: the queues wrap around three times
	cmd "0x0a 7 100" "status=0x0 result=0x30003 ok=100" || return 1
	cmd "0x7f 0" "status=0x4001 result=0x0 ok=0" || return 1
	cmd "0x0a 7" "status=0x0 result=0x30003 ok=1" || return 1

	load_bound inject=nodb || return 1
	err=$( { echo "0x0a 7" > $dbg/admin_cmd; } 2>&1 ) &&
		{ fail "nodb：门铃丢了，命令却成功了"; return 1; }
	case $err in
	*"timed out"*) ;;
	*) fail "nodb：应返回 ETIMEDOUT（Connection timed out），实际：$err"; return 1 ;;
	esac
	disabled "nodb：超时之后" || return 1
	t0=$(now)
	( echo "0x0a 7" > $dbg/admin_cmd ) 2>/dev/null &&
		{ fail "nodb：超时之后这个队列应当不再收命令"; return 1; }
	[ $(( $(now) - t0 )) -lt 300 ] ||
		fail "nodb：超时之后的命令应立刻失败，而不是再等一次超时" || return 1
	unload
}

id_of() { sed -n "s/^$1 *//p" $dbg/id; }

step4() {
	load_bound || return 1
	[ -r $dbg/id ] || fail "缺少 $dbg/id" || return 1
	# vm.conf gives the serial number; disk.img is the file behind the disk
	is "id 里的 sn" lkd0001 "$(id_of sn)" || return 1
	is "id 里的 mn" "QEMU NVMe Ctrl" "$(id_of mn)" || return 1
	is "id 里的 nsze（磁盘映像大小 / 512）" \
		$(($(stat -c %s disk.img) / 512)) "$(id_of nsze)" || return 1
	is "id 里的 lba_size" 512 "$(id_of lba_size)" || return 1
	is "id 里的 mdts" 7 "$(id_of mdts)" || return 1
	is "id 里的 max_bytes（MDTS 允许 512 KiB，我们自己限制到 256 KiB）" \
		262144 "$(id_of max_bytes)" || return 1
	is "id 里的 vwc" 1 "$(id_of vwc)" || return 1
	unload
}

disk=/dev/mynvme0n1
# scratch files and the helper go to RAM: the shared folder is slow
mkdir -p /tmp/t
cp user/odirect /tmp/t/

# disk <lba> <blocks>: what is in the file behind the disk, read without the driver
on_disk() { dd if=disk.img bs=512 skip=$1 count=$2 2>/dev/null; }

# xfer read|write <lba> <blocks> <offset in the first page> <file>
# Through debugfs in step 5; from step 6 on the same cases go through the
# block device.
xfer() {
	if [ ! -e $dbg/io ]; then
		/tmp/t/odirect $1 $disk $2 $3 $4 $5
	elif [ $1 = write ]; then
		cat $5 > $dbg/data && echo "write $2 $3 $4" > $dbg/io
	else
		echo "read $2 $3 $4" > $dbg/io && cat $dbg/data > $5
	fi
}

# "lba blocks offset": one page, two pages, a PRP list; with and without an
# offset into the first page
cases="100,1,0 103,1,512 200,8,0 216,8,512 300,16,0 320,16,2048 400,128,0
600,128,4 1000,512,0 2000,511,3584"

prp_cases() {
	for c in $cases; do
		set -- $(echo $c | tr , ' ')
		what="扇区 $1 起 $2 个扇区，缓冲区页内偏移 $3"
		head -c $(($2 * 512)) /dev/urandom > /tmp/t/w.bin
		xfer write $1 $2 $3 /tmp/t/w.bin || fail "写（$what）失败" || return 1
		on_disk $1 $2 | cmp -s - /tmp/t/w.bin ||
			fail "写（$what）报告成功，disk.img 里的内容却不对" || return 1
		on_disk $(($1 - 1)) 1 | cmp -s -n 512 - /dev/zero &&
			on_disk $(($1 + $2)) 1 | cmp -s -n 512 - /dev/zero ||
			fail "写（$what）改动了范围之外的扇区" || return 1

		# read something the driver has never written
		lba=$(($1 + 10000))
		head -c $(($2 * 512)) /dev/urandom > /tmp/t/r.bin
		dd if=/tmp/t/r.bin of=disk.img bs=512 seek=$lba conv=notrunc 2>/dev/null
		rm -f /tmp/t/got.bin
		xfer read $lba $2 $3 /tmp/t/got.bin || fail "读（$what）失败" || return 1
		cmp -s /tmp/t/r.bin /tmp/t/got.bin || fail "读（$what）拿到的数据不对" || return 1
	done
}

step5() {
	# the earlier steps and runs must not leave data behind
	dd if=/dev/zero of=disk.img bs=1M count=16 conv=notrunc 2>/dev/null
	load_bound || return 1
	# the start of step 6 has neither: there the block layer owns the queues
	if [ ! -e $dbg/io ] && [ ! -b $disk ] && [ $last -ge 6 ]; then
		unload
		return 3
	fi
	[ -e $dbg/io ] || [ -b $disk ] || fail "缺少 $dbg/io" || return 1
	prp_cases || return 1

	# what was written is still there for the next driver
	head -c 4096 /dev/urandom > /tmp/t/w.bin
	xfer write 5000 8 0 /tmp/t/w.bin || return 1
	load_bound || fail "rmmod 之后第二次加载失败（I/O 队列删掉了吗？）" || return 1
	xfer read 5000 8 0 /tmp/t/got.bin && cmp -s /tmp/t/w.bin /tmp/t/got.bin ||
		fail "重新加载之后读到的数据不对" || return 1

	# the next two need the step 5 debugfs file: the block layer does not
	# let out-of-range requests through, and it waits 30 s for a completion
	[ -e $dbg/io ] || { unload; return; }
	end=$(($(stat -c %s disk.img) / 512))
	echo "read $end 1" > $dbg/io 2>/dev/null &&
		{ fail "读超出容量的扇区应当失败"; return 1; }
	st=$(sed 's/status=//' $dbg/io)
	is "超出容量时的状态码（LBA Out of Range）" 128 $((st & 0x7ff)) || return 1
	xfer read 5000 8 0 /tmp/t/got.bin && cmp -s /tmp/t/w.bin /tmp/t/got.bin ||
		fail "一次失败的命令之后，正常的读应当照常工作" || return 1

	load_bound inject=noiodb || return 1
	err=$( { echo "read 0 1" > $dbg/io; } 2>&1 ) &&
		{ fail "noiodb：I/O 队列的门铃丢了，读却成功了"; return 1; }
	case $err in
	*"timed out"*) ;;
	*) fail "noiodb：应返回 ETIMEDOUT（Connection timed out），实际：$err"; return 1 ;;
	esac
	disabled "noiodb：I/O 超时之后（解除映射之前就要停掉控制器）" || return 1
	unload
}

qattr() { cat /sys/block/mynvme0n1/queue/$1; }

# interrupts the queues have had so far, on all CPUs
irqs() {
	awk '$NF ~ /^mynvme0q/ { for (i = 2; i <= NF; i++)
		if ($i ~ /^[0-9]+$/) n += $i; else break } END { print n + 0 }' \
		/proc/interrupts
}

flushes() { awk '{ print $16 }' /sys/block/mynvme0n1/stat; }

# Data still only in the page cache when the driver is removed has to reach the
# disk: del_gendisk() writes it back, and that needs working queues.
unbind_dirty() {
	load_bound || return 1
	head -c 1048576 /dev/urandom > /tmp/t/dirty.bin
	# an open file keeps close() from writing it back early
	exec 3<> $disk
	cat /tmp/t/dirty.bin >&3 || { exec 3>&-; fail "缓冲写失败"; return 1; }
	# a wrong order in remove() hangs here: do not hang the test with it
	sh -c 'echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/unbind' >/dev/null 2>&1 &
	n=0
	while [ -d /proc/$! ]; do
		n=$((n + 1))
		[ $n -lt 200 ] || { touch stuck; fail "unbind 卡住了 20 秒：del_gendisk 在等永远不会完成的请求。remove 里是不是先删了队列或中断？"; return 1; }
		sleep 0.1
	done
	exec 3>&-
	echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/bind
	on_disk 0 2048 | cmp -s - /tmp/t/dirty.bin ||
		fail "unbind 之前写的数据没有写到盘上（remove 的顺序：先 del_gendisk，再删队列）"
}

# Keeps reading or writing until the disk fails; records that it got going.
hammer() {	# hammer read|write <lba> <name>
	while /tmp/t/odirect $1 $disk $2 128 0 $3.bin 2>/dev/null; do
		echo >> $3.count
	done
}

unbind_under_io() {
	load_bound || return 1
	rm -f /tmp/t/h[1-4]*
	head -c 65536 /dev/urandom > /tmp/t/h1.bin; cp /tmp/t/h1.bin /tmp/t/h3.bin
	hammer write 40000 /tmp/t/h1 & hammer read 40000 /tmp/t/h2 &
	hammer write 41000 /tmp/t/h3 & hammer read 41000 /tmp/t/h4 &
	n=0
	while [ ! -s /tmp/t/h1.count ] || [ ! -s /tmp/t/h2.count ] ||
	      [ ! -s /tmp/t/h3.count ] || [ ! -s /tmp/t/h4.count ]; do
		n=$((n + 1))
		[ $n -lt 100 ] || { fail "后台读写没有跑起来"; return 1; }
		sleep 0.1
	done
	echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/unbind ||
		fail "unbind 失败" || return 1
	wait
	[ ! -e /sys/block/mynvme0n1 ] ||
		fail "unbind 之后磁盘还在（del_gendisk 调用了吗？）" || return 1
	echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/bind ||
		fail "unbind 之后重新 bind 失败" || return 1
	[ -b $disk ] || fail "重新 bind 之后没有 $disk" || return 1
}

step6() {
	load_bound || return 1
	[ -b $disk ] || fail "缺少块设备 $disk" || return 1
	sectors=$(($(stat -c %s disk.img) / 512))
	is "磁盘大小（扇区）" $sectors "$(cat /sys/block/mynvme0n1/size)" || return 1
	is "queue/logical_block_size" 512 "$(qattr logical_block_size)" || return 1
	is "queue/max_hw_sectors_kb" 256 "$(qattr max_hw_sectors_kb)" || return 1
	is "queue/max_segments" 64 "$(qattr max_segments)" || return 1
	is "queue/virt_boundary_mask" 4095 "$(qattr virt_boundary_mask)" || return 1
	is "queue/write_cache" "write back" "$(qattr write_cache)" || return 1

	i0=$(irqs)
	head -c 8388608 /dev/urandom > /tmp/t/big.bin
	dd if=/tmp/t/big.bin of=$disk bs=1M oflag=direct 2>/dev/null ||
		fail "写 8 MiB 失败" || return 1
	on_disk 0 16384 | cmp -s - /tmp/t/big.bin ||
		fail "写 8 MiB 报告成功，disk.img 里的内容却不对" || return 1
	echo 3 > /proc/sys/vm/drop_caches
	dd if=$disk bs=1M count=8 iflag=direct 2>/dev/null | cmp -s - /tmp/t/big.bin ||
		fail "读回的 8 MiB 和写入的不一致" || return 1
	# through the page cache: many small segments per request
	cmp -s -n 8388608 $disk /tmp/t/big.bin ||
		fail "经过页缓存读回的 8 MiB 和写入的不一致" || return 1
	[ $(irqs) -gt $i0 ] ||
		fail "/proc/interrupts 里 mynvme0q1 的次数没有增加" || return 1

	# 12 sectors at a time: nothing is a multiple of a page
	dd if=/tmp/t/big.bin of=$disk bs=6144 count=200 seek=3000 oflag=direct 2>/dev/null &&
		dd if=$disk bs=6144 count=200 skip=3000 iflag=direct 2>/dev/null |
		cmp -s -n 1228800 - /tmp/t/big.bin ||
		fail "bs=6144 的直接读写不一致" || return 1

	f0=$(flushes)
	dd if=/tmp/t/big.bin of=$disk bs=4k count=1 conv=fsync 2>/dev/null ||
		fail "fsync 失败" || return 1
	[ $(flushes) -gt $f0 ] || fail "fsync 之后没有 flush 请求" || return 1

	# a file system
	mkdir -p m
	mke2fs $disk > mke2fs.log 2>&1 || fail "mke2fs 失败" || return 1
	mount -t ext4 $disk m || fail "挂载失败" || return 1
	cp /tmp/t/big.bin m/big && sync || { umount m; fail "往文件系统里写失败"; return 1; }
	rmmod mynvme 2>/dev/null &&
		{ fail "文件系统挂载着，rmmod 却成功了"; return 1; }
	umount m || fail "umount 失败" || return 1
	load_bound || return 1
	mount -t ext4 $disk m || fail "重新加载之后挂载失败" || return 1
	cmp -s m/big /tmp/t/big.bin; same=$?
	umount m
	[ $same = 0 ] || fail "重新加载之后文件内容变了" || return 1

	unbind_dirty || return 1
	# remove the driver while four processes are using the disk
	for round in 1 2 3; do
		unbind_under_io || return 1
	done
	unload
}

# the hardware queue (mq/N) of CPU $1
hctx_of() {
	for d in /sys/block/mynvme0n1/mq/*; do
		tr -d ' ' < $d/cpu_list | tr , '\n' | grep -qx $1 &&
			{ basename $d; return; }
	done
}

# "queue-name cpu count" for every mynvme interrupt and CPU
irq_table() {
	awk -v n=$(nproc) '$NF ~ /^mynvme0q/ {
		for (c = 0; c < n; c++) print $NF, c, $(c + 2) }' /proc/interrupts
}

# queues <n>: n hardware queues with their interrupts, and every CPU in one
queues() {
	is "mq 目录的个数" $1 "$(ls /sys/block/mynvme0n1/mq | wc -l)" || return 1
	is "mynvme0q* 中断的个数" $1 \
		"$(grep -c ' mynvme0q' /proc/interrupts)" || return 1
	all=$(cat /sys/block/mynvme0n1/mq/*/cpu_list | tr , '\n' | tr -d ' ' |
		sort -n | tr '\n' ' ')
	is "各个 mq/*/cpu_list 合起来（每个 CPU 恰好出现一次）" \
		"$(seq 0 $(($(nproc) - 1)) | tr '\n' ' ')" "$all"
}

# One direct read on each CPU: only the interrupt of that CPU's queue may move,
# and it is counted on a CPU of that queue (the same one if the queue has only
# one CPU; an interrupt goes to one CPU of its mask).
per_cpu_irq() {
	for c in $(seq 0 $(($(nproc) - 1))); do
		h=$(hctx_of $c)
		q=mynvme0q$((h + 1))
		irq_table > irq0
		taskset $(printf %x $((1 << c))) \
			dd if=$disk of=/dev/null bs=4k count=50 iflag=direct 2>/dev/null ||
			fail "在 CPU $c 上读失败" || return 1
		irq_table > irq1
		# busybox diff has no plain format: compare with awk
		moved=$(awk 'NR == FNR { old[$1, $2] = $3; next }
			old[$1, $2] != $3 { print $1, $2 }' irq0 irq1)
		set -- $moved
		[ $# = 2 ] && [ $1 = $q ] ||
			fail "在 CPU $c 上读：应当只有 $q 的次数增加，实际变化的是（队列 CPU）：$moved" ||
			return 1
		tr -d ' ' < /sys/block/mynvme0n1/mq/$h/cpu_list | tr , '\n' |
			grep -qx $2 ||
			fail "在 CPU $c 上读：$q 的中断到了 CPU $2，它不归这个队列" || return 1
	done
}

parallel_io() {
	for c in $(seq 0 $(($(nproc) - 1))); do
		head -c 1048576 /dev/urandom > /tmp/t/p$c.bin
		taskset $(printf %x $((1 << c))) dd if=/tmp/t/p$c.bin of=$disk bs=64k \
			seek=$((c * 16)) oflag=direct 2>/dev/null &
	done
	wait
	for c in $(seq 0 $(($(nproc) - 1))); do
		on_disk $((c * 2048)) 2048 | cmp -s - /tmp/t/p$c.bin ||
			fail "CPU $c 并发写入的数据不对" || return 1
	done
}

step7() {
	load_bound || return 1
	queues $(nproc) || return 1
	per_cpu_irq || return 1
	parallel_io || return 1

	# fewer queues than CPUs: several CPUs share one
	load_bound io_queues=2 || return 1
	queues 2 || return 1
	per_cpu_irq || return 1
	parallel_io || return 1
	unload
}

check() {	# check <step> <title> <function>
	[ "$last" -ge "$1" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	out=$($3 2>&1)
	case $? in
	0) echo "✓ 第 $1 步：$2" ;;
	3) echo "- 第 $1 步：这次跳过（它的用例要等 $disk 出现后经块设备重做）" ;;
	*) echo "✗ 第 $1 步：$2"; bad=1 ;;
	esac
	[ -z "$out" ] || echo "$out"
}

check 1 "找到卡、映射 BAR0、读出 CAP 和 VS" step1
check 2 "停用再启用控制器，出错时能放弃" step2
check 3 "admin 队列：发命令、收完成" step3
check 4 "Identify：问清控制器和 namespace" step4
check 5 "I/O 队列与 PRP：读写扇区" step5
check 6 "blk-mq：/dev/mynvme0n1" step6
check 7 "MSI-X：每个 CPU 一对队列" step7

# after a hang in remove(), rmmod would hang too
[ -e stuck ] || unload >/dev/null
new_log
if grep -Eq 'BUG:|WARNING:|Oops|Call trace' kernel.log; then
	echo "✗ 内核日志里有 warning 或 oops："
	grep -E -A5 'BUG:|WARNING:|Oops|Call trace' kernel.log | head -20
	bad=1
fi
exit $bad
