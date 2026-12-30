# Runs twice inside the VM: first in the crashing kernel, later in the capture kernel.
if [ -e /proc/vmcore ]; then
	# the capture kernel: the old kernel's memory is this file; save it
	cp /proc/vmcore /mnt/vmcore.part && mv /mnt/vmcore.part /mnt/vmcore
	sync
	exit 0
fi

# the first kernel: load the capture kernel into the reserved memory
cp /mnt/Image /mnt/initrd /tmp/
/mnt/user/kload /tmp/Image /tmp/initrd \
	"console=ttyAMA0 nokaslr irqpoll nr_cpus=1 reset_devices quiet" || exit 1
[ "$(cat /sys/kernel/kexec_crash_loaded)" = 1 ] || { echo "no capture kernel loaded"; exit 1; }

# an oops has to end in a panic, then plant the bug
echo 1 > /proc/sys/kernel/panic_on_oops
insmod /mnt/lkdstore.ko
sleep 10
echo "the kernel is still alive"
