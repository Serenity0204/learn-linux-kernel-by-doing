#!/bin/bash
# Usage: env/build-kernel.sh [base|debug|blkdebug|kcsan|bpf|virt]    Downloads (once) and builds the kernel.
set -euo pipefail
[ $# -gt 0 ] && export CONFIG=$1
source "$(dirname "$0")/common.sh"
mkdir -p "$WORK"
[ -d "$LINUX" ] || git clone --depth 1 -b "v$KVER" https://github.com/gregkh/linux "$LINUX"
fragments=("$ROOT/env/configs/base.config")
[ "$CONFIG" = base ] || fragments+=("$ROOT/env/configs/$CONFIG.config")
mkdir -p "$KBUILD"
make -s -C "$LINUX" O="$KBUILD" allnoconfig
"$LINUX/scripts/kconfig/merge_config.sh" -m -O "$KBUILD" "$KBUILD/.config" "${fragments[@]}" > "$KBUILD/merge.log"
make -s -C "$LINUX" O="$KBUILD" olddefconfig
# An option that did not survive has a missing dependency: say so instead of failing later.
for f in "${fragments[@]}"; do
  grep -E '^CONFIG_.*=y' "$f" | while read -r line; do
    # (unless a fragment switches it off on purpose)
    grep -qxF "$line" "$KBUILD/.config" || grep -qxF "# ${line%=y} is not set" "${fragments[@]}" || echo "warning: $line was dropped" >&2
  done
done
make -C "$LINUX" O="$KBUILD" -j"$(nproc)" Image modules scripts_gdb
echo "kernel: $KBUILD/arch/arm64/boot/Image"
