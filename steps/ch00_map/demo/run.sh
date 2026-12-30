#!/bin/bash
# Records one read() of an ext4 file on an NVMe disk, for chapter 00.
#   steps/ch00_map/demo/run.sh [output folder]     (default: /tmp/lkd-ch00)
# Needs the base kernel and the root file system (chapter 01). The driver is
# the finished one of the mynvme project: the base kernel has no NVMe driver.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../../env/common.sh"
out=${1:-/tmp/lkd-ch00}
rm -rf "$out"
mkdir -p "$out/files"
cp "$ROOT"/projects/mynvme/src/step10/* "$here/trace.sh" "$here/readit.c" "$out/"
make -s -C "$KBUILD" M="$out" modules
"${CROSS_COMPILE}gcc" -static -O2 -Wall -o "$out/readit" "$out/readit.c"

# a 64 MiB disk with an ext4 file system that holds one 4 KiB file
# (throttled to 20 reads a second, so that the reader really has to wait)
head -c 4096 < <(yes hello) > "$out/files/hello.txt"
truncate -s 64M "$out/disk.img"
mkfs.ext4 -q -F -d "$out/files" "$out/disk.img"

SMP=4 QEMU_ARGS="-drive file=$out/disk.img,if=none,id=d0,format=raw,throttling.iops-read=20 -device nvme,drive=d0,serial=lkd0001,max_ioqpairs=4,msix_qsize=8" \
	"$ROOT/env/vm" run -d "$out" "sh trace.sh"
echo "traces: $out/trace-miss.txt $out/trace-hit.txt"
