#!/bin/bash
# Runs on your computer: boots the lab kernel frozen with a GDB port, runs your boot.gdb
# in batch mode and checks what GDB printed.
# Usage: host-test.sh [last step]      Variables come from env/lab.
set -u
last=${1:-6}
[ -f "$IMAGE" ] && [ -f "$INITRD" ] || { echo "run env/build-kernel.sh and env/make-rootfs.sh first" >&2; exit 2; }
qemu=
trap '[ -z "$qemu" ] || { kill $qemu 2>/dev/null; wait $qemu 2>/dev/null; }' EXIT
trap 'exit 130' INT TERM

listening() {  # is 127.0.0.1:$port in state LISTEN?
  grep -q "0100007F:$(printf '%04X' "$port") 00000000:0000 0A" /proc/net/tcp
}
for try in 1 2 3 4 5; do
  port=$((20000 + RANDOM % 20000))
  listening && continue
  qemu-system-aarch64 -M virt,gic-version=3 -cpu cortex-a72 -smp 2 -m 512M \
    -kernel "$IMAGE" -initrd "$INITRD" -append "console=ttyAMA0 nokaslr panic=-1" \
    -display none -monitor none -serial file:console.log -nic none -no-reboot \
    -S -gdb tcp:127.0.0.1:$port 2> qemu.err &
  qemu=$!
  while kill -0 $qemu 2>/dev/null && ! listening; do sleep 0.1; done
  kill -0 $qemu 2>/dev/null && break
  qemu=                                            # the port was taken: try another one
done
[ -n "$qemu" ] || { echo "could not start QEMU:"; cat qemu.err; exit 2; }

# Our own count, taken where your script leaves the machine stopped.
cat > check.gdb <<'END'
echo \n@@check@@\n
info symbol $pc
set $coff = (unsigned long)&((struct task_struct *)0)->tasks
set $cn = 1
set $ck = 0
set $cp = init_task.tasks.next
while $cp != &init_task.tasks && $cn < 1000
  set $ct = (struct task_struct *)((char *)$cp - $coff)
  set $cn = $cn + 1
  if $ct->real_parent->pid == 2
    set $ck = $ck + 1
  end
  set $cp = $cp->next
end
printf "check: tasks=%d kthreadd_children=%d\n", $cn, $ck
END
timeout 40 gdb-multiarch -nx -batch -iex "add-auto-load-safe-path $WORK" -iex "add-auto-load-safe-path $LINUX" \
  "$KBUILD/vmlinux" -ex "target remote 127.0.0.1:$port" -x boot.gdb -x check.gdb > gdb.log 2>&1 < /dev/null
code=$?
sed '/^@@check@@$/,$d' gdb.log > out.log

has() { grep -Eq -- "$1" out.log; }
fail() {
  echo "✗ step $n: ${title[$n]}"
  echo "    $1"
  [ $code != 124 ] || echo "    GDB was stopped after 40 s: did you 'continue' with no breakpoint ahead?"
  echo "--- GDB output (last 12 lines, full log: $PWD/out.log)"
  tail -n 12 out.log | cut -c1-160
  exit 1
}
title=([1]="stop at start_kernel" [2]="show the backtrace" [3]="print linux_banner"
       [4]="stop before /init runs" [5]="read task_structs" [6]="detective question")

step1() { has 'hit .*reakpoint [0-9]+, start_kernel \(' || fail "GDB never stopped at start_kernel"; }
step2() { has '^#1 .* in __primary_switched ' || fail "expected a backtrace whose frame #1 is __primary_switched"; }
step3() { has '"Linux version 6\.18' || fail "expected the text of linux_banner"; }
step4() {
  has 'hit .*reakpoint [0-9]+, run_init_process \(init_filename=.*"/init"' || fail "expected a stop in run_init_process for /init"
  has '^current: pid=1 comm=swapper/0$' || fail "expected the line: current: pid=<pid> comm=<name> of the running task"
}
step5() {
  has '^init_task: pid=0 comm=swapper/0$' || fail "expected: init_task: pid=... comm=... (read while stopped before /init)"
  has '^next task: pid=1 comm=swapper/0$' || fail "expected: next task: pid=... comm=... of the task after init_task"
}
step6() {
  grep -q '^run_init_process ' gdb.log || fail "your script must end stopped in run_init_process (do not continue further)"
  want=$(sed -n 's/^check: /answer: /p' gdb.log)
  grep -qxF -- "$want" out.log || fail "no line 'answer: tasks=<n> kthreadd_children=<m>' with the right numbers"
}
for ((n = 1; n <= last && n <= 6; n++)); do
  step$n
  echo "✓ step $n: ${title[$n]}"
done
