# Make a 128 MiB compressed RAM disk and use it as swap.
echo 128M > /sys/block/zram0/disksize
mkswap /dev/zram0 > /dev/null
swapon /dev/zram0
