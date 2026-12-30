#!/bin/bash
# Builds the x86_64 kernel of lab 26/2 (about 2 minutes with 3 jobs, about 0.3 GB).
# It uses the same kernel source as env/build-kernel.sh and its own build folder.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../../../../env/common.sh"
[ -d "$LINUX" ] || { echo "no kernel source yet: run env/build-kernel.sh first" >&2; exit 2; }
B=$WORK/build-x86
cross=; [ "$(uname -m)" = x86_64 ] || cross=x86_64-linux-gnu-
m() { make -C "$LINUX" O="$B" ARCH=x86_64 CROSS_COMPILE="$cross" "$@"; }
mkdir -p "$B"
m -s allnoconfig
"$LINUX/scripts/kconfig/merge_config.sh" -m -O "$B" "$B/.config" "$here/x86.config" > "$B/merge.log"
m -s olddefconfig
grep '=y' "$here/x86.config" | while read -r line; do
  grep -qxF "$line" "$B/.config" || echo "warning: $line was dropped" >&2
done
m -j"${JOBS:-$(nproc)}" bzImage modules
echo "kernel: $B/arch/x86/boot/bzImage"
