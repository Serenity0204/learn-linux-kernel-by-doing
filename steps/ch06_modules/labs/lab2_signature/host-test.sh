# Runs on your computer, in a copy of your folder. $1 = the last step to test (default: 5).
# Builds the modules (your scripts decide how), boots the lab kernel, runs vm-test.sh.
set -u
last=${1:-5}
here=$(pwd)
lab=$ROOT/steps/ch06_modules/labs/lab2_signature
export BASE=$WORK/build-base MODSIG=$WORK/build-modsig OLD=$here/old/Module.symvers

if [ ! -f "$MODSIG/arch/arm64/boot/Image" ] || [ ! -f "$MODSIG/certs/signing_key.pem" ]; then
	echo "this lab needs its own kernel, once: steps/ch06_modules/labs/lab2_signature/build-kernel.sh"
	exit 2
fi
command -v modprobe > /dev/null || { echo "modprobe not found: sudo apt install kmod"; exit 2; }
command -v openssl > /dev/null || { echo "openssl not found: sudo apt install openssl"; exit 2; }

build() { make -s -C "$MODSIG" M="$1" "${@:2}" modules; }

# last month's lkdmath, and today's
cp -r "$lab/old" "$here/old"
build "$here/old" || exit 1
build "$here/lkdmath" || exit 1
# a report.ko built a month ago, for step 5
build "$here/old/report" KBUILD_EXTRA_SYMBOLS="$OLD" || exit 1

sh build.sh hello || { echo "✗ 第 1 步：sh build.sh hello 失败"; exit 1; }
if [ "$last" -ge 2 ]; then
	sh build.sh report || { echo "✗ 第 2 步：sh build.sh report 编译失败（看上面的错误）"; exit 1; }
fi

if [ "$last" -ge 3 ]; then
	key=$MODSIG/certs/signing_key
	cp hello/hello.ko signed.ko
	sh sign.sh "$here/signed.ko" "$MODSIG" > sign.log 2>&1 || rm -f signed.ko
	# the same module, signed by somebody else; and a signed one changed afterwards
	openssl req -new -nodes -sha256 -days 2 -batch -x509 -newkey rsa:2048 -subj "/CN=someone else/" \
		-keyout other.pem -outform DER -out other.x509 2> /dev/null
	cp hello/hello.ko foreign.ko
	"$MODSIG/scripts/sign-file" sha256 other.pem other.x509 foreign.ko
	cp hello/hello.ko tampered.ko
	"$MODSIG/scripts/sign-file" sha256 "$key.pem" "$key.x509" tampered.ko
	at=$(grep -abo 'hello: loaded' tampered.ko | head -1 | cut -d: -f1)
	printf J | dd of=tampered.ko bs=1 seek="$at" conv=notrunc 2> /dev/null
fi

vmlast=$last
[ "$last" -lt 4 ] || vmlast=4
CONFIG=modsig "$ROOT/env/vm" run -d "$here" "sh vm-test.sh $vmlast" || exit 1
[ "$last" -ge 5 ] || exit 0

# step 5 runs here: check.sh is a tool for your computer
step5() {
	sym="$here/lkdmath/Module.symvers"
	kernel="$MODSIG/Module.symvers"
	out=$(sh check.sh old/report/report.ko "$sym" "$kernel")
	code=$?
	[ $code = 1 ] || { echo "    stale report.ko: expected exit status 1, got $code"; return 1; }
	old=$(awk '$2 == "lkd_sum" {print $1}' "$OLD")
	new=$(awk '$2 == "lkd_sum" {print $1}' "$sym")
	echo "$out" | grep lkd_sum | grep "$old" | grep -q "$new" ||
		{ echo "    expected a line with lkd_sum, $old and $new, got: ${out:-nothing}"; return 1; }
	[ "$(echo "$out" | grep -c .)" = 1 ] || { echo "    only lkd_sum differs, but it prints:"; echo "$out"; return 1; }
	out=$(sh check.sh report/report.ko "$sym" "$kernel") || { echo "    good report.ko: exit status is not 0: $out"; return 1; }
	[ -z "$out" ] || { echo "    good report.ko: expected no output, got: $out"; return 1; }
	out=$(sh check.sh report/report.ko "$kernel")
	[ $? = 1 ] && echo "$out" | grep -q lkd_sum ||
		{ echo "    without lkdmath's symvers lkd_sum has no exporter: expected a line and exit 1"; return 1; }
}
if msg=$(step5 2>&1); then
	echo "✓ 第 5 步：check.sh 在加载前找出版本不符"
else
	echo "✗ 第 5 步：check.sh 在加载前找出版本不符"
	echo "$msg"
	exit 1
fi
