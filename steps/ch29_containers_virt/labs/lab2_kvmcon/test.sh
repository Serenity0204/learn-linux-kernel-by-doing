#!/bin/sh
# test.sh [last step]   Runs in the VM, in the folder with the built lab.
last=${1:-5}
T=/sys/kernel/tracing
fail() { echo "✗ 第 $step 步：$*"; exit 1; }
pass() { echo "✓ 第 $step 步：$*"; }

step=1
[ -e /dev/kvm ] || fail "没有 /dev/kvm：$(dmesg | grep -i kvm)"
# the kernel keeps its own record of what the virtual CPU did
echo 1 > $T/events/kvm/kvm_userspace_exit/enable
echo 1 > $T/events/kvm/kvm_mmio/enable

# runs kvmcon with the given input; a guest that never switches off is killed
go() {
	echo > $T/trace
	printf '%s' "$1" | timeout -s KILL 20 ./user/kvmcon > /tmp/out 2> /tmp/err
	rc=$?
	cp $T/trace /tmp/trace
}
writes() { grep -c 'kvm_mmio: mmio write len 1 gpa 0x9000000 ' /tmp/trace; }

go ""
grep -Eq '^kvm api 12, [0-9]+ bytes of guest code at 0x80000000$' /tmp/err ||
	fail "应该在 stderr 打印 kvm api 12, N bytes of guest code at 0x80000000，实际：$(cat /tmp/err)"
pass "$(grep '^kvm api' /tmp/err)"
[ "$last" -ge 2 ] || exit 0

step=2
grep -q 'reason KVM_EXIT_MMIO' /tmp/trace || fail "vCPU 没有因为 MMIO 回到你的程序：$(tail -3 /tmp/err)"
first=$(grep -m1 'kvm_mmio: mmio write' /tmp/trace)
case $first in *"gpa 0x9000000 val 0x68") ;; *) fail "客户机第一次写控制台应该写字母 h（0x68），实际：${first:-没有写}" ;; esac
pass "第一次退出：客户机向 0x9000000 写了 0x68（h）"
[ "$last" -ge 3 ] || exit 0

step=3
[ "$(head -n 1 /tmp/out)" = "hello from EL1" ] || fail "应该打印 hello from EL1，实际：$(head -n 1 /tmp/out) $(tail -2 /tmp/err)"
[ "$(writes)" -ge 15 ] || fail "这行字应该是客户机一个字节一个字节写出来的，跟踪里只看到 $(writes) 次 MMIO 写"
pass "客户机打印 hello from EL1，一个字节退出一次"
[ "$last" -ge 4 ] || exit 0

step=4
word="vm$(cut -c1-8 /proc/sys/kernel/random/uuid | tr '0-9' 'g-p')-42"
upper=$(echo "$word" | tr 'a-z' 'A-Z')
go "$word"
got=$(sed -n 2p /tmp/out)
[ "$got" = "$upper" ] || fail "输入 $word，应该回显 $upper，实际：$got $(tail -2 /tmp/err)"
reads=$(grep -c 'kvm_mmio: mmio read len 4 gpa 0x9000004 ' /tmp/trace)
want=$((${#word} + 1))
[ "$(writes)" = $((15 + ${#word})) ] || fail "应该有 $((15 + ${#word})) 次控制台写，实际 $(writes) 次：大写转换要在客户机里做，结果逐字节写回"
[ "$reads" -ge "$want" ] || fail "应该读输入寄存器至少 $want 次，实际 $reads 次"
sixteenth=$(grep 'kvm_mmio: mmio write len 1 gpa 0x9000000 ' /tmp/trace | sed -n 16p)
case $sixteenth in *"val 0x56") ;; *) fail "客户机写回的第一个字应该已经是大写 V（0x56），实际：$sixteenth" ;; esac
pass "输入 $word，客户机回显 $upper"
[ "$last" -ge 5 ] || exit 0

step=5
[ $rc = 0 ] || fail "程序应该自己正常结束（退出码 0），实际 $rc：$(tail -2 /tmp/err)"
n=$(sed -n 's/^guest is off after \([0-9]*\) MMIO exits$/\1/p' /tmp/err)
[ -n "$n" ] || fail "应该在 stderr 打印 guest is off after N MMIO exits，实际：$(cat /tmp/err)"
real=$(grep -c 'reason KVM_EXIT_MMIO' /tmp/trace)
[ "$n" = "$real" ] || fail "你数到 $n 次 MMIO 退出，内核记下 $real 次"
grep -q 'reason KVM_EXIT_SYSTEM_EVENT' /tmp/trace || fail "客户机不是用 PSCI 关机的"
if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace'; then fail "内核日志里有警告，见 dmesg"; fi
pass "客户机用 PSCI 关机，$n 次 MMIO 退出和内核的记录一致"
