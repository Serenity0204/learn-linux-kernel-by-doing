#!/bin/bash
# Runs on your computer: builds init.c and child.c, packs them into an initramfs,
# boots the lab kernel with it and checks what appeared on the serial console.
# Usage: host-test.sh [last step]      Variables come from env/lab.
set -u
last=${1:-5}
[ -f "$IMAGE" ] || { echo "no kernel yet, run: env/build-kernel.sh" >&2; exit 2; }
gcc=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
rm -rf root; mkdir -p root/dev root/proc root/sys
"$gcc" -static -O2 -Wall -o root/init init.c || { echo "build failed: init.c" >&2; exit 1; }
"$gcc" -static -O2 -Wall -o root/child child.c || { echo "build failed: child.c" >&2; exit 1; }
(cd root && find . | cpio -o -H newc --owner 0:0 --quiet | gzip -1) > initrd.gz

: > console.log
qemu-system-aarch64 -M virt,gic-version=3 -cpu cortex-a72 -smp 2 -m 256M \
  -kernel "$IMAGE" -initrd initrd.gz -append "console=ttyAMA0 quiet panic=-1" \
  -display none -monitor none -serial file:console.log -nic none -no-reboot 2> qemu.err &
qemu=$!
trap 'kill $qemu 2>/dev/null; wait $qemu 2>/dev/null' EXIT
trap 'exit 130' INT TERM

# Until your init powers off, the VM runs forever: stop it once the console has been quiet for 3 s.
exited=0 size=0 quiet=0
for ((tick = 0; tick < 200; tick++)); do           # 20 s at most
  kill -0 $qemu 2>/dev/null || { exited=1; break; }
  sleep 0.1
  new=$(stat -c %s console.log)
  if [ "$new" = "$size" ]; then quiet=$((quiet + 1)); else quiet=0 size=$new; fi
  [ "$size" -gt 0 ] && [ $quiet -ge 30 ] && break
done
tr -d '\r' < console.log > out.log
grep -v 'terminating on signal' qemu.err >&2 || true

has() { grep -Eq -- "$1" out.log; }
fail() {
  echo "✗ step $n: ${title[$n]}"
  echo "    $1"
  echo "--- serial console (last 15 lines, full log: $PWD/out.log)"
  grep -E '^(init|child|grandchild):|Kernel panic|reboot:' out.log | tail -n 15
  exit 1
}
title=([1]="print a line and stay alive" [2]="mount proc and sysfs" [3]="run a second program and wait for it"
       [4]="reap adopted orphans" [5]="power off cleanly")

step1() {
  has '^init: hello from pid 1$' || fail "expected the line: init: hello from pid 1"
  ! has 'Kernel panic' || fail "the kernel panicked: PID 1 must never exit"
}
step2() {
  has '^init: kernel: Linux version 6\.18' || fail "expected: init: kernel: <first line of /proc/version>"
  has '^init: cpus online: 0-1$' || fail "expected: init: cpus online: 0-1"
}
step3() {
  child=$(sed -n 's/^child: pid=\([0-9]*\) ppid=1$/\1/p' out.log | head -n 1)
  [ -n "$child" ] || fail "expected: child: pid=<pid> ppid=1"
  has "^init: child $child exited with status 7\$" || fail "expected: init: child $child exited with status 7"
}
step4() {
  pids=$(sed -n 's/^grandchild: pid=\([0-9]*\) new ppid=1$/\1/p' out.log)
  [ "$(echo $pids | wc -w)" = 3 ] || fail "expected 3 lines: grandchild: pid=<pid> new ppid=1"
  statuses=
  for p in $pids; do
    s=$(sed -n "s/^init: reaped pid $p status \([0-9]*\)\$/\1/p" out.log)
    [ -n "$s" ] || fail "grandchild $p was never reaped: expected: init: reaped pid $p status <n>"
    statuses="$statuses$s "
  done
  [ "$(printf '%s\n' $statuses | sort | xargs)" = "1 2 3" ] || fail "expected exit statuses 1 2 3, got $statuses"
  has '^init: no children left$' || fail "expected: init: no children left"
}
step5() {
  has 'reboot: Power down' || fail "the machine was not powered off (no 'reboot: Power down')"
  ! has 'Kernel panic' || fail "the kernel panicked"
  [ $exited = 1 ] || fail "QEMU did not exit by itself"
}
for ((n = 1; n <= last && n <= 5; n++)); do
  step$n
  echo "✓ step $n: ${title[$n]}"
done
