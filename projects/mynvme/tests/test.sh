# Runs inside the VM, from the build folder. $1 = the last step to test, or
# "swiotlb" for the second boot of step 10 (see vm.conf).
last=${1:-10}
[ "$last" = swiotlb ] && { mode=swiotlb; last=10; } || mode=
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

# --- step 8: timeouts and reset ----------------------------------------------

running() { [ -d /proc/$1 ] && ! grep -q '^State:.Z' /proc/$1/status 2>/dev/null; }

# within <seconds> <command...>: like running it, but a command that does not
# come back is reported instead of hanging the test
within() {
	limit=$(($1 * 10)); shift
	# a command that hangs must not keep open the pipe that check() reads
	"$@" > /tmp/t/within.out 2>&1 &
	pid=$!
	n=0
	while [ -d /proc/$pid ] && ! grep -q '^State:.Z' /proc/$pid/status 2>/dev/null; do
		n=$((n + 1))
		[ $n -lt $limit ] ||
			{ touch stuck; cat /tmp/t/within.out
			  fail "$((limit / 10)) 秒后还没返回：$*"; return 2; }
		sleep 0.1
	done
	wait $pid; r=$?
	cat /tmp/t/within.out
	return $r
}

logged() { dmesg | grep -q "$1" || fail "内核日志里应当有 \"$1\""; }

# rd <file>: 64 KiB from sector 3000, one command for the driver
rd() { dd if=$disk of=$1 bs=64k count=1 skip=24 iflag=direct 2>/dev/null; }
wr() { dd if=$1 of=$disk bs=64k seek=24 oflag=direct 2>/dev/null; }

# a load with a short I/O timeout and known data at sector 3072
load8() {
	load_bound "$@" || return 1
	[ -e $dbg/drop ] || fail "缺少 $dbg/drop" || return 1
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	head -c 65536 /dev/urandom > /tmp/t/k.bin
	within 20 wr /tmp/t/k.bin || fail "写失败" || return 1
}

# slow_read <what>: the read has to wait for a timeout and then deliver
slow_read() {
	rm -f /tmp/t/got.bin
	t0=$(now)
	within 30 rd /tmp/t/got.bin || fail "$1：读失败" || return 1
	t=$(($(now) - t0))
	[ $t -ge 150 ] ||
		fail "$1：应当等到超时（约 2 秒）才完成，实际 $t0 起只用了 $((t * 10)) 毫秒，故障没有注入进去" ||
		return 1
	cmp -s /tmp/t/k.bin /tmp/t/got.bin || fail "$1：读回的数据不对"
}

# Writes and reads back its own area again and again until /tmp/t/stop exists.
looper() {	# looper <n>
	head -c 65536 /dev/urandom > /tmp/t/l$1.bin
	while [ ! -e /tmp/t/stop ]; do
		/tmp/t/odirect write $disk $((20000 + $1 * 200)) 128 0 /tmp/t/l$1.bin &&
		/tmp/t/odirect read $disk $((20000 + $1 * 200)) 128 0 /tmp/t/l$1.out &&
		cmp -s /tmp/t/l$1.bin /tmp/t/l$1.out || { echo >> /tmp/t/l$1.bad; break; }
		echo >> /tmp/t/l$1.count
	done
}

loopers() {
	rm -f /tmp/t/stop /tmp/t/l[1-4].*
	pids=
	for n in 1 2 3 4; do
		looper $n > /dev/null 2>&1 &
		pids="$pids $!"
	done
	n=0
	while [ ! -s /tmp/t/l1.count ] || [ ! -s /tmp/t/l2.count ] ||
	      [ ! -s /tmp/t/l3.count ] || [ ! -s /tmp/t/l4.count ]; do
		n=$((n + 1))
		[ $n -lt 200 ] || { fail "后台读写没有跑起来"; return 1; }
		sleep 0.1
	done
}

wait_log() {	# wait_log <seconds> <text>
	n=0
	until dmesg | grep -q "$2"; do
		n=$((n + 1))
		[ $n -lt $(($1 * 10)) ] || { fail "等了 $1 秒，日志里没有 \"$2\""; return 1; }
		sleep 0.1
	done
}

# the loopers have to end by themselves (an error) or because of /tmp/t/stop
wait_loopers() {
	n=0
	for p in $pids; do
		while running $p; do
			n=$((n + 1))
			[ $n -lt 400 ] ||
				{ touch stuck; fail "40 秒后读写进程还没结束：有请求永远没有完成"; return 1; }
			sleep 0.1
		done
	done
	wait
}

