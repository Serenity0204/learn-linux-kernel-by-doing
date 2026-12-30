# Runs inside the VM. $1 = the last step to test (default: 5).
last=${1:-5}
bad=0

check() {
	step=$1; title=$2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$(timeout 250 ./user/ptcheck "$step" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

# the point of the lab is to walk by hand
for s in get_user_pages pin_user_pages follow_page follow_pfnmap \
	 access_process_vm access_remote_vm apply_to_ walk_page_ vmalloc_to_; do
	if grep -q "$s" ptwalk.ko; then
		echo "✗ 模块用了 $s*：本实验要自己走页表"
		exit 1
	fi
done
insmod ptwalk.ko || { echo "✗ insmod 失败"; exit 1; }
mount -t debugfs none /sys/kernel/debug 2>/dev/null
check 1 "把地址切成四个下标和页内偏移"
check 2 "走用户页表，结果和 pagemap 一致"
check 3 "没映射、PROT_NONE、非法地址各得其所"
check 4 "走内核页表：线性映射和内核代码"
check 5 "目标进程在变化、在退出时也安全"
rmmod ptwalk || bad=1
exit $bad
