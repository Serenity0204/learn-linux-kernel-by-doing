# Runs on your computer. $1 = the last case to test (default: 5).
# Every crash damages the kernel, so every run gets a freshly booted VM.
# The crashes come from the untouched starter driver, built here with your
# compiler: the reports and the right answers stay the same after your repair.
last=${1:-5}
bad=0
src=$(ls -d "$ROOT"/steps/ch24_*/labs/lab1_oops/starter)

mkdir -p evidence
cp "$src/Kbuild" "$src/faulty.c" evidence/
make -s -C "$KBUILD" M="$PWD/evidence" modules || { echo "✗ build of the original driver failed"; exit 1; }
make -s -C "$KBUILD" M="$PWD" modules || { echo "✗ build failed"; exit 1; }

vm() { TIMEOUT=${TIMEOUT:-60} "$ROOT/env/vm" run -d "$PWD" "sh vmtest.sh $1 $2"; }

# "func+0x1c/0x80" of the pc or lr line
where() { sed -n "s/.*] $2 : \([^ ]*\) \[faulty\].*/\1/p" "report$1.log" | head -1; }
plain() { echo "${1%%[.+]*}"; }
# source line of func+off/size; $2 = bytes to step back (4: the call before lr)
line() {
	local sym=${1%%+*} rest=${1#*+}
	local off=${rest%/*} size=${rest#*/}

	"$LINUX/scripts/faddr2line" evidence/faulty.ko \
		"$sym+$(printf '0x%x' $((off - $2)))/$size" 2>/dev/null |
		grep -o 'faulty\.c:[0-9]*' | head -1 | cut -d: -f2
}
base_register() {
	grep 'Code:' "report$1.log" | head -1 |
		"$LINUX/scripts/decodecode" 2>/dev/null |
		sed -n '/starting with the faulting/,$p' | grep -m1 '0:' |
		sed -n 's/.*\[\(x[0-9]*\).*/\1/p'
}
register_value() {
	grep -o "\b$2 *: [0-9a-f]\{16\}" "report$1.log" | head -1 | awk '{print $NF}'
}
address() {
	sed -n 's/.*virtual address \([0-9a-f]*\).*/\1/p' "report$1.log" | head -1
}

truth() {
	local n=$1 pc lr

	pc=$(where $n pc); lr=$(where $n lr)
	case $n in
	1) echo "function $(plain "$pc")"; echo "line $(line "$pc" 0)"
	   echo "register $(base_register 1)"; echo "member samples" ;;
	2) echo "function $(plain "$lr")"; echo "line $(line "$lr" 4)"
	   echo "value $(address 2)" ;;
	3) echo "function $(plain "$pc")"; echo "line $(line "$pc" 0)"
	   echo "value $(register_value 3 "$(base_register 3)")"; echo "member counter" ;;
	4) echo "function $(plain "$pc")"; echo "line $(line "$pc" 0)"
	   echo "address $(address 4)" ;;
	5) echo "function $(plain "$pc")"; echo "line $(line "$pc" 0)"
	   echo "lock faulty_lock"; echo "state $(cat state5)" ;;
	esac
}

norm() { echo "$1" | tr 'A-Z' 'a-z' | tr -d ' \r' | sed 's/^0x//; s/(.*//'; }

check_answers() {
	local n=$1 key want got wrong=""

	while read -r key want; do
		got=$(sed -n "s/^q${n}_$key=//p" answers.txt | tail -1)
		[ -n "$want" ] || { echo "    cannot compute q${n}_$key, see report$n.log"; return 1; }
		[ "$(norm "$got")" = "$(norm "$want")" ] ||
			wrong="$wrong q${n}_$key(${got:-empty})"
	done <<-EOT
	$(truth "$n")
	EOT
	[ -z "$wrong" ] || { echo "    wrong or missing:$wrong"; return 1; }
}

for n in 1 2 3 4 5; do
	[ "$last" -ge "$n" ] || continue
	vm $n crash > vm$n.log 2>&1
	if [ ! -s report$n.log ]; then
		echo "✗ 第 $n 步：no report from the VM"; tail -5 vm$n.log; bad=1; continue
	fi
	ok=1
	check_answers $n || ok=0
	out=$(vm $n fixed 2>&1) || { ok=0; echo "$out" | tail -4; }
	if [ $ok = 1 ]; then
		echo "✓ 第 $n 步：案件 $n"
	else
		echo "✗ 第 $n 步：案件 $n（报告：$PWD/report$n.log）"
		bad=1
	fi
done
exit $bad
