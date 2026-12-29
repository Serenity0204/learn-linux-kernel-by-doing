#!/bin/bash
# Measures the driver with fio in the VM and prints a Markdown table of medians.
#   projects/mynvme/bench.sh [--solution] [seconds per run] [rounds]
# Without --solution it measures your code in my/. The kernel's own nvme driver
# is built as two modules beside it, for reference; the kernel is not changed.
# Needs env/make-fio.sh once. About a quarter of an hour.
# The numbers come from an emulated machine: compare them with each other only.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../env/common.sh"
variant=my flag=
[ "${1:-}" = --solution ] && { variant=solution; flag=--solution; shift; }
secs=${1:-5} rounds=${2:-3}
[ -f "$WORK/fio/fio" ] || { echo "no fio yet: env/make-fio.sh" >&2; exit 2; }

export RUN_TAG=bench
"$ROOT/env/project" build mynvme 10 $flag > /dev/null
OUT=$WORK/projects/$CONFIG/mynvme-$variant-10-bench

# the in-tree driver, out of tree
mkdir "$OUT/ref"
cp "$LINUX"/drivers/nvme/host/{core.c,ioctl.c,sysfs.c,pr.c,pci.c,trace.c,trace.h,fault_inject.c,nvme.h,fabrics.h} "$OUT/ref/"
cat > "$OUT/ref/Kbuild" <<'K'
obj-m := nvme-core.o nvme.o
nvme-core-y := core.o ioctl.o sysfs.o pr.o trace.o fault_inject.o
nvme-y := pci.o
ccflags-y += -I$(src)
K
make -s -C "$KBUILD" M="$OUT/ref" modules

set -a; source "$here/vm.conf"; set +a
echo "measuring; progress: tail -f $OUT/bench.log"
TIMEOUT=$((900 + 60 * secs * rounds)) \
	"$ROOT/env/vm" run -d "$OUT" "sh bench.sh $secs $rounds > bench.log 2>&1" > /dev/null

python3 - "$OUT/bench.log" <<'PY'
import statistics, sys
runs = {}
for line in open(sys.argv[1]):
    f = line.split()
    if f[:1] == ["result"]:
        runs.setdefault((f[2], int(f[3]), int(f[4]), f[1]), []).append([float(x) for x in f[5:]])
if not runs:
    sys.exit("no results, see " + sys.argv[1])
print("\n| workload (4 KiB) | QD x jobs | setup | IOPS | mean clat (us) | interrupts per 100 I/Os |")
print("|---|---|---|---|---|---|")
for (rw, qd, jobs, setup), v in sorted(runs.items()):
    iops, clat, irq = (statistics.median(c) for c in zip(*v))
    print(f"| {rw} | {qd} x {jobs} | {setup} | {iops:.0f} | {clat:.0f} | {irq:.0f} |")
PY
echo "raw runs: $OUT/bench.log"
