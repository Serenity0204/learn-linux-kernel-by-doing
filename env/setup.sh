#!/bin/bash
# Installs everything the labs need. For Ubuntu 24.04 (also works in WSL2 and in a VM).
set -euo pipefail
sudo=; [ "$(id -u)" = 0 ] || sudo=sudo
$sudo apt-get update
$sudo apt-get install -y --no-install-recommends git build-essential bc bison flex cpio curl python3 \
  libelf-dev libssl-dev openssl kmod libncurses-dev gcc-aarch64-linux-gnu libc6-dev-arm64-cross \
  qemu-system-arm qemu-user-static gdb-multiarch sparse device-tree-compiler git-email cscope \
  dwarves clang mmdebstrap e2fsprogs fakeroot python3-venv qemu-system-x86
# lab 26/2 builds an x86_64 kernel; other computers need a cross compiler for it
[ "$(uname -m)" = x86_64 ] || $sudo apt-get install -y --no-install-recommends gcc-x86-64-linux-gnu
echo "done. next: env/build-kernel.sh && env/make-rootfs.sh"
