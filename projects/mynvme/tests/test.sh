# Runs inside the VM, from the build folder. $1 = the last step to test.
last=${1:-3}
bad=0
dev=/sys/bus/pci/devices/0000:00:05.0
dbg=/sys/kernel/debug/mynvme/0000:00:05.0
: > kernel.log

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

check() {	# check <step> <title> <function>
	[ "$last" -ge "$1" ] || return 0
	[ $bad = 0 ] || return 0	# the steps build on each other
	if out=$($3 2>&1); then
		echo "✓ 第 $1 步：$2"
	else
		echo "✗ 第 $1 步：$2"
		bad=1
	fi
	[ -z "$out" ] || echo "$out"
}

check 1 "找到卡、映射 BAR0、读出 CAP 和 VS" step1
check 2 "停用再启用控制器，出错时能放弃" step2
check 3 "admin 队列：发命令、收完成" step3

unload >/dev/null
new_log
if grep -Eq 'BUG:|WARNING:|Oops|Call trace' kernel.log; then
	echo "✗ 内核日志里有 warning 或 oops："
	grep -E -A5 'BUG:|WARNING:|Oops|Call trace' kernel.log | head -20
	bad=1
fi
exit $bad
