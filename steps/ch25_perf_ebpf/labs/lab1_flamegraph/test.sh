#!/bin/sh
# test.sh [last step]   Runs in the VM, in the folder with the built lab.
last=${1:-4}
fail() { echo "✗ 第 $step 步：$*"; exit 1; }
pass() { echo "✓ 第 $step 步：$*"; }

# share <file> <function>: percentage (integer) of the samples taken in the function
# or in anything it calls
share() {
	perf report -i "$1" --children -g none --sort sym 2>/dev/null |
		awk -v f="$2" '{ sub(/\.(constprop|isra)\.[0-9]+$/, "") }
			$NF == f { sub(/%/, "", $1); v = int($1) } END { print v + 0 }'
}

# Work on a copy in memory: perf cannot write perf.data onto the shared folder /mnt
# (it fails with "Bad address"), and "perf script" reads the profiled files over and
# over, which is very slow from there.
rm -rf /tmp/lab; cp -r . /tmp/lab; cd /tmp/lab || exit 1

step=0
insmod hotlog.ko || fail "insmod hotlog.ko 失败"

step=1
rm -f count.txt
sh count.sh 5000 > /dev/null 2> count.err || fail "count.sh 出错：$(tail -3 count.err)"
got=$(awk -F, '$3 == "syscalls:sys_enter_write" { print $1 }' count.txt 2>/dev/null)
[ -n "$got" ] || fail "count.txt 里没有 syscalls:sys_enter_write 的计数（要用 perf stat 的 -x, 和 -o count.txt）"
[ "$got" = 5001 ] || fail "数到 $got 次 write，应该是 5001 次（5000 条记录，加上 load 自己打印的一行）"
pass "load 5000 一共调了 5001 次 write"
[ "$last" -ge 2 ] || exit 0

step=2
rm -f perf.data
sh record.sh 20000 > record.out 2>&1 || fail "record.sh 出错：$(tail -3 record.out)"
[ -s perf.data ] || fail "record.sh 没有写出 perf.data"
# with call chains, main is in them; without -g a sample is one address only
perf script -i perf.data -F ip,sym 2>/dev/null | grep -q ' main$' ||
	fail "perf.data 里没有调用链（perf record 要带 -g）"
answer=$(grep -v '^#' hot.txt 2>/dev/null | head -1 | tr -d ' \r' | sed 's/\..*//')
[ -n "$answer" ] || fail "hot.txt 里还没有函数名"
[ "$answer" = record_describe ] ||
	fail "hot.txt 写的是 $answer。要找的是 hotlog.c 里、除 hot_write 外 Children 占比最大的函数"
pass "perf.data 带调用链；hotlog.c 里最费时间的是 record_describe"
[ "$last" -ge 3 ] || exit 0

step=3
awk -f fold.awk sample.perf | sort > sample.got
cmp -s sample.got sample.folded || {
	echo "期望："; cat sample.folded; echo "实际："; head -8 sample.got
	fail "fold.awk 对样例 sample.perf 的输出不对"
}
perf script -i perf.data -F comm,ip,sym 2>/dev/null > real.perf
awk -f fold.awk real.perf | sort > folded.txt
samples=$(grep -c '^$' real.perf)
total=$(awk '{ s += $NF } END { print s + 0 }' folded.txt)
[ "$total" = "$samples" ] || fail "真实数据有 $samples 个样本，折叠后的次数加起来是 $total"
cp folded.txt /mnt/ 2>/dev/null
pass "折叠好了 $total 个样本，见 folded.txt"
[ "$last" -ge 4 ] || exit 0

step=4
./user/load 100 > load.out 2>&1 || fail "$(tail -1 load.out)"
perf record -e cpu-clock -F 999 -g -o t.data -- ./user/load 30000 > load.out 2>&1 ||
	fail "采样时出错：$(tail -3 load.out)"
grep -q '^ok: 30000' load.out || fail "$(grep -m1 -E 'WRONG|rror' load.out)"
n=$(perf script -i t.data -F ip 2>/dev/null | grep -c '^$')
[ "$n" -ge 50 ] || fail "只采到 $n 个样本，太少，没法判断"
s=$(share t.data record_describe)
[ "$s" -lt 5 ] || fail "record_describe 还占 $s% 的样本（要求低于 5%）"
s=$(share t.data vsnprintf)
[ "$s" -lt 10 ] || fail "格式化字符串（vsnprintf）还占 $s% 的样本（要求低于 10%）"
pass "结果正确，格式化字符串占 $s% 的样本（要求低于 10%）"
rmmod hotlog
