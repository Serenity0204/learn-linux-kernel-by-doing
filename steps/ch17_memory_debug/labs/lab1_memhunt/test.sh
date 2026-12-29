# Runs inside the VM. $1 = the last step to test (default: 7).
last=${1:-7}
bad=0

# The answers are stored as hashes, so that reading this file does not help.
key() {
	case $1 in
	q1_kind) echo a8a326c5 ;;
	q1_function) echo 93ae7b30 ;;
	q1_bytes) echo 98f13708 ;;
	q2_access) echo ecae1311 ;;
	q2_function) echo 0c38fb6b ;;
	q2_bytes) echo d645920e ;;
	q3_kind) echo 56de1229 ;;
	q3_function) echo 4ad81e9a ;;
	q3_freed_by) echo 0c8c2fb7 ;;
	q4_kind) echo e7ff9617 ;;
	q4_freed_first) echo d990bc26 ;;
	q5_kind) echo 557ce92f ;;
	q5_variable) echo cb427738 ;;
	q6_byte) echo d105ae60 ;;
	q6_kasan) echo 7fa3b767 ;;
	q7_reported) echo 9d967654 ;;
	esac
}

answer() {
	sed -n "s/^$1=//p" answers.txt | tail -n 1 |
		tr 'A-Z' 'a-z' | tr -d ' \t\r()'
}

# check_answers N: every q<N>_... line of answers.txt
check_answers() {
	wrong=
	for k in $(sed -n "s/^\(q$1_[a-z_]*\)=.*/\1/p" answers.txt); do
		a=$(answer "$k")
		[ "$(printf '%s' "$a" | md5sum | cut -c1-8)" = "$(key "$k")" ] ||
			wrong="$wrong $k(${a:-empty})"
	done
	[ -z "$wrong" ] || echo "    answers.txt, wrong or missing:$wrong"
	[ -z "$wrong" ]
}

# run_part N: load the module for one part; no report, and the right result
run_part() {
	dmesg -c > /dev/null
	insmod memhunt.ko part="$1" || { echo "    insmod failed"; return 1; }
	rmmod memhunt || { echo "    rmmod failed"; return 1; }
	dmesg > "part$1.log"
	if grep -qE 'BUG: |BUG kmalloc|WARNING: |Oops' "part$1.log"; then
		echo "    the kernel reports a bug (full log: part$1.log):"
		grep -E 'BUG: |BUG kmalloc|WARNING: ' "part$1.log" |
			sed 's/^\[[^]]*\] /      /' | head -n 3
		return 1
	fi
	grep -q "memhunt: part $1 PASS" "part$1.log" && return 0
	echo "    no report, but the result is wrong"
	sed -n 's/.*memhunt: NOTE /      /p' "part$1.log"
	return 1
}

step() {
	n=$1; title=$2; ok=1
	[ "$last" -ge "$n" ] || return 0
	out=$(check_answers "$n") || ok=0
	if [ "$n" -le 6 ]; then
		out="$out${out:+
}$(run_part "$n")" || ok=0
	fi
	if [ $ok = 1 ]; then
		echo "✓ 第 $n 步：$title"
	else
		echo "✗ 第 $n 步：$title"
		echo "$out" | sed '/^$/d'
		bad=1
	fi
}

dmesg -n 1
step 1 "标签：写越界"
step 2 "采样：读越界"
step 3 "请求：释放后使用"
step 4 "传输：重复释放"
step 5 "限值：栈越界"
step 6 "通道：未初始化"
step 7 "不用 KASAN，slub_debug 看得见哪些"
exit $bad
