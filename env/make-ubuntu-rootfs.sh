#!/bin/bash
# A larger root file system for the chapters that need real tools: Ubuntu 24.04 arm64 with
# perf, bpftool, bpftrace and libbpf. Chapters 25 and 26, kscope and xlb use it.
#   env/make-ubuntu-rootfs.sh
# Result: $WORK/ubuntu-arm64.ext4 (a disk image for the VM) and $WORK/ubuntu-arm64/ (the same
# files; programs for the VM are linked against the libraries in it). About 1 GB together.
# Run it as a normal user; sudo is not needed. Needs on your computer (env/setup.sh installs them):
# mmdebstrap, e2fsprogs, qemu-user-static, fakeroot.
# Extra packages: env/make-ubuntu-rootfs.sh strace,ethtool
# The new files replace the old ones only when everything has worked.
set -euo pipefail
source "$(dirname "$0")/common.sh"
PATH=$PATH:/usr/sbin:/sbin    # mkfs.ext4
for t in mmdebstrap mkfs.ext4 fakeroot; do
  command -v $t > /dev/null ||
    { echo "missing $t: sudo apt install mmdebstrap e2fsprogs qemu-user-static fakeroot" >&2; exit 2; }
done
root=$WORK/ubuntu-arm64 image=$WORK/ubuntu-arm64.ext4
packages=libc6,libc-bin,dash,bash,coreutils,grep,sed,mawk,findutils,diffutils,procps,util-linux
packages+=,mount,hostname,kmod,iproute2,busybox-static
packages+=,linux-tools-generic,bpftrace,libbpf-dev,libelf-dev,zlib1g-dev${1:+,$1}
mkdir -p "$WORK"; tmp=$(mktemp -d); new=$root.new
trap 'rm -rf "$tmp" "$new" "$image.new"' EXIT
# "extract" only unpacks the packages: no script of an arm64 package runs on your computer
mmdebstrap --quiet --variant=extract --architectures=arm64 \
  --hook-dir=/usr/share/mmdebstrap/hooks/merged-usr --include="$packages" \
  noble "$tmp/rootfs.tar" \
  "deb http://ports.ubuntu.com/ubuntu-ports noble main universe" \
  "deb http://ports.ubuntu.com/ubuntu-ports noble-updates main universe"
# (noble-updates: the perf of the first release of 24.04 cannot read tracepoints)
rm -rf "$new"; mkdir -p "$new"
# (-p: keep the modes, whatever your umask is)
tar -C "$new" --exclude='./dev/*' -xpf "$tmp/rootfs.tar"
# drop what a test machine never reads
rm -rf "$new"/var/cache/apt "$new"/var/lib/apt "$new"/usr/share/{doc,man,locale,info,i18n}
cd "$new"
mkdir -p proc sys dev tmp mnt root etc
# the postinst scripts that did not run would have made these links
ln -sfn dash usr/bin/sh
# Ubuntu's tar (security update) saves a link with an absolute target as a plain file, and warns.
# The two that matter are written again here.
ln -sfn /bin/ip usr/sbin/ip; ln -sfn /usr/sbin/rmt etc/rmt
[ -e usr/bin/awk ] || ln -s mawk usr/bin/awk
for applet in poweroff cttyhack setsid hostname; do
  [ -e "usr/bin/$applet" ] || [ -e "usr/sbin/$applet" ] || ln -s /usr/bin/busybox "usr/sbin/$applet"
done
# Ubuntu's perf and bpftool commands are wrappers that insist on the tools of the running
# kernel's own package. These ones work with other kernels too: put them in the wrappers' place.
for t in usr/bin/perf usr/sbin/bpftool; do
  p=$(cd usr/lib && ls -d linux-tools-*/${t##*/} | sort -V | tail -1)
  [ -n "$p" ] || { echo "no ${t##*/} in the linux-tools package" >&2; exit 1; }
  ln -sfn "/usr/lib/$p" "$t"
done
echo 'root:x:0:0:root:/root:/bin/sh' > etc/passwd
echo 'root:x:0:' > etc/group
install -m 755 "$ROOT/env/init" init
cd "$WORK"
size=$(du -sm "$new" | cut -f1)
# fakeroot: the files belong to root in the image, also when a normal user builds it
fakeroot mkfs.ext4 -q -F -d "$new" -E root_owner=0:0 -L lkdroot "$image.new" $((size * 13 / 10 + 64))M
rm -rf "$root"; mv "$new" "$root"; mv "$image.new" "$image"
echo "root file system: $image ($(du -h "$image" | cut -f1)), files in $root (${size} MB)"
