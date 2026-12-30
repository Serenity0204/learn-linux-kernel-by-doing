# Runs on your computer. $1 = the last step to test (default: 3).
# The crash is kept in a folder next to the build folder, so that the numbers in your
# answers stay valid. NEW_DUMP=1 makes a new one (another way through the code, other numbers).
last=${1:-3}
lab=$(ls -d "$ROOT"/steps/ch26_*/labs/lab2_x86_stack)
case_dir=$OUT.case
kbuild=$WORK/build-x86
[ -f "$kbuild/arch/x86/boot/bzImage" ] || { echo "✗ no x86 kernel yet, run: $lab/kernel/build.sh"; exit 2; }
cross=; [ "$(uname -m)" = x86_64 ] || cross=x86_64-linux-gnu-

stamp=$(cat "$lab"/case/{Kbuild,lkdx.c,init.c} "$kbuild/.config" | sha256sum)
[ -z "${NEW_DUMP:-}" ] || rm -rf "$case_dir"
[ -f "$case_dir/report.txt" ] && [ "$(cat "$case_dir/stamp" 2>/dev/null)" = "$stamp" ] || {
	rm -rf "$case_dir"; mkdir -p "$case_dir/root"
	cp "$lab"/case/{Kbuild,lkdx.c} "$case_dir/"
	make -s -C "$kbuild" ARCH=x86_64 CROSS_COMPILE="$cross" M="$case_dir" modules ||
		{ echo "✗ build of the module failed"; exit 1; }
	"${cross}gcc" -static -Os -Wall -o "$case_dir/root/init" "$lab/case/init.c" || exit 1
	cp "$case_dir/lkdx.ko" "$case_dir/root/"
	(cd "$case_dir/root" && find . | cpio -o -H newc --owner 0:0 --quiet | gzip) > "$case_dir/initrd"
	timeout --foreground "${TIMEOUT:-120}" qemu-system-x86_64 -m 256M -nographic -no-reboot -nic none \
		-kernel "$kbuild/arch/x86/boot/bzImage" -initrd "$case_dir/initrd" \
		-append "console=ttyS0 panic=-1" < /dev/null 2>/dev/null | tr -d '\r' > "$case_dir/serial.log"
	grep -q 'lkdx stack:' "$case_dir/serial.log" ||
		{ echo "✗ the VM gave no crash report, see $case_dir/serial.log"; exit 1; }
	# What you get: the oops without its call trace, the module's symbols, the raw stack.
	sed -n '/] BUG: /,/Kernel panic/p' "$case_dir/serial.log" |
		sed -e '/] Call Trace:/,/<\/TASK>/d' -e '/lkdx /d' -e '/Kernel panic/d' > "$case_dir/report.txt"
	grep -E 'lkdx (map|stack):' "$case_dir/serial.log" >> "$case_dir/report.txt"
	nm -n "$kbuild/vmlinux" | grep -i ' t ' > "$case_dir/System.map"
	cp "$kbuild/vmlinux" "$case_dir/"
	rm -rf "$case_dir/root" "$case_dir/initrd"
	echo "$stamp" > "$case_dir/stamp"
}
echo "现场在 $case_dir（report.txt、System.map、lkdx.ko、vmlinux）"
[ -z "${RUN_TAG:-}" ] || trap 'rm -rf "$case_dir"' EXIT

# the reference answers: from unwind.py, checked against the kernel's own call trace
# (which you do not get) and against the two numbers the module printed for the test
python3 -I "$lab/solution/unwind.py" "$case_dir" > truth.txt 2> truth.err ||
	{ echo "✗ the reference script failed:"; tail -3 truth.err; exit 1; }
orc=$(sed -n '/] Call Trace:/,/<\/TASK>/p' "$case_dir/serial.log" |
	sed -n 's/^\[[^]]*\]  \([A-Za-z0-9_.]*\)+0x.*/\1/p' | sed '/^do_one_initcall$/q' |
	sed 's/^init_module$/lkdx_init/' | paste -sd' ')
rip=$(sed -n 's/.*] RIP: 0010:\([A-Za-z0-9_]*\)+.*/\1/p' "$case_dir/serial.log" | head -1)
[ "$(sed -n 's/^chain=//p' truth.txt)" = "$rip $orc" ] ||
	{ echo "✗ the reference script disagrees with the kernel: $rip $orc"; exit 1; }
for k in req_id sector; do
	[ "$(sed -n "s/^$k=//p" truth.txt)" = "$(sed -n "s/.*lkdx truth: $k=//p" "$case_dir/serial.log" | head -1)" ] ||
		{ echo "✗ the reference script gave the wrong $k"; exit 1; }
done

# your answers: unwind.py if you wrote one, otherwise answers.txt
if [ -f unwind.py ]; then
	python3 unwind.py "$case_dir" > answers.txt || echo "    your unwind.py stopped with an error"
fi
# upper or lower case, with or without 0x and leading zeros, commas or spaces
norm() {
	local w out=
	for w in ${1//,/ }; do
		w=${w#0x}
		[[ $w =~ ^[0-9a-fA-F]+$ ]] && w=$(echo "$w" | tr A-F a-f | sed 's/^0*//')
		out+="$w "
	done
	echo "$out"
}
titles=("" "栈上哪些字像返回地址" "真正的调用链" "栈里保存的值")
keys=("" "candidates" "chain ret_slots" "req_id sector")
bad=0
for ((n = 1; n <= last && n <= 3; n++)); do
	wrong=
	for k in ${keys[n]}; do
		want=$(sed -n "s/^$k=//p" truth.txt); got=$(sed -n "s/^$k=//p" answers.txt 2>/dev/null | tail -1)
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
