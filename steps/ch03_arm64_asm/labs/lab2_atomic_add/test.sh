# Runs inside the VM. $1 = the last step to test (default: 4).
last=${1:-4}

# no shortcuts: look at the source without its comments
src=$(awk '{
	while (1) {
		if (in_c) { e = index($0, "*/"); if (!e) { $0 = ""; break }; $0 = substr($0, e + 2); in_c = 0 }
		s = index($0, "/*"); if (!s) break
		rest = substr($0, s + 2); $0 = substr($0, 1, s - 1); e = index(rest, "*/")
		if (e) $0 = $0 " " substr(rest, e + 2); else { in_c = 1; break }
	}
	sub(/\/\/.*/, ""); print
}' my_atomic.h)
banned=$(echo "$src" | grep -Eo '[A-Za-z0-9_]+' | grep -Ex '(__atomic|__sync)_.*|(__ll_sc_|__lse_|arch_|raw_)?_?atomic(64|_long)?_(add|andnot|and|or|xor|sub|inc|dec|fetch|cmpxchg|try_cmpxchg|xchg|set)[a-z0-9_]*|(__ll_sc_|__lse_|arch_|raw_)?_*(try_)?(cmpxchg|xchg)[a-z0-9_]*|__lse_ll_sc_body|refcount_[a-z_]+|this_cpu_[a-z0-9_]+|[a-z_]*spin_lock[a-z_]*|mutex_lock|local_irq_[a-z]+|preempt_disable')
if [ -n "$banned" ]; then
	echo "✗ my_atomic.h uses a shortcut:" $banned
	exit 1
fi

insmod atomtest.ko step=$last || { echo "✗ insmod atomtest.ko failed"; exit 1; }
log=$(dmesg | sed -n 's/.*atomtest: //p')
rmmod atomtest

title() {
	case $1 in
	1) echo "plain_fetch_add：ldr、add、str（不是原子的）" ;;
	2) echo "llsc_fetch_add：ldxr、stxr 循环" ;;
	3) echo "lse_fetch_add：一条 ldadd" ;;
	4) echo "my_add：两条路径，和内核的 atomic_add 混用" ;;
	esac
}

n=1
while [ $n -le $last ] && [ $n -le 4 ]; do
	if [ $n = 1 ] && echo "$log" | grep -qx "PASS 1" &&
	   ! echo "$src" | sed -n '/plain_fetch_add(int/,/^}/p' | grep -Ewq 'asm|__asm__'; then
		echo "✗ 第 1 步：$(title 1)"
		echo "    plain_fetch_add has to be written in inline assembly, not in C"
		exit 1
	fi
	if echo "$log" | grep -qx "PASS $n"; then
		echo "✓ 第 $n 步：$(title $n)"
		[ $n != 1 ] || echo "$log" | grep '^plain:' | sed 's/^/    /'
	else
		echo "✗ 第 $n 步：$(title $n)"
		echo "$log" | sed -n "s/^FAIL $n: /    /p"
		exit 1
	fi
	n=$((n + 1))
done

if dmesg | grep -Eq 'BUG:|WARNING:|Oops|Call trace|Unable to handle'; then
	echo "✗ the kernel log has a warning or an oops, see dmesg"
	exit 1
fi
