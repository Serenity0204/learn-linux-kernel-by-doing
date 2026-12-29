# Runs on your computer. $1 = the last step to test (default: 6).
# lockdep switches itself off after its first report, so every step gets a
# freshly booted VM.
last=${1:-6}
bad=0

make -s -C "$KBUILD" M="$PWD" modules || { echo "✗ build failed"; exit 1; }
for step in 1 2 3 4 5 6; do
	[ "$last" -ge "$step" ] || continue
	LOGLEVEL=1 TIMEOUT=${TIMEOUT:-90} "$ROOT/env/vm" run -d "$PWD" "sh vmtest.sh $step"
	rc=$?
	[ $rc = 0 ] && continue
	bad=1
	[ $rc = 1 ] || echo "✗ 第 $step 步：the VM did not finish (exit $rc)"
done
echo "logs: $PWD/step*.log, $PWD/kmemleak.log"
exit $bad
