# Runs on your computer. $1 = the last step to test (default: 5).
# The dump is kept in a folder next to the build folder and is only made again when your
# kload.c or capture.sh changes: the addresses and pids in your answers stay valid.
# NEW_DUMP=1 throws it away and makes a fresh one.
last=${1:-5}
lab=$(ls -d "$ROOT"/steps/ch26_*/labs/lab1_vmcore)
dump=$OUT.dump
drgn=${DRGN:-$WORK/drgn/bin/drgn}
[ -x "$drgn" ] || drgn=$(command -v drgn) || {
	echo "✗ drgn is missing: python3 -m venv $WORK/drgn && $WORK/drgn/bin/pip install drgn"; exit 1; }

stamp=$(cat capture.sh user/kload.c "$lab/bug/lkdstore.c" "$KBUILD/.config" | sha256sum)
[ -z "${NEW_DUMP:-}" ] || rm -rf "$dump"
[ -f "$dump/vmcore" ] && [ "$(cat "$dump/stamp" 2>/dev/null)" = "$stamp" ] || {
	rm -rf "$dump"; mkdir -p "$dump/user"
	cp "$lab"/bug/{Kbuild,lkdstore.c} "$dump/"
	make -s -C "$KBUILD" M="$dump" modules || { echo "✗ build of the buggy module failed"; exit 1; }
	"${CROSS_COMPILE}gcc" -static -O2 -Wall -o "$dump/user/kload" user/kload.c ||
		{ echo "✗ 第 1 步：kload.c 编译失败"; exit 1; }
	cp "$IMAGE" "$dump/Image"; cp "$INITRD" "$dump/initrd"; cp capture.sh "$dump/"
	TIMEOUT=${TIMEOUT:-240} "$ROOT/env/vm" run -d "$dump" "sh capture.sh" > "$dump/serial.log" 2>&1
	echo "$stamp" > "$dump/stamp"
	rm -f "$dump/Image" "$dump/initrd"
}

# step 1: is it really a memory image of the crashed kernel?
if [ -f "$dump/vmcore" ] && readelf -h "$dump/vmcore" 2>/dev/null | grep -q 'CORE' &&
   readelf -n "$dump/vmcore" 2>/dev/null | grep -q VMCOREINFO; then
	echo "✓ 第 1 步：拿到了 vmcore（$(du -h "$dump/vmcore" | cut -f1)）：$dump/vmcore"
else
	echo "✗ 第 1 步：没有得到 vmcore。虚拟机控制台的最后几行（全部在 $dump/serial.log）："
	tail -8 "$dump/serial.log" | sed 's/^/    /'
	rm -f "$dump/stamp"
	exit 1
fi
# the gate runs several copies side by side: do not leave 300 MB behind for each
[ -z "${RUN_TAG:-}" ] || trap 'rm -rf "$dump"' EXIT
[ "$last" -ge 2 ] || exit 0

run_drgn() {	# run_drgn <script> <output>
	"$drgn" -c "$dump/vmcore" -s "$KBUILD/vmlinux" -s "$dump/lkdstore.ko" "$1" > "$2" 2> "$2.err"
}
run_drgn "$lab/solution/analyze.py" truth.txt ||
	{ echo "✗ the reference script failed on this dump:"; tail -3 truth.txt.err; exit 1; }
run_drgn analyze.py answers.txt || { echo "    your analyze.py stopped with an error:"; tail -3 answers.txt.err; }

# 0x10 and 16 are the same answer
norm() {
	local v=${1// /}
	[[ $v =~ ^(0[xX][0-9a-fA-F]+|[0-9]+)$ ]] && printf '%u' "$v" 2>/dev/null || printf '%s' "$v"
}
titles=("" "" "谁在哪里崩溃" "是哪个对象" "谁释放了它" "谁拿着锁")
keys=("" "" "crash_pid crash_comm crash_func crash_addr" "object_addr slab_cache freed_id"
      "free_pid free_comm free_func" "waiter_pid owner_pid owner_waits_in")
bad=0
for ((n = 2; n <= last && n <= 5; n++)); do
	wrong=
	for k in ${keys[n]}; do
		want=$(sed -n "s/^$k=//p" truth.txt); got=$(sed -n "s/^$k=//p" answers.txt | tail -1)
		[ -n "$want" ] || { echo "✗ the reference script gave no $k"; exit 1; }
		[ "$(norm "$got")" = "$(norm "$want")" ] || wrong="$wrong $k(${got:-空})"
	done
	if [ -z "$wrong" ]; then
		echo "✓ 第 $n 步：${titles[n]}"
	else
		echo "✗ 第 $n 步：${titles[n]}。不对或没填：$wrong"; bad=1
	fi
done
exit $bad
