# Runs inside the VM. $1 = the last step to test (default: 6).
last=${1:-6}
bad=0
pci=/sys/bus/pci/devices/0000:00:05.0
sys=/sys/class/misc/edudma0/device
tlb=/sys/kernel/debug/swiotlb
t=./user/dmatest

fail() { echo "    $*"; return 1; }

check() {
	step=$1; title=$2; shift 2
	[ "$last" -ge "$step" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$("$@" 2>&1); then
		echo "✓ 第 $step 步：$title"
	else
		echo "✗ 第 $step 步：$title"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

command_bit() {	# is this bit set in the PCI command register?
	[ $(( 0x$(od -An -tx1 -j4 -N1 $pci/config | tr -d ' ') & $1 )) != 0 ]
}

info() { sed -n "s/^$1 //p" $sys/pciinfo; }

same() {	# same <what> <expected> <got>
	[ -n "$3" ] && [ $(( $3 )) = $(( $2 )) ] || fail "$1: expected $2, got ${3:-nothing}"
}

step1() {
	[ -c /dev/edudma0 ] || fail "/dev/edudma0 is missing" || return 1
	v=$(cat $sys/ident)
	[ "$v" = 0x010000ed ] || fail "ident: expected 0x010000ed, got $v" || return 1
	v=$(cat $sys/liveness)
	[ "$v" = 1 ] || fail "liveness: expected 1, got $v" || return 1
	command_bit 2 || fail "memory space is off in the PCI command register" || return 1
	read start end flags < $pci/resource
	same revision $(cat $pci/revision) "$(info revision)" || return 1
	same pin 0x$(od -An -tx1 -j61 -N1 $pci/config | tr -d ' ') "$(info pin)" || return 1
	same bar0_start $start "$(info bar0_start)" || return 1
	same bar0_len $(( end - start + 1 )) "$(info bar0_len)" || return 1
	grep -q edudma /proc/iomem || fail "/proc/iomem shows no region claimed by edudma"
}

step2() {
	command_bit 4 || fail "the card is not a bus master" || return 1
	timeout 30 $t fill 0 4096 7 || return 1
	timeout 30 $t check 0 4096 7 || return 1
	timeout 30 $t fill 1000 100 99 || return 1
	# unload and load again: now the data can only be inside the card
	rmmod edudma && insmod edudma.ko || fail "rmmod and insmod again failed" || return 1
	timeout 30 $t check 1000 100 99 || return 1
	timeout 30 $t check 0 1000 7 || return 1
	timeout 30 $t check 1100 2996 7
}

step3() { timeout 60 $t bounds; }

step4() { timeout 90 $t parallel; }

forced() {
	grep -q swiotlb=force /proc/cmdline ||
		fail "this step needs the kernel argument swiotlb=force (see vm.conf)"
}

set_mode() {
	echo $1 2>/dev/null > $sys/mode || fail "writing \"$1\" to mode fails" || return 1
	[ "$(cat $sys/mode)" = $1 ] || fail "mode reads back as $(cat $sys/mode), not $1"
}

step5() {
	forced || return 1
	set_mode stream || return 1
	before=$(cat $tlb/io_tlb_used)
	echo 0 > $tlb/io_tlb_used_hiwater
	timeout 90 $t rounds 6 || return 1
	v=$(cat $tlb/io_tlb_used_hiwater)
	[ $v -gt $before ] || fail "no bounce buffer was used: these transfers made no streaming mapping" || return 1
	timeout 90 $t parallel || return 1
	v=$(cat $tlb/io_tlb_used)
	[ $v = $before ] || fail "bounce buffer slots in use: $before before, $v after; a mapping is not unmapped"
}

step6() {
	forced || return 1
	set_mode reuse || return 1
	timeout 90 $t rounds 6 || return 1
	[ $(cat $tlb/io_tlb_used) -gt 0 ] || fail "nothing stays mapped: reuse one mapping made in probe" || return 1
	timeout 90 $t parallel || return 1
	rmmod edudma || fail "rmmod failed" || return 1
	v=$(cat $tlb/io_tlb_used)
	[ $v = $unused ] || fail "after rmmod $v bounce buffer slots are still in use (before insmod: $unused)"
}

# with CONFIG_DMA_API_DEBUG: report every error, not only the first one
[ -f /sys/kernel/debug/dma-api/all_errors ] && echo 1 > /sys/kernel/debug/dma-api/all_errors
unused=$(cat $tlb/io_tlb_used)

insmod edudma.ko || { echo "✗ insmod edudma.ko failed"; exit 1; }

check 1 "认出卡，映射 BAR0" step1
check 2 "第一次 DMA 往返（coherent 缓冲区）" step2
[ "$last" -ge 3 ] && [ $bad = 0 ] &&
	echo "  （第 3 步开始。如果虚拟机停在这里，说明超界的范围发给了卡）"
check 3 "超界请求" step3
check 4 "四个进程同时读写" step4
check 5 "streaming 映射：每次 map 和 unmap" step5
check 6 "一直映射着，每次 sync" step6

if dmesg | grep -Eq 'DMA-API: (edudma|pci)|BUG:|WARNING:|Oops|Call trace'; then
	echo "✗ the kernel log has a warning or an oops:"
	dmesg | grep -E -m5 'DMA-API: (edudma|pci)|BUG:|WARNING:|Oops'
	bad=1
fi
exit $bad
