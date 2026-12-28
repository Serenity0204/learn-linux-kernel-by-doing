#!/bin/bash
# Builds the small root file system: a static busybox and one init script.
set -euo pipefail
source "$(dirname "$0")/common.sh"
mkdir -p "$WORK"; tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
base=http://ports.ubuntu.com/ubuntu-ports
curl -fsSL $base/dists/noble/main/binary-arm64/Packages.gz | gunzip > "$tmp/packages"
file=$(awk '/^Package: busybox-static$/{f=1} f&&/^Filename:/{print $2; exit}' "$tmp/packages")
curl -fsSL "$base/$file" -o "$tmp/busybox.deb"
mkdir "$tmp/deb" "$tmp/root"; dpkg-deb -x "$tmp/busybox.deb" "$tmp/deb"
cd "$tmp/root"; mkdir -p bin sbin etc proc sys dev tmp mnt root
cp "$(find "$tmp/deb" -name busybox -type f)" bin/busybox
qemu-aarch64-static bin/busybox --list-full 2>/dev/null | while read -r p; do
  mkdir -p "$(dirname "$p")"; [ -e "$p" ] || ln -s /bin/busybox "$p"; done
install -m 755 "$ROOT/env/init" init
echo 'root:x:0:0:root:/root:/bin/sh' > etc/passwd
find . | cpio -o -H newc --owner 0:0 --quiet | gzip -9 > "$INITRD"
echo "initramfs: $INITRD ($(du -h "$INITRD" | cut -f1))"
