# Runs inside the VM. $1 = the last step to test (default: 9).
last=${1:-9}
bad=0
SPLAT='BUG:|WARNING:|Oops|Call trace|suspicious RCU usage|Unable to handle'

insmod keeper.ko || { echo "✗ insmod keeper.ko failed"; exit 1; }

# verdict <step> <title> <log>: PASS in the log and no kernel report
verdict() {
	if echo "$3" | grep -q "RESULT $1 PASS" && ! echo "$3" | grep -Eq "$SPLAT"; then
		echo "✓ 第 $1 步：$2"
		return
	fi
	echo "✗ 第 $1 步：$2"
	bad=1
	echo "$3" | sed -n 's/^.*NOTE /    /p'
	echo "$3" | grep -E "$SPLAT|sleeping function" | head -3 | sed 's/^\[[ 0-9.]*\] /    内核报告：/'
}

# ---- steps 1 to 4: the table ----
dmesg -c > /dev/null
n=$((last < 4 ? last : 4))
insmod routetab.ko steps="$n" || { echo "✗ insmod routetab.ko failed"; exit 1; }
log=$(dmesg -c)
# the notes of one step are those printed between the previous result and its own
of_step() {
	echo "$log" | awk -v s="$1" -v splat="$SPLAT" '
		/routetab: RESULT / { if ($0 ~ ("RESULT " s " ")) { print buf $0; exit } buf = ""; next }
		/routetab: NOTE / || $0 ~ splat { buf = buf $0 "\n" }'
}
verdict 1 "添加和查找" "$(of_step 1)"
[ "$last" -ge 2 ] && verdict 2 "更新：读者看到完整的旧值或新值" "$(of_step 2)"
[ "$last" -ge 3 ] && verdict 3 "删除：不等读者，也不提前释放" "$(of_step 3)"
rmmod routetab || { echo "✗ rmmod routetab failed"; exit 1; }
log=$(dmesg -c)
if [ "$last" -ge 4 ]; then
	left=$(echo "$log" | sed -n 's/^.*keeper: UNLOAD //p')
	if [ "$left" = 0 ] && ! echo "$log" | grep -Eq "$SPLAT|routetab: EMPTY"; then
		echo "✓ 第 4 步：卸载时没有留下没释放的对象"
	else
		echo "✗ 第 4 步：卸载时没有留下没释放的对象"
		if echo "$log" | grep -q 'routetab: EMPTY'; then
			echo "    表是空的（route_add() 失败），没什么可清理：先完成第 1 步"
		else
			echo "    exit 函数返回时还有 ${left:-?} 个 route 没释放（应为 0）"
		fi
		bad=1
	fi
fi

# ---- steps 5 to 9: the hunt, one part per load ----
for step in 5 6 7 8 9; do
	[ "$last" -ge "$step" ] || break
	dmesg -c > /dev/null
	insmod hunt.ko part=$((step - 4)) || { echo "✗ insmod hunt.ko failed"; bad=1; break; }
	rmmod hunt || { echo "✗ rmmod hunt failed"; bad=1; }
	verdict "$step" "第 $((step - 4)) 个误用已修好" "$(dmesg -c)"
done

rmmod keeper || { echo "✗ rmmod keeper failed"; bad=1; }
exit $bad