stop_loopers() {
	touch /tmp/t/stop
	wait_loopers
}

# the interrupt is lost, the command is not
case_noirq() {
	load8 || return 1
	new_log
	echo 1 > $dbg/noirq
	slow_read "noirq" || return 1
	logged "completion was in the CQ" || return 1
	! dmesg | grep -q 'reset done' ||
		fail "noirq：完成项就在 CQ 里，不该重置控制器" || return 1
	echo 1 > $dbg/noirq
	within 30 wr /tmp/t/k.bin || fail "noirq：写失败" || return 1
	unload
}

# one command is lost: abort, reset, send it again
case_drop() {
	load8 || return 1
	new_log
	echo 1 > $dbg/drop
	slow_read "drop=1" || return 1
	logged "mynvme 0000.*timeout" && logged "abort tag" && logged "reset done" ||
		return 1
	# and the controller works as before
	within 20 rd /tmp/t/got.bin && cmp -s /tmp/t/k.bin /tmp/t/got.bin ||
		fail "重置之后读不到正确的数据" || return 1
	echo 1 > $dbg/drop
	head -c 65536 /dev/urandom > /tmp/t/k.bin
	within 30 wr /tmp/t/k.bin || fail "drop=1：写失败" || return 1
	on_disk 3072 128 | cmp -s - /tmp/t/k.bin ||
		fail "drop=1：写报告成功，盘上的数据不对" || return 1
	unload
}

# a reset while four processes read and write: nobody may notice
case_drop_load() {
	load8 || return 1
	loopers || return 1
	for round in 1 2 3; do
		new_log
		echo 1 > $dbg/drop
		wait_log 30 "reset done" || return 1
		# let the requeued command go out first: losing it twice in a
		# row makes the driver give up
		sleep 1
	done
	stop_loopers || return 1
	for n in 1 2 3 4; do
		[ ! -e /tmp/t/l$n.bad ] ||
			fail "重置期间，进程 $n 的读写失败或数据不对" || return 1
		on_disk $((20000 + n * 200)) 128 | cmp -s - /tmp/t/l$n.bin ||
			fail "重置之后盘上进程 $n 的数据不对" || return 1
	done
	unload
}

dead() {	# dead <what>: the controller has been given up
	wait_log 20 "controller is dead" || return 1
	is "$1：放弃之后磁盘容量" 0 "$(cat /sys/block/mynvme0n1/size)" || return 1
	within 10 wr /tmp/t/k.bin &&
		{ fail "$1：放弃之后写盘却成功了"; return 1; }
	within 20 unload || fail "$1：rmmod 不成功" || return 1
	load_bound || fail "$1：重新加载失败" || return 1
}

# every command is lost: the reset does not help, so give up
case_drop_forever() {
	load8 || return 1
	new_log
	echo 1000000 > $dbg/drop
	within 30 rd /tmp/t/got.bin
	case $? in
	0) fail "所有命令都丢了，读却成功了"; return 1 ;;
	2) return 1 ;;
	esac
	logged "giving up" || return 1
	dead "drop=1000000" || return 1
	within 20 rd /tmp/t/got.bin && cmp -s /tmp/t/k.bin /tmp/t/got.bin ||
		fail "重新加载后读不到原来的数据" || return 1

	# the same with requests from four processes in flight
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	loopers || return 1
	new_log
	echo 1000000 > $dbg/drop
	wait_loopers || return 1
	dead "drop=1000000，四个进程在读写" || return 1
	unload
}

# the controller stops listening altogether
case_gone() {
	load8 || return 1
	new_log
	echo 1 > $dbg/gone
	within 40 rd /tmp/t/got.bin
	case $? in
	0) fail "gone：控制器不响应了，读却成功了"; return 1 ;;
	2) return 1 ;;
	esac
	dead gone || return 1
	unload
}

# An admin command times out while an I/O command is lost. The I/O timeout is
# far away: only giving up on the controller can end that read.
case_admin() {
	load8 inject=nodb || return 1
	echo 120000 > /sys/block/mynvme0n1/queue/io_timeout
	echo 1 > $dbg/drop
	rd /tmp/t/got.bin > /dev/null 2>&1 &
	reader=$!
	sleep 0.5
	( echo "0x0a 7" > $dbg/admin_cmd ) 2>/dev/null &&
		{ fail "nodb：admin 命令应当超时"; return 1; }
	n=0
	while [ -d /proc/$reader ] && ! grep -q '^State:.Z' /proc/$reader/status 2>/dev/null; do
		n=$((n + 1))
		[ $n -lt 150 ] || { touch stuck; fail "admin 超时停掉了控制器，在途的读却一直不结束"; return 1; }
		sleep 0.1
	done
	wait $reader && { fail "控制器已经停了，读却成功了"; return 1; }
	wait_log 10 "controller is dead" || return 1
	within 20 unload || return 1
}

