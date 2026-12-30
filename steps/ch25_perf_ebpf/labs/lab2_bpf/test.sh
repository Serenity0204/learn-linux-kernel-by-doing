#!/bin/sh
# test.sh [last step]   Runs in the VM, in the folder with the built lab.
last=${1:-5}
fail() { echo "✗ 第 $step 步：$*"; exit 1; }
pass() { echo "✓ 第 $step 步：$*"; }

step=1
bpftrace writes.bt -c './user/work io' > writes.out 2>&1 || fail "bpftrace 出错：$(tail -5 writes.out)"
grep -q '^@calls\[work\]: 500$' writes.out || fail "应该有一行 @calls[work]: 500，实际：$(grep '@calls' writes.out || echo 没有)"
grep -q '^@bytes\[work\]: 23000$' writes.out || fail "应该有一行 @bytes[work]: 23000，实际：$(grep '@bytes' writes.out || echo 没有)"
pass "work 调了 500 次 write，一共 23000 字节"
[ "$last" -ge 2 ] || exit 0

step=2
bpftrace latency.bt -c './user/work io' > latency.out 2>&1 || fail "bpftrace 出错：$(tail -5 latency.out)"
grep -q '^@ns:' latency.out || fail "没有打印出直方图 @ns"
total=$(awk '/^@ns:/ { in_ns = 1; next } /^@/ { in_ns = 0 } in_ns && /^[\[(]/ { sub(/^[^])]*[])]/, ""); s += $1 } END { print s + 0 }' latency.out)
[ "$total" = 500 ] || fail "直方图里一共 $total 次，应该是 500 次 vfs_write"
others=$(grep '^@' latency.out | grep -v '^@ns:')
[ -z "$others" ] || fail "除了 @ns 还打印了别的 map：$others（中间用的 map 要清干净）"
pass "直方图里正好 500 次"
[ "$last" -ge 3 ] || exit 0

step=3
./spawnwatch ./user/work spawn > spawn.out 2> spawn.err || fail "spawnwatch 出错：$(tail -5 spawn.err)"
grep -q '^count true 5$' spawn.out || fail "应该有一行 count true 5，实际：$(grep '^count' spawn.out || echo 没有任何 count 行)"
# the counts must come from the reader's program: look at what the kernel holds while it is loaded
./spawnwatch bpftool map show > maps.out 2>&1
grep -Eq ' hash +name execs ' maps.out || fail "spawnwatch 运行命令时，内核里没有名叫 execs 的 hash map"
pass "map 里记着 true 被执行了 5 次"
[ "$last" -ge 4 ] || exit 0

step=4
parent=$(sed -n 's/^parent pid=//p' spawn.out)
n=$(grep -c "^exec pid=[0-9]* ppid=$parent comm=true\$" spawn.out)
[ "$n" = 5 ] || fail "应该有 5 行 exec pid=… ppid=$parent comm=true，实际 $n 行：$(grep -m3 '^exec' spawn.out)"
grep -Eq ' ringbuf +name events ' maps.out || fail "spawnwatch 运行命令时，内核里没有名叫 events 的 ring buffer"
pass "ring buffer 里收到 5 个事件，父进程都是 $parent"
[ "$last" -ge 5 ] || exit 0

step=5
./reject ./user/work io > reject.out 2>&1 || {
	grep -B6 -m1 -E 'invalid mem access|processed [0-9]+ insns' reject.out
	fail "reject.bpf.o 没能通过验证器（完整日志：./reject ./user/work io）"
}
grep -q '^writes 500$' reject.out || fail "应该打印 writes 500，实际：$(tail -1 reject.out)"
./reject bpftool prog show > progs.out 2>&1
grep -q ' name count_write ' progs.out || fail "reject 运行命令时，内核里没有 count_write 这个 BPF 程序"
pass "程序通过了验证器，数到 500 次 write"
