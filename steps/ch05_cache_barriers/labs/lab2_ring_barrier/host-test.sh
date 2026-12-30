# Runs on your computer: it builds the module, runs it in the VM under KCSAN,
# then reads the kernel log and the machine code. $1 = the last step (default: 3).
last=${1:-3}
bad=0
titles=("" "消息写完，才公布新的 head" "消息读完，才归还槽位" "看到新的 head，才读消息")

make -s -C "$KBUILD" M="$PWD" modules || { echo "✗ build failed"; exit 1; }
LOGLEVEL=${LOGLEVEL:-1} TIMEOUT=${TIMEOUT:-300} "$ROOT/env/vm" run -d "$PWD" "sh vmtest.sh" || { echo "✗ 虚拟机里的测试没跑完"; exit 1; }
grep 'lkdring: [0-9]' kcsan.log | grep -o 'lkdring: .*' | tail -n 1 | grep . || { echo "✗ 模块没有跑完"; exit 1; }
if grep -q 'lkdring: .* [1-9][0-9]* bad' kcsan.log; then
	echo "✗ 消费者收到了坏消息：下标的算法被改坏了"
	exit 1
fi

# the barrier instructions of one function of ring.o
insns() {
	"${CROSS_COMPILE}objdump" -d --no-show-raw-insn ring.o |
		awk -v f="<$1>:" '/>:$/ { on = ($2 == f) } on' |
		grep -oE '(ldar|ldapr|stlr)[a-z]*|dmb[[:space:]]+[a-z]+' | tr -s '[:space:]' ' '
}
push=$(insns ring_push)
pop=$(insns ring_pop)

# the first KCSAN report with a reordered access of kind $1 (read or write) in function $2
report() {
	awk -v kind="$1 (reordered)" -v fn="$2+" '
		/BUG: KCSAN/ { n = 0 }
		{ sub(/^\[[^]]*\] /, ""); line[++n] = $0 }
		/reordered to:/ && index($0, fn) { for (i = 1; i <= n; i++) if (index(line[i], kind)) hit = 1 }
		hit && /reordered to:/ {
			for (i = 1; i <= n; i++) if (line[i] ~ /BUG:| to 0x|reordered to:|^ ring_/) print "      " line[i]
			exit
		}' kcsan.log
}

check() {	# check <step> <reordered kind or -> <function> <code ok?> <hint>
	[ "$last" -ge "$1" ] && [ $bad = 0 ] || return 0	# the steps build on each other
	found=
	[ "$2" = - ] || found=$(report "$2" "$3")
	if [ -z "$found" ] && [ "$4" = 1 ]; then
		echo "✓ 第 $1 步：${titles[$1]}"
		return
	fi
	echo "✗ 第 $1 步：${titles[$1]}"
	if [ -n "$found" ]; then
		echo "    KCSAN 报告（节选）："
		echo "$found"
	elif [ "$2" != - ]; then
		echo "    KCSAN 这次没有报告（它是抽样的），但下面的检查没有通过："
	fi
	[ "$4" = 1 ] || echo "    $5"
	bad=1
}

ok=0; [[ $push =~ stlr|dmb\ ish\ |dmb\ ishst ]] && ok=1
check 1 write ring_push $ok "ring_push() 的目标代码里没有能挡住这两次写的屏障指令"

# smp_rmb() (dmb ishld) happens to be enough on arm64, but the kernel does not
# promise it: it orders loads with loads only.
ok=0; [[ $pop =~ stlr|dmb\ ish\  ]] && ok=1
check 2 read ring_pop $ok "ring_pop() 写 tail 之前没有 release（smp_rmb() 不算：它只保证读与读的顺序）"

full=$(grep -o 'dmb ish ' <<< "$pop" | wc -l)
ok=0
if [[ $pop =~ ldar|ldapr|dmb\ ishld ]] || [ "$full" -ge 2 ] || { [ "$full" = 1 ] && [[ $pop == *stlr* ]]; }; then
	ok=1
fi
check 3 - ring_pop $ok "ring_pop() 里读 head 之后没有 acquire 或读屏障（KCSAN 查不出这一种，见 README）"

echo "完整的内核日志：$PWD/kcsan.log"
exit $bad