# lost commands during probe (the partition scan) and during remove
case_probe_remove() {
	new_log
	within 60 load inject=noiodb io_timeout=2 ||
		fail "noiodb：insmod 没有返回" || return 1
	wait_log 20 "controller is dead" || return 1
	within 20 unload || return 1

	load8 || return 1
	new_log
	head -c 65536 /dev/urandom > /tmp/t/k.bin
	echo 1 > $dbg/drop
	wr /tmp/t/k.bin > /dev/null 2>&1 &
	writer=$!
	sleep 0.3
	within 40 sh -c 'echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/unbind' ||
		fail "有一条丢掉的命令时，unbind 不返回" || return 1
	wait $writer || fail "unbind 期间重置后重发的写应当成功" || return 1
	on_disk 3072 128 | cmp -s - /tmp/t/k.bin ||
		fail "unbind 之后盘上的数据不对" || return 1
	echo 0000:00:05.0 > /sys/bus/pci/drivers/mynvme/bind
	within 20 unload || return 1
}

step8() {
	case_noirq || return 1
	case_drop || return 1
	case_drop_load || return 1
	case_drop_forever || return 1
	case_gone || return 1
	case_admin || return 1
	case_probe_remove || return 1
}

# --- step 9: polling and tracepoints -----------------------------------------

tr_dir=/sys/kernel/tracing

trace_on() {
	[ -d $tr_dir/events/mynvme/mynvme_setup ] &&
		[ -d $tr_dir/events/mynvme/mynvme_complete ] ||
		fail "缺少 tracepoint：$tr_dir/events/mynvme/mynvme_setup 和 mynvme_complete" ||
		return 1
	echo 1 > $tr_dir/events/mynvme/enable
	echo > $tr_dir/trace
}

trace_off() { echo 0 > $tr_dir/events/mynvme/enable; }

# events <name>: "qid=1 tag=5 ..." of every such event since trace_on
events() { sed -n "s/.*$1: //p" $tr_dir/trace; }

cpus_of() {	# cpus_of <hctx...>: the CPUs of these queues, sorted
	for h in $@; do cat /sys/block/mynvme0n1/mq/$h/cpu_list; done |
		tr , '\n' | tr -d ' ' | sort -n | tr '\n' ' '
}

# polled_read <what>: 64 polled reads deliver the right data, without one
# interrupt
polled_read() {
	i0=$(irqs)
	rm -f /tmp/t/got.bin
	within 60 sh -c "./user/uring $disk 500 64 > /tmp/t/got.bin" ||
		fail "$1：IOPOLL 读失败" || return 1
	on_disk 4000 512 | cmp -s - /tmp/t/got.bin ||
		fail "$1：IOPOLL 读到的数据不对" || return 1
	is "$1：IOPOLL 读期间增加的中断次数" 0 $(($(irqs) - i0))
}

