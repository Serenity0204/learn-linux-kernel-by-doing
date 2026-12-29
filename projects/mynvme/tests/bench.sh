# Runs inside the VM, started by ../bench.sh. $1 = seconds per run, $2 = rounds.
# One line per run: "result <setup> <rw> <iodepth> <jobs> <iops> <clat us> <interrupts per 100 I/Os>"
secs=${1:-5}
rounds=${2:-3}

# interrupts of the I/O queues so far (both drivers name them <disk>qN)
irqs() {
	awk '$NF ~ /^(my)?nvme0q[1-9]/ { for (i = 2; i <= NF; i++)
		if ($i ~ /^[0-9]+$/) n += $i; else break } END { print n + 0 }' \
		/proc/interrupts
}

run() {	# run <setup> <device> <fio options>
	setup=$1 dev=$2; shift 2
	for rw in randread randwrite; do
		for qd in 1 32; do
			for jobs in 1 4; do
				i0=$(irqs)
				./fio --name=b --filename=$dev --direct=1 --ioengine=io_uring \
					--bs=4k --rw=$rw --iodepth=$qd --numjobs=$jobs \
					--time_based --runtime=$secs --group_reporting \
					--minimal "$@" > fio.out || exit 1
				i1=$(irqs)
				awk -F';' -v s="$setup $rw $qd $jobs" -v n=$((i1 - i0)) \
					-v w=$([ $rw = randwrite ] && echo 41 || echo 0) '
					$1 == 3 {
						ios = $(6 + w) / 4
						printf "result %s %d %.0f %.1f\n", s,
							$(8 + w), $(16 + w), 100 * n / ios
					}' fio.out
			done
		done
	done
}

mine() {	# mine <setup> <module parameters...> -- <fio options>
	setup=$1; shift
	params=
	while [ "$1" != -- ]; do params="$params $1"; shift; done
	shift
	insmod mynvme.ko $params || exit 1
	run $setup /dev/mynvme0n1 "$@"
	rmmod mynvme
}

ref() {	# ref <setup> <module parameters...> -- <fio options>
	setup=$1; shift
	params=
	while [ "$1" != -- ]; do params="$params $1"; shift; done
	shift
	insmod ref/nvme.ko $params || exit 1
	while [ ! -b /dev/nvme0n1 ]; do sleep 0.1; done
	run $setup /dev/nvme0n1 "$@"
	rmmod nvme
}

# the whole disk once, so that no read hits a hole of the image file
dd if=/dev/urandom of=disk.img bs=1M count=128 conv=notrunc 2>/dev/null
if [ -f ref/nvme.ko ]; then insmod ref/nvme-core.ko || exit 1; fi

r=0
while [ $r -lt $rounds ]; do
	r=$((r + 1))
	echo "round $r of $rounds"
	mine mynvme-irq --
	mine mynvme-1queue io_queues=1 --
	mine mynvme-poll poll_queues=2 -- --hipri
	if [ -f ref/nvme.ko ]; then
		ref nvme-irq --
		ref nvme-poll poll_queues=2 -- --hipri
	fi
done
