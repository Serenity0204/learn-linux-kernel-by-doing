#!/bin/bash
# Lab 06/2 needs a kernel with MODVERSIONS and MODULE_SIG. This builds it, once,
# into $LKD_WORK/build-modsig. Your other kernels are not touched.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
source "$here/../../../../env/common.sh"
[ -d "$LINUX" ] || { echo "no kernel source yet, run: env/build-kernel.sh" >&2; exit 2; }
out=$WORK/build-modsig
mkdir -p "$out"
make -s -C "$LINUX" O="$out" allnoconfig
"$LINUX/scripts/kconfig/merge_config.sh" -m -O "$out" "$out/.config" \
	"$ROOT/env/configs/base.config" "$here/modsig.config" > "$out/merge.log"
make -s -C "$LINUX" O="$out" olddefconfig
for opt in MODVERSIONS MODULE_SIG; do
	grep -qx "CONFIG_$opt=y" "$out/.config" || { echo "CONFIG_$opt was dropped" >&2; exit 1; }
done
make -s -C "$LINUX" O="$out" -j"$(nproc)" Image modules
echo "kernel: $out/arch/arm64/boot/Image"
