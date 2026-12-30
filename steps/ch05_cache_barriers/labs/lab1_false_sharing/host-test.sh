# Runs on your computer: the emulator has no caches, so this lab needs no VM.
# $1 = the last step to test (default: 4).
last=${1:-4}
bad=0

make -s -C user || { echo "✗ build failed"; exit 1; }
titles=("" "两个线程各数各的" "分开两个缓存行" "只读字段的邻居" "延迟和工作集大小")
for step in 1 2 3 4; do
	[ "$last" -ge $step ] && [ $bad = 0 ] || continue	# the steps build on each other
	if out=$(timeout 300 ./user/bench $step 2>&1); then
		echo "✓ 第 $step 步：${titles[$step]}"
	else
		echo "✗ 第 $step 步：${titles[$step]}"
		bad=1
	fi
	echo "$out"
done
exit $bad