step9() {
	load_bound || return 1
	is "不带 poll_queues 时的 queue/io_poll" 0 "$(qattr io_poll)" || return 1
	trace_on || return 1
	head -c 4096 /dev/urandom > /tmp/t/w.bin
	dd if=/tmp/t/w.bin of=$disk bs=4k count=1 seek=100 oflag=direct 2>/dev/null ||
		fail "写失败" || return 1
	trace_off
	set -- $(events mynvme_setup | grep 'opcode=0x1 slba=800 bytes=4096')
	[ $# = 6 ] || fail "写扇区 800 之后，trace 里应有一条 setup：opcode=0x1 slba=800 bytes=4096。实际：$(events mynvme_setup)" ||
		return 1
	is "对应的 complete 事件（同一个 qid 和 tag）" "$1 $2 status=0x0" \
		"$(events mynvme_complete | grep "^$1 $2 ")" || return 1

	# a command that gets lost is set up twice and completes once
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	trace_on
	echo 1 > $dbg/drop
	within 30 rd /tmp/t/got.bin || fail "drop=1 时读失败" || return 1
	trace_off
	is "丢过一次命令的读：setup 事件个数" 2 \
		"$(events mynvme_setup | grep -c 'slba=3072 ')" || return 1
	set -- $(events mynvme_setup | grep -m1 'slba=3072 ')
	is "丢过一次命令的读：complete 事件个数" 1 \
		"$(events mynvme_complete | grep -c "^$1 $2 ")" || return 1

	load_bound poll_queues=2 || return 1
	is "poll_queues=2 时的 queue/io_poll" 1 "$(qattr io_poll)" || return 1
	is "mq 目录的个数（2 个中断队列，2 个轮询队列）" 4 \
		"$(ls /sys/block/mynvme0n1/mq | wc -l)" || return 1
	is "mynvme0q* 中断的个数（轮询队列没有中断）" 2 \
		"$(grep -c ' mynvme0q' /proc/interrupts)" || return 1
	all=$(seq 0 $(($(nproc) - 1)) | tr '\n' ' ')
	is "两个中断队列（mq/0、mq/1）覆盖的 CPU" "$all" "$(cpus_of 0 1)" || return 1
	is "两个轮询队列（mq/2、mq/3）覆盖的 CPU" "$all" "$(cpus_of 2 3)" || return 1

	head -c 262144 /dev/urandom > /tmp/t/w.bin
	dd if=/tmp/t/w.bin of=$disk bs=64k seek=31 oflag=direct 2>/dev/null ||
		fail "写失败" || return 1
	trace_on
	polled_read "poll_queues=2" || return 1
	trace_off
	is "轮询读的 setup 事件个数" 64 "$(events mynvme_setup | grep -c .)" || return 1
	is "其中落在轮询队列（qid 3、4）上的" 64 \
		"$(events mynvme_setup | grep -c '^qid=[34] ')" || return 1
	is "轮询读的 complete 事件个数" 64 \
		"$(events mynvme_complete | grep -c '^qid=[34] ')" || return 1
	# ordinary I/O still uses the interrupt queues
	i0=$(irqs)
	within 20 rd /tmp/t/got.bin || fail "普通读失败" || return 1
	[ $(irqs) -gt $i0 ] || fail "普通读应当走中断队列" || return 1

	# a lost command on a polled queue: the same timeout and reset
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	new_log
	echo 1 > $dbg/drop
	polled_read "轮询队列上 drop=1" || return 1
	logged "reset done" || return 1
	polled_read "重置之后" || return 1

	# more than there is: one queue keeps its interrupt
	load_bound poll_queues=99 || return 1
	is "poll_queues=99 时中断队列的个数" 1 \
		"$(grep -c ' mynvme0q' /proc/interrupts)" || return 1
	is "poll_queues=99 时 mq 目录的个数" 4 \
		"$(ls /sys/block/mynvme0n1/mq | wc -l)" || return 1
	within 20 rd /tmp/t/got.bin || fail "poll_queues=99 时普通读失败" || return 1
	polled_read "poll_queues=99" || return 1
	unload
}

# --- step 10: fio, ext4, fault injection, swiotlb ----------------------------

stat_of() { awk -v k=$1 '$1 == k { print $2 }' $dbg/stats; }

stats() {	# stats <what> <timeouts found_in_cq aborts resets requeued failed>
	what=$1
	is "$what：stats 里的 timeouts found_in_cq aborts resets requeued failed" \
		"$2" "$(awk '{ printf "%s%s", s, $2; s = " " }' $dbg/stats)"
}

# the counters have to match what was injected, one by one
case_stats() {
	load8 || return 1
	[ -r $dbg/stats ] || fail "缺少 $dbg/stats" || return 1
	stats "什么都没注入时" "0 0 0 0 0 0" || return 1
	echo 1 > $dbg/noirq
	slow_read noirq || return 1
	stats "noirq=1 之后" "1 1 0 0 0 0" || return 1
	echo 1 > $dbg/drop
	slow_read drop=1 || return 1
	stats "再加 drop=1 之后" "2 1 1 1 1 0" || return 1
	echo 1000000 > $dbg/drop
	within 30 rd /tmp/t/got.bin
	[ $? = 1 ] || { fail "所有命令都丢了，读应当失败"; return 1; }
	wait_log 20 "controller is dead" || return 1
	# one more timeout leads to a reset, the one after that gives up
	stats "再加 drop=1000000 之后" "4 1 3 2 2 1" || return 1
	unload
}

# blk-mq's own fault injection: the completion is taken and thrown away
case_fail_io_timeout() {
	load8 || return 1
	f=/sys/kernel/debug/fail_io_timeout
	echo 0 > $f/verbose		# no stack dump in the log
	echo 100 > $f/probability
	echo 1 > $f/times
	echo 1 > /sys/block/mynvme0n1/io-timeout-fail
	slow_read fail_io_timeout
	r=$?
	echo 0 > $f/probability
	[ $r = 0 ] || return 1
	stats "fail_io_timeout 之后" "1 0 1 1 1 0" || return 1
	unload
}

# this one acts in the block layer: the driver never sees the request
case_fail_make_request() {
	load8 || return 1
	f=/sys/kernel/debug/fail_make_request
	echo 0 > $f/verbose		# no stack dump in the log
	echo 100 > $f/probability
	echo 1 > $f/times
	echo 1 > /sys/block/mynvme0n1/make-it-fail
	within 10 rd /tmp/t/got.bin
	r=$?
	echo 0 > $f/probability
	echo 0 > /sys/block/mynvme0n1/make-it-fail
	[ $r = 1 ] || { fail "make-it-fail：读应当得到错误"; return 1; }
	stats "fail_make_request 之后（驱动不知情）" "0 0 0 0 0 0" || return 1
	unload
}

# FUA: a write that must be on stable media when it completes
case_fua() {
	load_bound || return 1
	is "queue/fua" 1 "$(qattr fua)" || return 1
	head -c 4096 /dev/urandom > /tmp/t/w.bin
	trace_on || return 1
	/tmp/t/odirect dsync $disk 800 8 0 /tmp/t/w.bin || fail "O_DSYNC 写失败" || return 1
	/tmp/t/odirect write $disk 900 8 0 /tmp/t/w.bin || fail "写失败" || return 1
	trace_off
	is "O_DSYNC 写的 setup 事件里的 control（0x4000 是 FUA）" control=0x4000 \
		"$(events mynvme_setup | grep 'slba=800 ' | grep -o 'control=.*')" || return 1
	is "普通写的 control" control=0x0 \
		"$(events mynvme_setup | grep 'slba=900 ' | grep -o 'control=.*')" || return 1
	unload
}

# drop_while <pid>: loses a command and waits for the reset, three times or
# until the process has ended; returns its exit status.
# The pause after a reset matters: a drop that hits the very command that is
# being sent again would, rightly, make the driver give up.
drop_while() {
	p=$1
	for round in 1 2 3; do
		running $p || break
		r=$(stat_of resets)
		echo 1 > $dbg/drop
		n=0
		while running $p && [ $(stat_of resets) = $r ] && [ $n -lt 150 ]; do
			n=$((n + 1))
			sleep 0.1
		done
		sleep 1
	done
	n=0
	while [ -d /proc/$p ] && ! grep -q '^State:.Z' /proc/$p/status 2>/dev/null; do
		n=$((n + 1))
		[ $n -lt 1200 ] || { touch stuck; fail "fio 一直不结束"; return 1; }
		sleep 0.1
	done
	wait $p
}

# verify <what> <more fio options>: four jobs write random blocks and check
# every one of them, while commands get lost
verify() {
	what=$1; shift
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	./fio --name=v --filename=$disk --direct=1 --ioengine=io_uring --bs=4k \
		--rw=randwrite --iodepth=32 --numjobs=4 --size=8M \
		--offset_increment=8M --verify=crc32c --do_verify=1 \
		--verify_fatal=1 --group_reporting "$@" > fio.log 2>&1 &
	drop_while $! ||
		{ fail "$what：fio 校验失败"; grep -m5 -E 'verify|error|err=' fio.log; return 1; }
	[ $(stat_of resets) -ge 1 ] ||
		fail "$what：fio 运行期间一次重置也没有发生" || return 1
}

need_fio() {
	[ -x ./fio ] || fail "虚拟机里没有 fio：先在主机上运行 env/make-fio.sh"
}

case_fio() {
	need_fio || return 1
	load_bound || return 1
	verify "中断队列" || return 1
	load_bound poll_queues=2 || return 1
	verify "轮询队列" --hipri || return 1
	unload
}

# ext4 with a journal (mke2fs of busybox makes none): the image is made by
# mkfs.ext4 on your computer
case_ext4() {
	[ -f ext4.img ] ||
		{ fail "没有 ext4.img：主机上需要 mkfs.ext4（软件包 e2fsprogs）"; return 1; }
	load_bound || return 1
	mkdir -p m
	new_log
	dd if=ext4.img of=$disk bs=1M oflag=direct 2>/dev/null ||
		fail "把 ext4.img 写到盘上失败" || return 1
	mount -t ext4 $disk m || fail "挂载失败" || return 1
	logged "ordered data mode" || { umount m; return 1; }
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	head -c 4194304 /dev/urandom > /tmp/t/big.bin
	echo 1 > $dbg/drop
	within 40 sh -c 'cp /tmp/t/big.bin m/big && sync' ||
		{ umount m; fail "丢一条命令时往 ext4 里写失败"; return 1; }
	[ $(stat_of resets) -ge 1 ] || { umount m; fail "没有发生重置"; return 1; }
	umount m || fail "umount 失败" || return 1
	load_bound || return 1
	mount -t ext4 $disk m || fail "重新加载之后挂载失败" || return 1
	cmp -s m/big /tmp/t/big.bin || { umount m; fail "重新加载之后文件内容变了"; return 1; }

	# the controller dies under a mounted file system
	echo 2000 > /sys/block/mynvme0n1/queue/io_timeout
	echo 1000000 > $dbg/drop
	within 60 sh -c 'cp /tmp/t/big.bin m/big2 2>/dev/null; sync'
	[ $? != 2 ] || return 1
	wait_log 30 "controller is dead" || return 1
	within 30 umount m || fail "控制器放弃之后 umount 失败" || return 1
	within 20 unload || return 1
	# the file that was synced before is still there
	load_bound || return 1
	mount -t ext4 $disk m || fail "放弃控制器之后再加载，挂载失败" || return 1
	cmp -s m/big /tmp/t/big.bin; same=$?
	umount m
	[ $same = 0 ] || fail "早先 sync 过的文件内容变了" || return 1
	unload
}

step10() {
	case_fua || return 1
	case_stats || return 1
	case_fail_io_timeout || return 1
	case_fail_make_request || return 1
	case_fio || return 1
	case_ext4 || return 1
}

# The second boot of step 10 (see vm.conf): every DMA goes through swiotlb.
swiotlb() {
	grep -q swiotlb=force /proc/cmdline || fail "内核命令行里没有 swiotlb=force" || return 1
	load_bound || return 1
	is "queue/max_hw_sectors_kb（不超过一次能中转的大小）" 252 \
		"$(qattr max_hw_sectors_kb)" || return 1
	# without that limit this request is retried forever
	within 60 ./user/contig $disk 50000 ||
		fail "swiotlb=force：物理连续的 256 KiB 读写没有完成" || return 1
	dd if=/dev/zero of=disk.img bs=1M count=16 conv=notrunc 2>/dev/null
	prp_cases || return 1
	case_drop || return 1
	case_drop_load || return 1
	need_fio || return 1
	load_bound || return 1
	verify "swiotlb=force" || return 1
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

if [ $mode ]; then
	check 10 "swiotlb=force：经中转缓冲区的 DMA" swiotlb
else
	check 1 "找到卡、映射 BAR0、读出 CAP 和 VS" step1
	check 2 "停用再启用控制器，出错时能放弃" step2
	check 3 "admin 队列：发命令、收完成" step3
	check 4 "Identify：问清控制器和 namespace" step4
	check 5 "I/O 队列与 PRP：读写扇区" step5
	check 6 "blk-mq：/dev/mynvme0n1" step6
	check 7 "MSI-X：每个 CPU 一对队列" step7
	check 8 "超时、abort 与控制器重置" step8
	check 9 "轮询与 tracepoint" step9
	check 10 "fio 校验、ext4、故障注入" step10
fi

# after a hang in remove(), rmmod would hang too
[ -e stuck ] || unload >/dev/null
# kmemleak (the debug kernel): anything allocated by the driver and lost?
if [ -e /sys/kernel/debug/kmemleak ]; then
	echo scan > /sys/kernel/debug/kmemleak
	sleep 6		# an object has to be 5 s old before it counts
	echo scan > /sys/kernel/debug/kmemleak
	if grep -q mynvme /sys/kernel/debug/kmemleak; then
		echo "✗ kmemleak 报告了和 mynvme 有关的泄漏："
		grep -m1 -B12 -A12 mynvme /sys/kernel/debug/kmemleak
		bad=1
	fi
fi
new_log
if grep -Eq 'BUG:|WARNING:|Oops|Call trace' kernel.log; then
	echo "✗ 内核日志里有 warning 或 oops："
	grep -E -A5 'BUG:|WARNING:|Oops|Call trace' kernel.log | head -20
	bad=1
fi
exit $bad
